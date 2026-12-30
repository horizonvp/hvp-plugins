#include "HVPRecorderSubsystem.h"

#include "AudioMixerPlatformNonRealtime.h"
#include "AudioMixerSubmix.h"
#include "AudioThread.h"
#include "Dom/JsonObject.h"
#include "Engine/GameEngine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HVPRecorderMediaClock.h"
#include "HVPRecorderPrivate.h"
#include "HVPRecorderSettings.h"
#include "HVPRecorderTake.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Sound/SoundWaveProcedural.h"
#include "Tickable.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Colors/SColorBlock.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

namespace HVPRecorderSettings
{
	static TAutoConsoleVariable<int32> CVarFPS(
		TEXT("hvp.Record.FPS"), 30,
		TEXT("Frames per second of a take, and of the fixed game clock offline (-DeterministicAudio). Set it before launch (-HVPRecordFPS=)."));
	static TAutoConsoleVariable<FString> CVarFFmpeg(
		TEXT("hvp.Record.FFmpeg"), TEXT(""),
		TEXT("ffmpeg.exe to encode with (-HVPRecordFFmpeg=). Empty: the first on PATH."));
	static TAutoConsoleVariable<FString> CVarVideoArgs(
		TEXT("hvp.Record.VideoArgs"), TEXT("-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p"),
		TEXT("ffmpeg's output options for a take's video."));
	static TAutoConsoleVariable<float> CVarAudioOffsetMs(
		TEXT("hvp.Record.AudioOffsetMs"), 0.f,
		TEXT("Moves a take's sound later (positive) or earlier, in ms, when it's muxed in. A calibration from HVPRecord.SyncTest; normally 0."));
	static TAutoConsoleVariable<bool> CVarKeepParts(
		TEXT("hvp.Record.KeepParts"), false,
		TEXT("Keep a take's video-only file, WAV and ffmpeg logs beside it."));
	static TAutoConsoleVariable<bool> CVarWaitForShaders(
		TEXT("hvp.Record.WaitForShaders"), true,
		TEXT("Offline, in an editor build: a frame drawn while shaders were compiling (each part still waiting drawn with the default material, ")
		TEXT("or not at all) is drawn again once they're done, and that drawing recorded. Costs speed: each frame is finished before the next starts."));

	/** Redraws of one frame, at most, before it's recorded as it is: more shaders asked for each time would be a loop. */
	constexpr int32 MaxShaderRedraws = 4;

	int32 FPS()
	{
		return FMath::Clamp(CVarFPS.GetValueOnGameThread(), 1, 240);
	}

	FString Timestamp()
	{
		return FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
	}

	/** hvp.Record.FFmpeg (the project's setting unless overridden) if set, else the first on the PATH. */
	FString FindFFmpeg()
	{
		const FString Set = CVarFFmpeg.GetValueOnGameThread();
		if (!Set.IsEmpty())
		{
			return FPaths::FileExists(Set) ? Set : FString();
		}
		return UHVPRecorderSettings::FindOnPath(TEXT("ffmpeg.exe"));
	}

	/** A full .mp4 path: relative ones under Saved/HVPRecorder, empty ones timestamped. */
	FString ResolveFile(FString File)
	{
		File.TrimStartAndEndInline();
		File.TrimQuotesInline();
		if (File.IsEmpty())
		{
			File = FString::Printf(TEXT("Take-%s"), *Timestamp());
		}
		if (FPaths::GetExtension(File).IsEmpty())
		{
			File += TEXT(".mp4");
		}
		if (FPaths::IsRelative(File))
		{
			File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("HVPRecorder"), File);
		}
		return FPaths::ConvertRelativePathToFull(File);
	}

	/** Audio switches turned on offline (and put back after): decodes and streamed reads done before mixing. */
	const TCHAR* const OfflineAudioSwitches[] = { TEXT("au.ForceSyncAudioDecodes"), TEXT("au.streamcaching.ForceBlockForLoad") };

	/** The non-realtime renderer always mixes at 48 kHz, whatever the platform's AudioSampleRate says. */
	constexpr int32 OfflineSampleRate = 48000;
	const TCHAR* const PlatformAudioSection = TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings");
	FString SavedBufferFrames;
	bool bChangedBufferFrames = false;

	/**
	 * A mixer buffer that divides a frame exactly (800 samples at 30 or 60 fps), so every frame mixes whole
	 * buffers and a sound started in a frame starts on that frame's first sample. 240 to 1024 samples, a multiple
	 * of 4; 0 if the frame isn't a whole number of samples.
	 */
	int32 FrameAlignedBufferFrames(int32 InFPS)
	{
		if (OfflineSampleRate % InFPS != 0)
		{
			return 0;
		}
		const int32 PerFrame = OfflineSampleRate / InFPS;
		for (int32 Split = 1; Split <= PerFrame; ++Split)
		{
			const int32 Frames = PerFrame / Split;
			if (PerFrame % Split == 0 && Frames <= 1024 && Frames >= 240 && Frames % 4 == 0)
			{
				return Frames;
			}
		}
		return 0;
	}
}

