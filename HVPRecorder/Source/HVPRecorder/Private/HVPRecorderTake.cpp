#include "HVPRecorderTake.h"

#include "AudioMixerSubmix.h"
#include "FrameGrabber.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HVPRecorderPrivate.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"

namespace HVPRecorderTakeDetail
{
	/** Rides with a frame through the grabber: which frame of the take it is. */
	struct FTakeFramePayload : IFramePayload
	{
		int64 Index = 0;
	};

	/** Frames handed to the encoder and not yet written: past this the game waits. ~6 MB each at 1600x900. */
	constexpr int32 MaxFramesInFlight = 8;

	FString QuotePath(const FString& Path)
	{
		return TEXT("\"") + FPaths::ConvertRelativePathToFull(Path) + TEXT("\"");
	}

	/** ffmpeg writes its log to this file (in its working folder) through FFREPORT: its stderr goes nowhere. */
	void SetReport(const FString& LogName)
	{
		FPlatformMisc::SetEnvironmentVar(TEXT("FFREPORT"), *FString::Printf(TEXT("file=%s:level=32"), *LogName));
	}
}

TUniquePtr<FHVPRecorderTake> FHVPRecorderTake::Begin(const FSettings& InSettings, TSharedRef<FSceneViewport> Viewport, FString& OutError)
{
	using namespace HVPRecorderTakeDetail;

	TUniquePtr<FHVPRecorderTake> Take(new FHVPRecorderTake());
	Take->Settings = InSettings;
	Take->Base = FPaths::Combine(FPaths::GetPath(InSettings.File), FPaths::GetBaseFilename(InSettings.File));
	Take->Size = Viewport->GetSize();
	if (Take->Size.X < 2 || Take->Size.Y < 2)
	{
		OutError = FString::Printf(TEXT("the game viewport is %dx%d"), Take->Size.X, Take->Size.Y);
		return nullptr;
	}

	// ffmpeg reads raw BGRA frames from its stdin: the pipe's read end is its, the write end stays here.
	void* PipeRead = nullptr;
	if (!FPlatformProcess::CreatePipe(PipeRead, Take->PipeWrite, /*bWritePipeLocal*/ true))
	{
		OutError = TEXT("couldn't create a pipe for ffmpeg");
		return nullptr;
	}
	const FString Args = FString::Printf(
		TEXT("-y -hide_banner -loglevel warning -f rawvideo -pix_fmt bgra -s %dx%d -framerate %d -i - ")
		TEXT("-vf crop=trunc(iw/2)*2:trunc(ih/2)*2 %s -r %d %s"),
		Take->Size.X, Take->Size.Y, InSettings.FPS, *InSettings.VideoArgs, InSettings.FPS, *QuotePath(Take->Base + TEXT(".video.mp4")));
	SetReport(FPaths::GetCleanFilename(Take->Base) + TEXT(".video.log"));
	Take->Encoder = FPlatformProcess::CreateProc(*InSettings.FFmpeg, *Args, /*bLaunchDetached*/ false, /*bLaunchHidden*/ true,
		/*bLaunchReallyHidden*/ true, nullptr, 0, *FPaths::GetPath(InSettings.File), /*PipeWriteChild*/ nullptr, /*PipeReadChild*/ PipeRead);
	// ffmpeg holds its own copy of the read end: closing ours means it sees the end of the stream when the write end closes.
	FPlatformProcess::ClosePipe(PipeRead, nullptr);
	if (!Take->Encoder.IsValid())
	{
		FPlatformProcess::ClosePipe(nullptr, Take->PipeWrite);
		Take->PipeWrite = nullptr;
		OutError = FString::Printf(TEXT("couldn't start %s"), *InSettings.FFmpeg);
		return nullptr;
	}
	UE_LOG(LogHVPRecorder, Verbose, TEXT("ffmpeg %s"), *Args);

	// framegrabber.framelatency 0 (the default): each frame is read back as it's presented, so ending the take
	// needs only a flush. Three surfaces let the GPU run ahead of the copy.
	Take->Grabber = MakeShared<FFrameGrabber>(Viewport, Take->Size, PF_B8G8R8A8, 3);
	Take->Grabber->StartCapturingFrames();
	Take->FirstFrame = GFrameCounter;
	return Take;
}