void HVPRecorder::PrepareForLaunch()
{
	using namespace HVPRecorderSettings;

	// The project's settings first, then the command line over them (console variables set later win too).
	const UHVPRecorderSettings* Settings = UHVPRecorderSettings::Get();
	CVarFPS->Set(Settings->FrameRate, ECVF_SetByProjectSetting);
	if (!Settings->VideoArguments.TrimStartAndEnd().IsEmpty())
	{
		CVarVideoArgs->Set(*Settings->VideoArguments, ECVF_SetByProjectSetting);
	}
	CVarFFmpeg->Set(*Settings->GetFFmpeg(), ECVF_SetByProjectSetting);
	CVarAudioOffsetMs->Set(Settings->AudioOffsetMs, ECVF_SetByProjectSetting);
	CVarKeepParts->Set(Settings->bKeepParts, ECVF_SetByProjectSetting);
	CVarWaitForShaders->Set(Settings->bWaitForShaders, ECVF_SetByProjectSetting);

	const TCHAR* CommandLine = FCommandLine::Get();
	int32 FromCommandLine = 0;
	if (FParse::Value(CommandLine, TEXT("HVPRecordFPS="), FromCommandLine) && FromCommandLine > 0)
	{
		CVarFPS->Set(FromCommandLine, ECVF_SetByCommandline);
	}
	FString FFmpeg;
	if (FParse::Value(CommandLine, TEXT("HVPRecordFFmpeg="), FFmpeg))
	{
		CVarFFmpeg->Set(*FFmpeg, ECVF_SetByCommandline);
	}
	if (!FParse::Param(CommandLine, TEXT("DeterministicAudio")) || !GConfig)
	{
		return;
	}
	const int32 Frames = FrameAlignedBufferFrames(FPS());
	if (Frames == 0)
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("%d fps isn't a whole number of samples at %d Hz: sounds will start up to a mixer buffer late"),
			FPS(), OfflineSampleRate);
		return;
	}
	bChangedBufferFrames = true;
	GConfig->GetString(PlatformAudioSection, TEXT("AudioCallbackBufferFrameSize"), SavedBufferFrames, GEngineIni);
	GConfig->SetString(PlatformAudioSection, TEXT("AudioCallbackBufferFrameSize"), *FString::FromInt(Frames), GEngineIni);
}

void HVPRecorder::RestoreLaunchConfig()
{
	using namespace HVPRecorderSettings;

	// Put back in memory only, so nothing of this reaches a saved config.
	if (bChangedBufferFrames && GConfig)
	{
		bChangedBufferFrames = false;
		if (SavedBufferFrames.IsEmpty())
		{
			GConfig->RemoveKey(PlatformAudioSection, TEXT("AudioCallbackBufferFrameSize"), GEngineIni);
		}
		else
		{
			GConfig->SetString(PlatformAudioSection, TEXT("AudioCallbackBufferFrameSize"), *SavedBufferFrames, GEngineIni);
		}
	}
}

/**
 * Ticks the recorder in the engine tick, after the worlds and before the frame is drawn (and before the audio
 * device's update, so sounds started here are in this frame's mix).
 */
struct FHVPRecorderFrameHook : FTickableGameObject
{
	explicit FHVPRecorderFrameHook(UHVPRecorderSubsystem* InOwner)
		: FTickableGameObject(ETickableTickType::Always)
		, Owner(InOwner)
	{
	}

	virtual void Tick(float) override { Owner->BeginFrame(); }
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FHVPRecorderFrameHook, STATGROUP_Tickables); }

	UHVPRecorderSubsystem* Owner;
};

/**
 * A white flash over the whole view and a 1 kHz beep, both started in the same frame, every Interval seconds.
 * In the take, the flash's first frame and the beep's first sample should be the same moment.
 */
class FHVPRecorderSyncTest
{
public:
	FHVPRecorderSyncTest(double InSeconds, double InInterval, bool bInOwnsTake)
		: Seconds(InSeconds), Interval(InInterval), bOwnsTake(bInOwnsTake)
	{
	}

	~FHVPRecorderSyncTest()
	{
		if (Flash && FlashFramesLeft > 0 && GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(Flash.ToSharedRef());
		}
	}

	bool IsDone() const { return bDone; }
	bool OwnsTake() const { return bOwnsTake; }

	/** Before the frame is drawn, while a take is running. */
	void BeginFrame(double TakeSeconds)
	{
		UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
		if (!Viewport || bDone)
		{
			return;
		}
		if (Start < 0.0)
		{
			Start = TakeSeconds;
			NextAt = TakeSeconds + 0.5;
		}
		if (FlashFramesLeft > 0 && --FlashFramesLeft == 0)
		{
			Viewport->RemoveViewportWidgetContent(Flash.ToSharedRef());
		}
		if (TakeSeconds - Start >= Seconds + 0.5)
		{
			bDone = FlashFramesLeft == 0;
			return;
		}
		if (TakeSeconds + 1e-6 < NextAt)
		{
			return;
		}
		NextAt += Interval;
		if (!Flash)
		{
			Flash = SNew(SColorBlock).Color(FLinearColor::White);
		}
		if (FlashFramesLeft == 0)
		{
			Viewport->AddViewportWidgetContent(Flash.ToSharedRef(), 100000);
		}
		FlashFramesLeft = 3;
		PlayBeep(Viewport->GetWorld());
		UE_LOG(LogHVPRecorder, Log, TEXT("Sync test: flash and beep %d at %.3f s into the take"), ++Count, TakeSeconds);
	}

private:
	void PlayBeep(UWorld* World)
	{
		// Procedural: no decoding to wait for, so it starts in the mix of the frame it's played in.
		constexpr int32 Rate = 48000;
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>();
		Wave->SetSampleRate(Rate);
		Wave->NumChannels = 1;
		Wave->Duration = 0.1f;
		Wave->SoundGroup = SOUNDGROUP_Default;
		Wave->bLooping = false;
		TArray<int16> Pcm;
		Pcm.SetNumUninitialized(Rate / 10);
		for (int32 Index = 0; Index < Pcm.Num(); ++Index)
		{
			Pcm[Index] = int16(16000.0 * FMath::Sin(2.0 * UE_DOUBLE_PI * 1000.0 * Index / Rate));
		}
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16));
		Beeps.Emplace(Wave);
		UGameplayStatics::PlaySound2D(World, Wave);
	}

	double Seconds;
	double Interval;
	bool bOwnsTake;
	double Start = -1.0;
	double NextAt = 0.0;
	int32 FlashFramesLeft = 0;
	int32 Count = 0;
	bool bDone = false;
	TSharedPtr<SColorBlock> Flash;
	TArray<TStrongObjectPtr<USoundWaveProcedural>> Beeps;
};

namespace HVPRecorderCommands
{
	UHVPRecorderSubsystem* Recorder()
	{
		return UHVPRecorderSubsystem::Get();
	}

	static FAutoConsoleCommand StartCommand(
		TEXT("HVPRecord.Start"),
		TEXT("HVPRecord.Start [File.mp4]: starts a take with the next frame. Relative files land in Saved/HVPRecorder."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UHVPRecorderSubsystem* Rec = Recorder())
			{
				Rec->StartRecording(FString::Join(Args, TEXT(" ")));
			}
		}));

	static FAutoConsoleCommand StopCommand(
		TEXT("HVPRecord.Stop"),
		TEXT("HVPRecord.Stop: ends the take and writes it out."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (UHVPRecorderSubsystem* Rec = Recorder())
			{
				Rec->StopRecording();
			}
		}));

	static FAutoConsoleCommand MarkCommand(
		TEXT("HVPRecord.Mark"),
		TEXT("HVPRecord.Mark <label>: notes this frame's time in the take's .markers.txt."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UHVPRecorderSubsystem* Rec = Recorder())
			{
				Rec->AddMarker(FString::Join(Args, TEXT(" ")));
			}
		}));

	static FAutoConsoleCommand SyncTestCommand(
		TEXT("HVPRecord.SyncTest"),
		TEXT("HVPRecord.SyncTest [Seconds=10] [Interval=1]: flash and beep together every Interval seconds, in a take of its own if none is running. Measure with Tools/measure_sync.py."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UHVPRecorderSubsystem* Rec = Recorder())
			{
				Rec->RunSyncTest(Args.Num() > 0 ? FCString::Atof(*Args[0]) : 10.f, Args.Num() > 1 ? FCString::Atof(*Args[1]) : 1.f);
			}
		}));
}