FHVPRecorderTake::~FHVPRecorderTake()
{
	// Finish wasn't reached (it always is from the subsystem): don't leave the render thread or a worker on us.
	if (Grabber)
	{
		FlushRenderingCommands();
		Grabber->Shutdown();
		Grabber.Reset();
	}
	Writer.WaitUntilEmpty();
	if (PipeWrite)
	{
		FPlatformProcess::ClosePipe(nullptr, PipeWrite);
		PipeWrite = nullptr;
	}
	if (Encoder.IsValid())
	{
		FPlatformProcess::WaitForProc(Encoder);
		FPlatformProcess::CloseProc(Encoder);
	}
}

double FHVPRecorderTake::GetSeconds() const
{
	return double(GFrameCounter - FirstFrame) / Settings.FPS;
}

void FHVPRecorderTake::CaptureFrame()
{
	using namespace HVPRecorderTakeDetail;

	// The index comes from the engine's frame counter, so a frame that somehow isn't captured still leaves its
	// place in the take (Pump repeats the one before) and the rest stay on time.
	TSharedRef<FTakeFramePayload, ESPMode::ThreadSafe> Payload = MakeShared<FTakeFramePayload, ESPMode::ThreadSafe>();
	Payload->Index = int64(GFrameCounter - FirstFrame);
	Grabber->CaptureThisFrame(Payload);
}

void FHVPRecorderTake::RedoFrame()
{
	const int64 Index = int64(GFrameCounter - FirstFrame);
	if (Index != RedoIndex)
	{
		RedoIndex = Index;
		RedoDrops = 0;
		++FramesRedrawn;
	}
	++RedoDrops;
	CaptureFrame();
}

void FHVPRecorderTake::BeforeAudio()
{
	if (!Settings.bAudio || bAudioStarted)
	{
		return;
	}
	bAudioStarted = true;
	// Recording starts with the next buffer mixed: this frame's, mixed straight after this at the end of the frame.
	if (Audio::FMixerDevice* Mixer = HVPRecorder::MainMixer())
	{
		if (TSharedPtr<Audio::FMixerSubmix, ESPMode::ThreadSafe> Main = Mixer->GetMainSubmix().Pin())
		{
			Main->OnStartRecordingOutput(60.f);
			return;
		}
	}
	UE_LOG(LogHVPRecorder, Warning, TEXT("No main submix to record: the take will be silent"));
}

void FHVPRecorderTake::Pump()
{
	using namespace HVPRecorderTakeDetail;

	if (!Grabber)
	{
		return;
	}
	for (FCapturedFrameData& Frame : Grabber->GetCapturedFrames())
	{
		const FTakeFramePayload* Payload = Frame.GetPayload<FTakeFramePayload>();
		const int64 Index = Payload ? Payload->Index : NextFrame;
		if (Index < NextFrame || Frame.ColorBuffer.Num() != Size.X * Size.Y)
		{
			continue;
		}
		// Drawn again (RedoFrame): the drawings come back in order, so the earlier ones come first.
		if (Index == RedoIndex && RedoDrops > 0)
		{
			--RedoDrops;
			continue;
		}
		// A gap: hold the last frame over it rather than let everything after it run early.
		if (Index > NextFrame && LastPixels.IsValid())
		{
			UE_LOG(LogHVPRecorder, Warning, TEXT("Frames %lld-%lld weren't read back: repeating the one before"), NextFrame, Index - 1);
			for (; NextFrame < Index; ++NextFrame)
			{
				Write(LastPixels.ToSharedRef());
				++FramesRepeated;
			}
		}
		NextFrame = Index + 1;
		LastPixels = MakeShared<TArray<FColor>, ESPMode::ThreadSafe>(MoveTemp(Frame.ColorBuffer));
		Write(LastPixels.ToSharedRef());
	}
}