UHVPRecorderSubsystem::UHVPRecorderSubsystem() = default;
UHVPRecorderSubsystem::UHVPRecorderSubsystem(FVTableHelper& Helper) : Super(Helper) {}
UHVPRecorderSubsystem::~UHVPRecorderSubsystem() = default;

UHVPRecorderSubsystem* UHVPRecorderSubsystem::Get()
{
	return GEngine ? GEngine->GetEngineSubsystem<UHVPRecorderSubsystem>() : nullptr;
}

void UHVPRecorderSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Game sessions only: the editor (PIE included) and commandlets are left alone.
	if (GIsEditor || IsRunningCommandlet())
	{
		return;
	}

	const TCHAR* CommandLine = FCommandLine::Get();
	if (FParse::Value(CommandLine, TEXT("HVPRecord="), CommandLineFile) || FParse::Param(CommandLine, TEXT("HVPRecord")))
	{
		bCommandLineTake = true;
		FParse::Value(CommandLine, TEXT("HVPRecordDelay="), CommandLineDelay);
		FParse::Value(CommandLine, TEXT("HVPRecordSeconds="), CommandLineSeconds);
		bCommandLineQuit = FParse::Param(CommandLine, TEXT("HVPRecordQuit"));
		bCommandLineSyncTest = FParse::Param(CommandLine, TEXT("HVPRecordSyncTest"));
	}
	if (FParse::Value(CommandLine, TEXT("HVPPlayScript="), PlayScript))
	{
		UE_LOG(LogHVPRecorder, Display, TEXT("Play script: %s"), *PlayScript);
	}
	if (FParse::Value(CommandLine, TEXT("HVPRecordStatus="), StatusFile))
	{
		StatusFile = FPaths::ConvertRelativePathToFull(StatusFile);
		WriteStatus(TEXT("starting"));
	}

	FrameHook = MakeUnique<FHVPRecorderFrameHook>(this);
	EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &UHVPRecorderSubsystem::EndFrame);
	// Quitting mid-take still writes it out, while the renderer and audio device are still up.
	PreExitHandle = FCoreDelegates::OnEnginePreExit.AddUObject(this, &UHVPRecorderSubsystem::Finish);
}

void UHVPRecorderSubsystem::Deinitialize()
{
	Finish();
	if (!StatusFile.IsEmpty() && StatusState != TEXT("done") && StatusState != TEXT("failed") && StatusState != TEXT("stopped"))
	{
		WriteStatus(LastError.IsEmpty() ? TEXT("stopped") : TEXT("failed"));
	}
	SyncTest.Reset();
	MediaClock.Reset();
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	FCoreDelegates::OnEnginePreExit.Remove(PreExitHandle);
	FrameHook.Reset();
	if (bOffline)
	{
		if (IConsoleVariable* EveryTick = IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")))
		{
			EveryTick->SetWithCurrentPriority(PrevRenderEveryTick, NAME_None, ECVF_SetByConsole, ECVF_SetByScalability);
		}
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(HVPRecorderSettings::OfflineAudioSwitches); ++Index)
		{
			if (IConsoleVariable* Switch = IConsoleManager::Get().FindConsoleVariable(HVPRecorderSettings::OfflineAudioSwitches[Index]))
			{
				Switch->SetWithCurrentPriority(PrevOfflineSwitches[Index], NAME_None, ECVF_SetByConsole, ECVF_SetByScalability);
			}
		}
		FApp::SetUnfocusedVolumeMultiplier(PrevUnfocusedVolume);
	}
	ApplyClock(false);
	Super::Deinitialize();
}

bool UHVPRecorderSubsystem::StartRecording(const FString& File)
{
	if (!FrameHook)
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("HVP Recorder records game sessions (-game), not the editor"));
		return false;
	}
	if (Take || bStartPending)
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("Already recording %s"), Take ? *Take->GetFile() : *PendingFile);
		return false;
	}
	if (HVPRecorderSettings::FindFFmpeg().IsEmpty())
	{
		LastError = TEXT("ffmpeg not found: put it on the PATH, or set FFmpeg in Project Settings > Plugins > HVP Recorder");
		UE_LOG(LogHVPRecorder, Error, TEXT("%s (or hvp.Record.FFmpeg, -HVPRecordFFmpeg=)"), *LastError);
		return false;
	}
	PendingFile = HVPRecorderSettings::ResolveFile(File);
	bStartPending = true;
	return true;
}

void UHVPRecorderSubsystem::StopRecording()
{
	Finish();
}

bool UHVPRecorderSubsystem::IsRecording() const
{
	return Take.IsValid() || bStartPending;
}

FString UHVPRecorderSubsystem::GetTakeFile() const
{
	return Take ? Take->GetFile() : (bStartPending ? PendingFile : FString());
}

double UHVPRecorderSubsystem::GetTakeSeconds() const
{
	return Take ? Take->GetSeconds() : -1.0;
}

double UHVPRecorderSubsystem::GetClockSeconds() const
{
	return FApp::GetCurrentTime();
}

void UHVPRecorderSubsystem::AddMarker(const FString& Label, double TakeSeconds)
{
	if (Take)
	{
		Take->AddMarker(TakeSeconds >= 0.0 ? TakeSeconds : Take->GetSeconds(), Label);
	}
}

void UHVPRecorderSubsystem::RunSyncTest(float Seconds, float Interval)
{
	const bool bOwnTake = !IsRecording();
	if (bOwnTake && !StartRecording(FString::Printf(TEXT("SyncTest-%s"), *HVPRecorderSettings::Timestamp())))
	{
		return;
	}
	SyncTest = MakeUnique<FHVPRecorderSyncTest>(FMath::Max(Seconds, 1.f), FMath::Max(Interval, 0.25f), bOwnTake);
}

void UHVPRecorderSubsystem::BeginFrame()
{
	DetectOffline();
	if (MediaClock)
	{
		MediaClock->Tick(FrameSeconds);
	}
	TickCommandLineTake();
	// Offline, a take waits for the sound renderer to be running and aligned (EndFrame), or its first frames
	// would have no sound and everything after would be early.
	if (bStartPending && (!bOffline || bPhaseAligned))
	{
		BeginTake();
	}
	if (Take)
	{
		if (SyncTest)
		{
			SyncTest->BeginFrame(Take->GetSeconds());
		}
		Take->CaptureFrame();
	}
}

void UHVPRecorderSubsystem::EndFrame()
{
	Audio::FMixerDevice* Mixer = bOffline ? HVPRecorder::MainMixer() : nullptr;
	Audio::IAudioMixerPlatformInterface* Platform = Mixer ? Mixer->GetAudioMixerPlatform() : nullptr;
	if (Platform && Platform->IsNonRealtime())
	{
		// This frame's audio device update runs on the audio thread: let it finish (the sounds started this frame
		// reach the mixer), then mix exactly a frame's worth of sound. A whole frame by count, not the engine's
		// delta: the first frames' deltas aren't the clock's, and the take's sound must keep frame for frame.
		FAudioCommandFence Fence;
		Fence.BeginFence();
		Fence.Wait();
		if (!bPhaseAligned)
		{
			AlignAudioPhase();
		}
		if (Take)
		{
			Take->BeforeAudio();
		}
		static_cast<Audio::FMixerPlatformNonRealtime*>(Platform)->RenderAudio(FrameSeconds);
	}
	if (Take)
	{
		RedrawForShaders();
		Take->Pump();
	}
	TickStatus();
	if (SyncTest && SyncTest->IsDone())
	{
		const bool bOwnTake = SyncTest->OwnsTake();
		SyncTest.Reset();
		if (bOwnTake)
		{
			Finish();
		}
	}
}