void FHVPRecorderTake::Write(const TSharedRef<TArray<FColor>, ESPMode::ThreadSafe>& Pixels)
{
	using namespace HVPRecorderTakeDetail;

	// Backpressure: the game waits for the encoder rather than piling frames up. Nothing is dropped, and on a
	// fixed clock waiting costs only speed.
	while (FramesInFlight.load() >= MaxFramesInFlight && !bWriteFailed.load())
	{
		FPlatformProcess::SleepNoStats(0.0005f);
	}
	++FramesInFlight;
	++FramesWritten;
	Writer.Launch(TEXT("HVPRecorder.WriteFrame"), [this, Pixels]()
	{
		const uint8* Data = reinterpret_cast<const uint8*>(Pixels->GetData());
		int64 Left = int64(Pixels->Num()) * sizeof(FColor);
		while (Left > 0 && !bWriteFailed.load())
		{
			int32 Wrote = 0;
			const int32 Chunk = int32(FMath::Min<int64>(Left, 1 << 24));
			if (!FPlatformProcess::WritePipe(PipeWrite, Data, Chunk, &Wrote) || Wrote <= 0)
			{
				bWriteFailed = true;
				break;
			}
			Data += Wrote;
			Left -= Wrote;
		}
		--FramesInFlight;
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
}

bool FHVPRecorderTake::Finish()
{
	using namespace HVPRecorderTakeDetail;

	// The frames queued so far have been presented, or will be once the render thread catches up: flush, and
	// they've all been read back. A frame queued this frame and not drawn yet is left out.
	Grabber->StopCapturingFrames();
	FlushRenderingCommands();
	Pump();
	FlushRenderingCommands();
	Grabber->Shutdown();
	Grabber.Reset();

	const FString VideoPath = Base + TEXT(".video.mp4");
	const FString WavPath = Base + TEXT(".wav");
	const bool bHaveAudio = bAudioStarted && WriteWav(WavPath);

	Writer.WaitUntilEmpty();
	FPlatformProcess::ClosePipe(nullptr, PipeWrite);
	PipeWrite = nullptr;
	FPlatformProcess::WaitForProc(Encoder);
	int32 Code = -1;
	FPlatformProcess::GetProcReturnCode(Encoder, &Code);
	FPlatformProcess::CloseProc(Encoder);

	bool bOk = Code == 0 && !bWriteFailed.load() && FramesWritten > 0;
	if (!bOk)
	{
		UE_LOG(LogHVPRecorder, Error, TEXT("The encoder failed (exit %d%s, %lld frames): see %s.video.log"),
			Code, bWriteFailed.load() ? TEXT(", pipe closed early") : TEXT(""), FramesWritten, *Base);
	}
	else if (bHaveAudio)
	{
		const double Offset = Settings.AudioOffsetMs / 1000.0;
		const FString Args = FString::Printf(
			TEXT("-y -hide_banner -loglevel warning -i %s %s-i %s -map 0:v -map 1:a -c:v copy -c:a aac -b:a 192k -movflags +faststart %s"),
			*QuotePath(VideoPath), Offset != 0.0 ? *FString::Printf(TEXT("-itsoffset %.4f "), Offset) : TEXT(""),
			*QuotePath(WavPath), *QuotePath(Settings.File));
		bOk = RunFFmpeg(Args, FPaths::GetCleanFilename(Base) + TEXT(".mux.log"));
		if (!bOk)
		{
			UE_LOG(LogHVPRecorder, Error, TEXT("Muxing the sound in failed: see %s.mux.log"), *Base);
		}
	}
	else
	{
		IFileManager::Get().Delete(*Settings.File, false, true, true);
		bOk = IFileManager::Get().Move(*Settings.File, *VideoPath);
	}

	if (!Markers.IsEmpty())
	{
		FFileHelper::SaveStringToFile(FString::Join(Markers, TEXT("\n")) + TEXT("\n"), *(Base + TEXT(".markers.txt")));
	}
	if (bOk && !Settings.bKeepParts)
	{
		for (const TCHAR* Part : { TEXT(".video.mp4"), TEXT(".wav"), TEXT(".video.log"), TEXT(".mux.log") })
		{
			IFileManager::Get().Delete(*(Base + Part), false, true, true);
		}
	}
	if (bOk)
	{
		UE_LOG(LogHVPRecorder, Display, TEXT("Wrote %s: %lld frames (%.2f s at %d fps)%s%s%s"), *Settings.File, FramesWritten,
			double(FramesWritten) / Settings.FPS, Settings.FPS, bHaveAudio ? TEXT(", with sound") : TEXT(", no sound"),
			FramesRepeated ? *FString::Printf(TEXT(", %lld repeated over gaps"), FramesRepeated) : TEXT(""),
			FramesRedrawn ? *FString::Printf(TEXT(", %lld drawn again once their shaders were in"), FramesRedrawn) : TEXT(""));
	}
	return bOk;
}

void FHVPRecorderTake::AddMarker(double Seconds, const FString& Label)
{
	Markers.Add(FString::Printf(TEXT("%.3f\t%s"), Seconds, *Label));
}

bool FHVPRecorderTake::RunFFmpeg(const FString& Args, const FString& LogName) const
{
	HVPRecorderTakeDetail::SetReport(LogName);
	FProcHandle Proc = FPlatformProcess::CreateProc(*Settings.FFmpeg, *Args, false, true, true, nullptr, 0, *FPaths::GetPath(Settings.File), nullptr, nullptr);
	if (!Proc.IsValid())
	{
		return false;
	}
	FPlatformProcess::WaitForProc(Proc);
	int32 Code = -1;
	FPlatformProcess::GetProcReturnCode(Proc, &Code);
	FPlatformProcess::CloseProc(Proc);
	return Code == 0;
}

bool FHVPRecorderTake::WriteWav(const FString& Path)
{
	Audio::FMixerDevice* Mixer = HVPRecorder::MainMixer();
	TSharedPtr<Audio::FMixerSubmix, ESPMode::ThreadSafe> Main = Mixer ? Mixer->GetMainSubmix().Pin() : nullptr;
	if (!Main)
	{
		return false;
	}
	float NumChannels = 0.f;
	float SampleRate = 0.f;
	const Audio::FAlignedFloatBuffer& Samples = Main->OnStopRecordingOutput(NumChannels, SampleRate);
	const uint32 Channels = uint32(NumChannels);
	const uint32 Rate = uint32(SampleRate);
	if (Channels == 0 || Rate == 0 || Samples.IsEmpty())
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("The main submix recorded nothing: the take will be silent"));
		return false;
	}

	// A 32-bit float WAV: the mix as it is, no clipping or dither.
	const uint32 DataBytes = uint32(Samples.Num()) * sizeof(float);
	TArray<uint8> Bytes;
	Bytes.Reserve(44 + DataBytes);
	auto Put = [&Bytes](const void* Data, int32 Num) { Bytes.Append(static_cast<const uint8*>(Data), Num); };
	auto Put32 = [&Put](uint32 Value) { Put(&Value, 4); };
	auto Put16 = [&Put](uint16 Value) { Put(&Value, 2); };
	Put("RIFF", 4); Put32(36 + DataBytes); Put("WAVE", 4);
	Put("fmt ", 4); Put32(16); Put16(3 /* IEEE float */); Put16(uint16(Channels)); Put32(Rate);
	Put32(Rate * Channels * sizeof(float)); Put16(uint16(Channels * sizeof(float))); Put16(32);
	Put("data", 4); Put32(DataBytes); Put(Samples.GetData(), int32(DataBytes));

	UE_LOG(LogHVPRecorder, Log, TEXT("Sound: %.3f s (%u Hz, %u channels); video: %.3f s"),
		double(Samples.Num()) / Channels / Rate, Rate, Channels, double(NextFrame) / Settings.FPS);
	return FFileHelper::SaveArrayToFile(Bytes, *Path);
}