void UHVPRecorderSubsystem::RedrawForShaders()
{
#if WITH_EDITOR
	// In an editor build a material's shaders for a kind of mesh are compiled when something first draws with it,
	// and until they're in, the renderer draws that part with the default material (or, translucent, not at all).
	// Nothing in the engine waits for them. Offline the clock is fixed, so waiting here costs only speed.
	if (!bOffline || !GShaderCompilingManager || !HVPRecorderSettings::CVarWaitForShaders.GetValueOnGameThread())
	{
		return;
	}
	UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
	const TSharedPtr<SWindow> Window = GameEngine ? GameEngine->GameViewportWindow.Pin() : nullptr;
	if (!Window || !GameEngine->SceneViewport.IsValid() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	// The frame is drawn and presented (and captured): whatever it lacked has been asked for by now.
	FlushRenderingCommands();
	for (int32 Redraw = 0; Redraw < HVPRecorderSettings::MaxShaderRedraws && GShaderCompilingManager->IsCompiling(); ++Redraw)
	{
		GShaderCompilingManager->FinishAllCompilation();
		GShaderCompilingManager->ProcessAsyncResults(false, true);
		// The same frame again (nothing has ticked), as the engine draws it: the scene, then the window, presented.
		Take->RedoFrame();
		{
			FScopeLock Lock(FSlateApplication::Get().GetRenderer()->GetResourceCriticalSection());
			GameEngine->SceneViewport->Draw(true);
		}
		FSlateApplication::Get().ForceRedrawWindow(Window.ToSharedRef());
		FlushRenderingCommands();
	}
#endif
}

void UHVPRecorderSubsystem::DetectOffline()
{
	if (bDetected)
	{
		return;
	}
	// The audio device is made in the engine's init, before the first tick: what's here now is what there'll be.
	bDetected = true;
	HVPRecorder::RestoreLaunchConfig();
	Audio::FMixerDevice* Mixer = HVPRecorder::MainMixer();
	Audio::IAudioMixerPlatformInterface* Platform = Mixer ? Mixer->GetAudioMixerPlatform() : nullptr;
	bOffline = Platform && Platform->IsNonRealtime();
	if (!bOffline)
	{
		return;
	}
	// The renderer's own per-tick mode mixes a slice fixed when it started, not each frame's: mix in EndFrame instead.
	if (IConsoleVariable* EveryTick = IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")))
	{
		PrevRenderEveryTick = EveryTick->GetInt();
		EveryTick->SetWithCurrentPriority(0, NAME_None, ECVF_SetByConsole, ECVF_SetByScalability);
	}
	// Decode on the mixing thread, and finish a streamed sound's disk read before mixing it: on worker threads
	// both race the wall clock, and lose (a late start, or a gap) whenever the game mixes faster than real time.
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HVPRecorderSettings::OfflineAudioSwitches); ++Index)
	{
		if (IConsoleVariable* Switch = IConsoleManager::Get().FindConsoleVariable(HVPRecorderSettings::OfflineAudioSwitches[Index]))
		{
			PrevOfflineSwitches[Index] = Switch->GetInt();
			Switch->SetWithCurrentPriority(1, NAME_None, ECVF_SetByConsole, ECVF_SetByScalability);
		}
	}
	// Off screen no window has focus, and an unfocused game may be muted.
	PrevUnfocusedVolume = FApp::GetUnfocusedVolumeMultiplier();
	FApp::SetUnfocusedVolumeMultiplier(1.f);
	ApplyClock(true);
	MediaClock = MakeUnique<FHVPRecorderMediaClock>();

	const int32 BufferFrames = Mixer->GetBufferLength();
	const int32 Rate = FMath::RoundToInt(Mixer->GetSampleRate());
	const int32 FPS = HVPRecorderSettings::FPS();
	const bool bAligned = BufferFrames > 0 && Rate % FPS == 0 && (Rate / FPS) % BufferFrames == 0;
	UE_LOG(LogHVPRecorder, Display, TEXT("Offline: a fixed %d fps game clock; sound mixed a frame at a time in %d-sample buffers at %d Hz%s"),
		FPS, BufferFrames, Rate, bAligned ? TEXT(", whole buffers per frame") : TEXT(""));
	if (!bAligned)
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("The mixer's buffer doesn't divide a frame: sounds may start up to %.1f ms late"),
			Rate > 0 ? 1000.0 * BufferFrames / Rate : 0.0);
	}
}

void UHVPRecorderSubsystem::AlignAudioPhase()
{
	Audio::FMixerDevice* Mixer = HVPRecorder::MainMixer();
	Audio::IAudioMixerPlatformInterface* Platform = Mixer ? Mixer->GetAudioMixerPlatform() : nullptr;
	TSharedPtr<Audio::FMixerSubmix, ESPMode::ThreadSafe> Main = Mixer ? Mixer->GetMainSubmix().Pin() : nullptr;
	const int32 BufferFrames = Mixer ? Mixer->GetBufferLength() : 0;
	const double Rate = Mixer ? Mixer->GetSampleRate() : 0.0;
	if (!Platform || !Platform->IsNonRealtime() || !Main || BufferFrames <= 0 || Rate <= 0.0)
	{
		bPhaseAligned = true;
		return;
	}
	Audio::FMixerPlatformNonRealtime& Renderer = *static_cast<Audio::FMixerPlatformNonRealtime*>(Platform);

	// The renderer mixes whole buffers until it's caught up with the time asked of it, so it runs 0 to 1 buffer
	// ahead. With buffers that divide a frame that lead never changes, and a lead of ~0 is a tie that rounding can
	// tip into a whole extra buffer in one frame and none in the next. Its lead can't be read, but it shows in
	// how many buffers a small ask produces: ask an eighth at a time until one is mixed (it's then 7/8 to 1
	// buffer ahead), then ask 7/16 more, leaving it 7/16 to 9/16 ahead. Before any take: at most a buffer and a
	// bit of sound, unrecorded.
	const double Buffer = BufferFrames / Rate;
	auto BuffersMixedFor = [&](double Seconds)
	{
		Main->OnStartRecordingOutput(0.1f);
		Renderer.RenderAudio(Seconds);
		float Channels = 0.f;
		float SampleRate = 0.f;
		const int32 Samples = Main->OnStopRecordingOutput(Channels, SampleRate).Num();
		return Channels > 0.f ? int32(Samples / Channels) / BufferFrames : 0;
	};
	int32 Asks = 1;
	while (BuffersMixedFor(Buffer / 8.0) == 0)
	{
		if (++Asks > 8)
		{
			// Eight eighths and nothing mixed: the renderer isn't running yet (the first frame or so). Again next frame.
			return;
		}
	}
	const int32 Extra = BuffersMixedFor(Buffer * 7.0 / 16.0);
	bPhaseAligned = true;
	UE_LOG(LogHVPRecorder, Log, TEXT("Sound renderer set half a buffer ahead (%d asks%s)"), Asks,
		Extra ? TEXT(", but the last one mixed a buffer: sounds may land a buffer off") : TEXT(""));
}

void UHVPRecorderSubsystem::TickCommandLineTake()
{
	if (!bCommandLineTake)
	{
		return;
	}
	if (!bCommandLineStarted)
	{
		UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
		if (!World || !World->HasBegunPlay())
		{
			return;
		}
		const double Clock = GetClockSeconds();
		if (CommandLineStartClock < 0.0)
		{
			CommandLineStartClock = Clock;
		}
		if (Clock - CommandLineStartClock + 1e-6 < CommandLineDelay)
		{
			return;
		}
		bCommandLineStarted = true;
		if (StartRecording(CommandLineFile) && bCommandLineSyncTest)
		{
			RunSyncTest(CommandLineSeconds > 2.0 ? float(CommandLineSeconds - 1.0) : 10.f, 1.f);
		}
	}
	const bool bTimeUp = Take && CommandLineSeconds > 0.0 && Take->GetSeconds() + 1e-6 >= CommandLineSeconds;
	if (bTimeUp)
	{
		Finish();
	}
	// Done, or failed to start, or stopped some other way.
	if (!Take && !bStartPending)
	{
		bCommandLineTake = false;
		if (bCommandLineQuit)
		{
			RequestEngineExit(TEXT("HVPRecord take finished"));
		}
	}
}

void UHVPRecorderSubsystem::ApplyClock(bool bFixed)
{
	if (bFixed)
	{
		if (!bClockFixed)
		{
			bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
			PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		}
		FrameSeconds = 1.0 / HVPRecorderSettings::FPS();
		FApp::SetUseFixedTimeStep(true);
		FApp::SetFixedDeltaTime(FrameSeconds);
	}
	else if (bClockFixed)
	{
		FApp::SetUseFixedTimeStep(bPrevUseFixedTimeStep);
		FApp::SetFixedDeltaTime(PrevFixedDeltaTime);
	}
	bClockFixed = bFixed;
}

void UHVPRecorderSubsystem::BeginTake()
{
	bStartPending = false;
	FHVPRecorderTake::FSettings Settings;
	Settings.File = PendingFile;
	Settings.FFmpeg = HVPRecorderSettings::FindFFmpeg();
	Settings.FPS = HVPRecorderSettings::FPS();
	Settings.bAudio = bOffline;
	Settings.VideoArgs = HVPRecorderSettings::CVarVideoArgs.GetValueOnGameThread();
	Settings.AudioOffsetMs = HVPRecorderSettings::CVarAudioOffsetMs.GetValueOnGameThread();
	Settings.bKeepParts = HVPRecorderSettings::CVarKeepParts.GetValueOnGameThread();

	FString Error;
	UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
	if (!GameEngine || !GameEngine->SceneViewport.IsValid())
	{
		Error = TEXT("no game viewport");
	}
	else if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Settings.File), true))
	{
		Error = TEXT("couldn't make its folder");
	}
	else
	{
		Take = FHVPRecorderTake::Begin(Settings, GameEngine->SceneViewport.ToSharedRef(), Error);
	}
	StatusTakeFile = Settings.File;
	StatusTakeSeconds = 0.0;
	StatusFrames = 0;
	if (!Take)
	{
		UE_LOG(LogHVPRecorder, Error, TEXT("Couldn't start %s: %s"), *Settings.File, *Error);
		LastError = FString::Printf(TEXT("couldn't start: %s"), *Error);
		WriteStatus(TEXT("failed"));
		SyncTest.Reset();
		OnRecordingFinished.Broadcast(false, Settings.File);
		return;
	}
	LastError.Reset();
	TakeStartWallSeconds = FPlatformTime::Seconds();
	NextStatusWallSeconds = TakeStartWallSeconds + 0.5;
	WriteStatus(TEXT("recording"));
	ApplyClock(true);
	if (!bOffline)
	{
		UE_LOG(LogHVPRecorder, Warning, TEXT("Recording video only: launch with -DeterministicAudio for sound in sync"));
	}
	const FIntPoint Size = GameEngine->SceneViewport->GetSize();
	UE_LOG(LogHVPRecorder, Display, TEXT("Recording %s: %dx%d at %d fps%s"), *Settings.File, Size.X, Size.Y, Settings.FPS,
		bOffline ? TEXT(", with sound") : TEXT(""));
}

void UHVPRecorderSubsystem::Finish()
{
	bStartPending = false;
	if (!Take)
	{
		return;
	}
	StatusTakeSeconds = Take->GetSeconds();
	StatusFrames = Take->GetFramesWritten();
	WriteStatus(TEXT("finishing"));
	TUniquePtr<FHVPRecorderTake> Done = MoveTemp(Take);
	const bool bOk = Done->Finish();
	const FString File = Done->GetFile();
	StatusFrames = Done->GetFramesWritten();
	Done.Reset();
	if (bOk)
	{
		LastFile = File;
	}
	else
	{
		LastError = TEXT("the encoder failed: see the game's log");
	}
	WriteStatus(bOk ? TEXT("done") : TEXT("failed"));
	if (!bOffline)
	{
		ApplyClock(false);
	}
	OnRecordingFinished.Broadcast(bOk, File);
}

void UHVPRecorderSubsystem::TickStatus()
{
	if (StatusFile.IsEmpty())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Take && Now >= NextStatusWallSeconds)
	{
		NextStatusWallSeconds = Now + 0.5;
		StatusTakeSeconds = Take->GetSeconds();
		StatusFrames = Take->GetFramesWritten();
		WriteStatus(TEXT("recording"));
	}
	if (Now < NextStopCheckWallSeconds)
	{
		return;
	}
	NextStopCheckWallSeconds = Now + 0.25;
	const FString StopFile = FPaths::ChangeExtension(StatusFile, TEXT("stop"));
	if (!IFileManager::Get().FileExists(*StopFile))
	{
		return;
	}
	IFileManager::Get().Delete(*StopFile, false, true, true);
	UE_LOG(LogHVPRecorder, Display, TEXT("Stop asked for (%s)"), *StopFile);
	// A command-line take that hasn't started yet doesn't start; either way the session then quits if it was to.
	bCommandLineStarted = true;
	if (!Take)
	{
		bStartPending = false;
		WriteStatus(TEXT("stopped"));
	}
	Finish();
}

void UHVPRecorderSubsystem::WriteStatus(const TCHAR* State)
{
	if (StatusFile.IsEmpty())
	{
		return;
	}
	StatusState = State;
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("state"), StatusState);
	Json->SetStringField(TEXT("file"), StatusTakeFile);
	Json->SetStringField(TEXT("playScript"), PlayScript);
	Json->SetStringField(TEXT("error"), LastError);
	Json->SetNumberField(TEXT("takeSeconds"), StatusTakeSeconds);
	Json->SetNumberField(TEXT("frames"), double(StatusFrames));
	Json->SetNumberField(TEXT("fps"), HVPRecorderSettings::FPS());
	Json->SetNumberField(TEXT("wallSeconds"), TakeStartWallSeconds > 0.0 ? FPlatformTime::Seconds() - TakeStartWallSeconds : 0.0);
	Json->SetBoolField(TEXT("sound"), bOffline);
	Json->SetStringField(TEXT("updated"), FDateTime::UtcNow().ToIso8601());
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Json, Writer);

	// Written beside it and moved over it, so a reader never sees half a file. The last states are worth a retry
	// if the reader has it open at that moment.
	const FString Temp = StatusFile + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return;
	}
	const bool bLast = StatusState == TEXT("done") || StatusState == TEXT("failed") || StatusState == TEXT("stopped");
	for (int32 Attempt = 0; Attempt < (bLast ? 20 : 1); ++Attempt)
	{
		if (IFileManager::Get().Move(*StatusFile, *Temp, true, true, false, true))
		{
			return;
		}
		FPlatformProcess::SleepNoStats(0.02f);
	}
}
