#include "HVPCaptureLauncher.h"

#include "Dom/JsonObject.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HVPRecorderSettings.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "HVPRecorderEditor"

namespace HVPCaptureLauncherDetail
{
	TUniquePtr<FHVPCaptureLauncher>& Instance()
	{
		static TUniquePtr<FHVPCaptureLauncher> Launcher;
		return Launcher;
	}

	const TCHAR* const StatusName = TEXT("capture.json");
	const TCHAR* const StopName = TEXT("capture.stop");
	const TCHAR* const LogName = TEXT("game.log");
	/** Written by Launch before the game starts, so a capture launched a moment ago is recognised too. */
	const TCHAR* const CommandName = TEXT("command.txt");

	FString Normalized(const FString& Path)
	{
		FString Full = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(Full);
		return Full;
	}

	/** A path from the settings: relative ones are the project's. */
	FString FromProject(const FString& Path)
	{
		const FString Trimmed = Path.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return Trimmed;
		}
		return Normalized(FPaths::IsRelative(Trimmed) ? FPaths::Combine(FPaths::ProjectDir(), Trimmed) : Trimmed);
	}

	/** <Name>-<yyyymmdd>-<hhmmss> back to <Name>. */
	FString BaseName(const FString& FolderName)
	{
		constexpr int32 StampLength = 16;  // -20261221-132438
		if (FolderName.Len() > StampLength && FolderName[FolderName.Len() - StampLength] == TEXT('-')
			&& FolderName[FolderName.Len() - 7] == TEXT('-'))
		{
			return FolderName.LeftChop(StampLength);
		}
		return FolderName;
	}

	/** The folder's video: <Name>.mp4, else take.mp4, else its largest .mp4 that isn't a part. */
	FString FindVideo(const FString& Folder)
	{
		for (const FString& Name : { BaseName(FPaths::GetCleanFilename(Folder)) + TEXT(".mp4"), FString(TEXT("take.mp4")) })
		{
			const FString Candidate = FPaths::Combine(Folder, Name);
			if (FPaths::FileExists(Candidate))
			{
				return Candidate;
			}
		}
		FString Best;
		int64 BestSize = -1;
		IFileManager::Get().IterateDirectoryStat(*Folder, [&Best, &BestSize](const TCHAR* Path, const FFileStatData& Stat)
		{
			const FString File(Path);
			if (!Stat.bIsDirectory && File.EndsWith(TEXT(".mp4")) && !File.EndsWith(TEXT(".video.mp4")) && !File.EndsWith(TEXT("video_raw.mp4"))
				&& Stat.FileSize > BestSize)
			{
				Best = File;
				BestSize = Stat.FileSize;
			}
			return true;
		});
		return Best;
	}

	bool LooksLikeCapture(const FString& Folder)
	{
		return FPaths::FileExists(FPaths::Combine(Folder, StatusName)) || FPaths::FileExists(FPaths::Combine(Folder, LogName))
			|| FPaths::FileExists(FPaths::Combine(Folder, CommandName)) || !FindVideo(Folder).IsEmpty();
	}

	FDateTime ToLocal(const FDateTime& Utc)
	{
		return Utc + (FDateTime::Now() - FDateTime::UtcNow());
	}

	FString Quoted(const FString& Text)
	{
		return FString::Printf(TEXT("\"%s\""), *Text);
	}

	/**
	 * An MP4's length in seconds, from its movie header (moov/mvhd), or -1. For captures without a status file.
	 * Reads a few box headers, wherever the moov box is (ffmpeg writes it at the end).
	 */
	double ReadMp4Seconds(const FString& File)
	{
		TUniquePtr<IFileHandle> Handle(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*File));
		if (!Handle)
		{
			return -1.0;
		}
		const int64 Size = Handle->Size();
		auto Read = [&Handle](uint8* Bytes, int64 Count) { return Handle->Read(Bytes, Count); };
		auto Big32 = [](const uint8* B) { return (uint32(B[0]) << 24) | (uint32(B[1]) << 16) | (uint32(B[2]) << 8) | uint32(B[3]); };
		auto Big64 = [&Big32](const uint8* B) { return (uint64(Big32(B)) << 32) | uint64(Big32(B + 4)); };

		// Box by box through [Start, End), returning the payload range of the first box of type Type.
		auto FindBox = [&](int64 Start, int64 End, const char* Type, int64& OutPayload, int64& OutEnd)
		{
			int64 At = Start;
			for (int32 Guard = 0; Guard < 4096 && At + 8 <= End; ++Guard)
			{
				uint8 Header[16];
				if (!Handle->Seek(At) || !Read(Header, 8))
				{
					return false;
				}
				int64 BoxSize = Big32(Header);
				int64 HeaderSize = 8;
				if (BoxSize == 1)
				{
					if (!Read(Header + 8, 8))
					{
						return false;
					}
					BoxSize = int64(Big64(Header + 8));
					HeaderSize = 16;
				}
				else if (BoxSize == 0)
				{
					BoxSize = End - At;
				}
				if (BoxSize < HeaderSize || At + BoxSize > End)
				{
					return false;
				}
				if (FMemory::Memcmp(Header + 4, Type, 4) == 0)
				{
					OutPayload = At + HeaderSize;
					OutEnd = At + BoxSize;
					return true;
				}
				At += BoxSize;
			}
			return false;
		};

		int64 Moov = 0, MoovEnd = 0, Mvhd = 0, MvhdEnd = 0;
		if (!FindBox(0, Size, "moov", Moov, MoovEnd) || !FindBox(Moov, MoovEnd, "mvhd", Mvhd, MvhdEnd))
		{
			return -1.0;
		}
		uint8 Header[32];
		if (MvhdEnd - Mvhd < 20 || !Handle->Seek(Mvhd) || !Read(Header, FMath::Min<int64>(32, MvhdEnd - Mvhd)))
		{
			return -1.0;
		}
		// Version 0: created, modified, timescale, duration as 32 bits; version 1: 64-bit times and duration.
		const bool bVersion1 = Header[0] == 1;
		if (bVersion1 && MvhdEnd - Mvhd < 32)
		{
			return -1.0;
		}
		const uint32 Timescale = Big32(Header + (bVersion1 ? 20 : 12));
		const uint64 Duration = bVersion1 ? Big64(Header + 24) : Big32(Header + 16);
		return Timescale > 0 ? double(Duration) / double(Timescale) : -1.0;
	}
}

using namespace HVPCaptureLauncherDetail;

FText HVPCaptureText::Duration(double Seconds)
{
	const int32 Whole = FMath::Max(0, FMath::FloorToInt(Seconds));
	if (Whole >= 3600)
	{
		return FText::FromString(FString::Printf(TEXT("%d:%02d:%02d"), Whole / 3600, (Whole / 60) % 60, Whole % 60));
	}
	return FText::FromString(FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60));
}

FText HVPCaptureText::Status(const FHVPCapture& Capture)
{
	switch (Capture.State)
	{
	case EHVPCaptureState::Starting:
		return Capture.bStopAsked ? LOCTEXT("Stopping", "Stopping...") : LOCTEXT("Starting", "Starting the game...");
	case EHVPCaptureState::Recording:
	{
		if (Capture.bStopAsked)
		{
			return LOCTEXT("StoppingTake", "Stopping...");
		}
		if (Capture.WallSeconds < 1.0)
		{
			return LOCTEXT("Recording", "Recording");
		}
		FNumberFormattingOptions OneDecimal;
		OneDecimal.MinimumFractionalDigits = 1;
		OneDecimal.MaximumFractionalDigits = 1;
		return FText::Format(LOCTEXT("RecordingSpeed", "Recording ({0}x real time)"), FText::AsNumber(Capture.TakeSeconds / Capture.WallSeconds, &OneDecimal));
	}
	case EHVPCaptureState::Finishing:
		return LOCTEXT("Finishing", "Writing the video...");
	case EHVPCaptureState::Done:
		return LOCTEXT("Done", "Done");
	case EHVPCaptureState::Failed:
		return FText::Format(LOCTEXT("Failed", "Failed: {0}"), FText::FromString(Capture.Error.IsEmpty() ? TEXT("see game.log") : Capture.Error));
	case EHVPCaptureState::Stopped:
		return LOCTEXT("Stopped", "Stopped before it started");
	case EHVPCaptureState::Interrupted:
	default:
		return FText::Format(LOCTEXT("Interrupted", "Interrupted: {0}"), FText::FromString(Capture.Error.IsEmpty() ? TEXT("see game.log") : Capture.Error));
	}
}

FHVPCaptureLauncher& FHVPCaptureLauncher::Get()
{
	TUniquePtr<FHVPCaptureLauncher>& Launcher = Instance();
	if (!Launcher)
	{
		Launcher.Reset(new FHVPCaptureLauncher());
	}
	return *Launcher;
}

void FHVPCaptureLauncher::Shutdown()
{
	Instance().Reset();
}

FHVPCaptureLauncher::FHVPCaptureLauncher()
{
	// Running captures report in, and end (with a notification), whether or not the window is open.
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FHVPCaptureLauncher::Tick), 0.5f);
}

FHVPCaptureLauncher::~FHVPCaptureLauncher()
{
	FTSTicker::RemoveTicker(TickHandle);
	// The games carry on to the end of their takes and quit by themselves.
	for (const TSharedPtr<FHVPCapture>& Capture : Captures)
	{
		if (Capture->Proc.IsValid())
		{
			FPlatformProcess::CloseProc(Capture->Proc);
		}
	}
}

bool FHVPCaptureLauncher::CanLaunch(FText* OutWhy) const
{
	auto Fail = [OutWhy](const FText& Why)
	{
		if (OutWhy)
		{
			*OutWhy = Why;
		}
		return false;
	};
	const UHVPRecorderSettings* Settings = UHVPRecorderSettings::Get();
	if (Settings->FindFFmpeg().IsEmpty())
	{
		return Fail(Settings->GetFFmpeg().IsEmpty()
			? LOCTEXT("NoFFmpeg", "ffmpeg isn't on the PATH: install it, or set FFmpeg in Project Settings > Plugins > HVP Recorder.")
			: FText::Format(LOCTEXT("NoFFmpegSet", "FFmpeg in Project Settings > Plugins > HVP Recorder doesn't exist: {0}"), FText::FromString(Settings->GetFFmpeg())));
	}
	if (Settings->Map.IsValid() && !FPackageName::DoesPackageExist(Settings->Map.GetLongPackageName()))
	{
		return Fail(FText::Format(LOCTEXT("NoMap", "The Map in Project Settings > Plugins > HVP Recorder doesn't exist: {0}"), FText::FromString(Settings->Map.GetLongPackageName())));
	}
	bool bScripts = false;
	for (const FFilePath& Script : Settings->PythonStartupScripts)
	{
		const FString Path = FromProject(Script.FilePath);
		if (Path.IsEmpty())
		{
			continue;
		}
		bScripts = true;
		if (!FPaths::FileExists(Path))
		{
			return Fail(FText::Format(LOCTEXT("NoScript", "A Python startup script doesn't exist: {0}"), FText::FromString(Path)));
		}
	}
	const TSharedPtr<IPlugin> Python = IPluginManager::Get().FindPlugin(TEXT("PythonScriptPlugin"));
	if (bScripts && (!Python || !Python->IsEnabled()))
	{
		return Fail(LOCTEXT("NoPython", "Python startup scripts are set, but the Python Editor Script Plugin is off."));
	}
	return true;
}

FString FHVPCaptureLauncher::MakeCommandLine(const FString& Folder, const FString& Name, float StopAfterSeconds, const FString& PlayScript) const
{
	const UHVPRecorderSettings* Settings = UHVPRecorderSettings::Get();
	TArray<FString> Args;
	Args.Add(Quoted(Normalized(FPaths::GetProjectFilePath())));
	if (Settings->Map.IsValid())
	{
		Args.Add(Settings->Map.GetLongPackageName());
	}
	// Off screen, at a fixed size, with nothing that waits for a person.
	Args.Append({ TEXT("-game"), TEXT("-RenderOffScreen"), TEXT("-windowed"), TEXT("-ForceRes"), TEXT("-unattended"), TEXT("-nosplash") });
	Args.Add(FString::Printf(TEXT("-ResX=%d"), FMath::Max(Settings->Resolution.X, 16)));
	Args.Add(FString::Printf(TEXT("-ResY=%d"), FMath::Max(Settings->Resolution.Y, 16)));
	if (Settings->bRecordSound)
	{
		Args.Add(TEXT("-DeterministicAudio"));
		// The player that can follow the game's clock (see FHVPRecorderMediaClock), for this process only.
		Args.Add(TEXT("-EnablePlugins=ElectraPlayer"));
	}
	if (Settings->bNoHMD)
	{
		Args.Add(TEXT("-nohmd"));
	}
	Args.Add(TEXT("-AbsLog=") + Quoted(FPaths::Combine(Folder, LogName)));
	// The take: from the world's begin play (and the delay) to the limit, or until the game or the window stops it.
	Args.Add(TEXT("-HVPRecord=") + Quoted(FPaths::Combine(Folder, Name + TEXT(".mp4"))));
	Args.Add(TEXT("-HVPRecordStatus=") + Quoted(FPaths::Combine(Folder, StatusName)));
	Args.Add(TEXT("-HVPRecordQuit"));
	Args.Add(FString::Printf(TEXT("-HVPRecordFPS=%d"), FMath::Clamp(Settings->FrameRate, 1, 240)));
	if (Settings->StartDelaySeconds > 0.f)
	{
		Args.Add(FString::Printf(TEXT("-HVPRecordDelay=%g"), Settings->StartDelaySeconds));
	}
	if (StopAfterSeconds > 0.f)
	{
		Args.Add(FString::Printf(TEXT("-HVPRecordSeconds=%g"), StopAfterSeconds));
	}
	if (!PlayScript.IsEmpty())
	{
		Args.Add(TEXT("-HVPPlayScript=") + Quoted(PlayScript));
	}
	TArray<FString> Commands;
	for (const FString& Command : Settings->StartupCommands)
	{
		if (!Command.TrimStartAndEnd().IsEmpty())
		{
			Commands.Add(Command.TrimStartAndEnd().Replace(TEXT("\""), TEXT("'")));
		}
	}
	if (Commands.Num() > 0)
	{
		Args.Add(TEXT("-ExecCmds=") + Quoted(FString::Join(Commands, TEXT(","))));
	}
	for (const FFilePath& Script : Settings->PythonStartupScripts)
	{
		const FString Path = FromProject(Script.FilePath).Replace(TEXT("\\"), TEXT("/"));
		if (!Path.IsEmpty())
		{
			Args.Add(Quoted(TEXT("-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:+StartupScripts=") + Path));
		}
	}
	if (!Settings->ExtraArguments.TrimStartAndEnd().IsEmpty())
	{
		Args.Add(Settings->ExtraArguments.TrimStartAndEnd());
	}
	return FString::Join(Args, TEXT(" "));
}

bool FHVPCaptureLauncher::Launch(const FString& InName, float StopAfterSeconds, const FString& InPlayScript, FText& OutError)
{
	FText Why;
	if (!CanLaunch(&Why))
	{
		OutError = Why;
		return false;
	}
	const TArray<FString> PlayScripts = UHVPRecorderSettings::Get()->GetPlayScripts();
	FString PlayScript = PlayScripts.IsEmpty() ? FString() : PlayScripts[0];
	if (!InPlayScript.IsEmpty())
	{
		// Spelled as in the settings, however it was typed.
		const FString* Known = PlayScripts.FindByPredicate([&InPlayScript](const FString& Each) { return Each.Equals(InPlayScript, ESearchCase::IgnoreCase); });
		if (!Known)
		{
			OutError = FText::Format(LOCTEXT("NoPlayScript", "There's no play script called {0}. Play Scripts in Project Settings > Plugins > HVP Recorder has: {1}."),
				FText::FromString(InPlayScript), PlayScripts.IsEmpty() ? LOCTEXT("NoPlayScripts", "none") : FText::FromString(FString::Join(PlayScripts, TEXT(", "))));
			return false;
		}
		PlayScript = *Known;
	}
	FString Name = FPaths::MakeValidFileName(InName.TrimStartAndEnd(), TEXT('_')).Replace(TEXT(" "), TEXT("_"));
	if (Name.IsEmpty())
	{
		Name = TEXT("Capture");
	}
	const FString Root = UHVPRecorderSettings::Get()->GetOutputFolder();
	const FString Folder = FPaths::Combine(Root, FString::Printf(TEXT("%s-%s"), *Name, *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
	if (FPaths::DirectoryExists(Folder) || !IFileManager::Get().MakeDirectory(*Folder, true))
	{
		OutError = FText::Format(LOCTEXT("NoFolder", "Couldn't make the capture's folder: {0}"), FText::FromString(Folder));
		return false;
	}

	// The running editor's own executable, as a game: the same build, and the editor stays free.
	const FString Exe = FPlatformProcess::ExecutablePath();
	const FString Args = MakeCommandLine(Folder, Name, StopAfterSeconds, PlayScript);
	// The command line beside the take, to run it again by hand.
	FFileHelper::SaveStringToFile(Quoted(Exe) + TEXT(" ") + Args + TEXT("\n"), *FPaths::Combine(Folder, CommandName));
	uint32 ProcessId = 0;
	FProcHandle Proc = FPlatformProcess::CreateProc(*Exe, *Args, /*bLaunchDetached*/ true, /*bLaunchHidden*/ true, /*bLaunchReallyHidden*/ true,
		&ProcessId, UHVPRecorderSettings::Get()->bBelowNormalPriority ? -1 : 0, nullptr, nullptr, nullptr);
	if (!Proc.IsValid())
	{
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		OutError = LOCTEXT("NoProcess", "Couldn't start the game process.");
		return false;
	}
	UE_LOG(LogHVPRecorderEditor, Display, TEXT("Launched capture %s (process %u): %s %s"), *FPaths::GetCleanFilename(Folder), ProcessId, *Exe, *Args);

	TSharedPtr<FHVPCapture> Capture = MakeShared<FHVPCapture>();
	Capture->Name = FPaths::GetCleanFilename(Folder);
	Capture->PlayScript = PlayScript;
	Capture->Folder = Normalized(Folder);
	Capture->File = FPaths::Combine(Capture->Folder, Name + TEXT(".mp4"));
	Capture->Created = FDateTime::Now();
	Capture->State = EHVPCaptureState::Starting;
	Capture->Proc = Proc;
	Capture->bOwned = true;
	Captures.Insert(Capture, 0);
	Sort();
	++ListSerial;
	return true;
}

void FHVPCaptureLauncher::Stop(const TSharedPtr<FHVPCapture>& Capture)
{
	if (!Capture || !Capture->IsRunning())
	{
		return;
	}
	FFileHelper::SaveStringToFile(FString(), *FPaths::Combine(Capture->Folder, StopName));
	Capture->bStopAsked = true;
}

bool FHVPCaptureLauncher::IsCaptureFolder(const FString& Folder) const
{
	const FString Root = Normalized(UHVPRecorderSettings::Get()->GetOutputFolder());
	const FString Full = Normalized(Folder);
	// Never the project, a drive, or anything that isn't directly in the output folder.
	if (Root.Len() <= 3 || Root.Equals(Normalized(FPaths::ProjectDir()), ESearchCase::IgnoreCase))
	{
		return false;
	}
	return FPaths::GetPath(Full).Equals(Root, ESearchCase::IgnoreCase) && FPaths::DirectoryExists(Full) && LooksLikeCapture(Full);
}

bool FHVPCaptureLauncher::Delete(const TSharedPtr<FHVPCapture>& Capture, FText& OutError)
{
	if (!Capture)
	{
		return false;
	}
	if (!FPaths::DirectoryExists(Capture->Folder))
	{
		Captures.Remove(Capture);
		++ListSerial;
		return true;
	}
	if (!IsCaptureFolder(Capture->Folder))
	{
		OutError = FText::Format(LOCTEXT("NotCapture", "Not deleted: {0} isn't a capture folder directly in the Output Folder."), FText::FromString(Capture->Folder));
		return false;
	}
	if (Capture->IsRunning() && !Capture->Proc.IsValid())
	{
		OutError = LOCTEXT("OtherSession", "Not deleted: it's still running, and not from this editor. Stop it first.");
		return false;
	}
	if (Capture->Proc.IsValid())
	{
		// The game and its ffmpeg with it.
		FPlatformProcess::TerminateProc(Capture->Proc, /*KillTree*/ true);
		for (int32 Wait = 0; Wait < 60 && FPlatformProcess::IsProcRunning(Capture->Proc); ++Wait)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		FPlatformProcess::CloseProc(Capture->Proc);
	}
	bool bDeleted = false;
	for (int32 Attempt = 0; Attempt < 10 && !bDeleted; ++Attempt)
	{
		bDeleted = IFileManager::Get().DeleteDirectory(*Capture->Folder, false, true);
		if (!bDeleted)
		{
			FPlatformProcess::Sleep(0.2f);  // a file still held by a process on its way out
		}
	}
	if (!bDeleted)
	{
		OutError = FText::Format(LOCTEXT("NotDeleted", "Couldn't delete all of {0}: is a file in it open?"), FText::FromString(Capture->Folder));
		Capture->State = EHVPCaptureState::Interrupted;
		return false;
	}
	UE_LOG(LogHVPRecorderEditor, Display, TEXT("Deleted capture %s"), *Capture->Folder);
	Captures.Remove(Capture);
	++ListSerial;
	return true;
}

void FHVPCaptureLauncher::OpenFolder(const TSharedPtr<FHVPCapture>& Capture) const
{
	if (Capture)
	{
		// With the video selected, once there is one.
		FPlatformProcess::ExploreFolder(*(FPaths::FileExists(Capture->File) ? Capture->File : Capture->Folder));
	}
}

void FHVPCaptureLauncher::Play(const TSharedPtr<FHVPCapture>& Capture) const
{
	if (Capture && FPaths::FileExists(Capture->File))
	{
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*Capture->File);
	}
}

void FHVPCaptureLauncher::OpenOutputFolder() const
{
	const FString Root = UHVPRecorderSettings::Get()->GetOutputFolder();
	IFileManager::Get().MakeDirectory(*Root, true);
	FPlatformProcess::ExploreFolder(*Root);
}

bool FHVPCaptureLauncher::ReadStatus(FHVPCapture& Capture) const
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(Capture.Folder, StatusName)))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Json;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json)
	{
		return false;
	}
	FString State;
	Json->TryGetStringField(TEXT("state"), State);
	static const TMap<FString, EHVPCaptureState> States = {
		{ TEXT("starting"), EHVPCaptureState::Starting }, { TEXT("recording"), EHVPCaptureState::Recording },
		{ TEXT("finishing"), EHVPCaptureState::Finishing }, { TEXT("done"), EHVPCaptureState::Done },
		{ TEXT("failed"), EHVPCaptureState::Failed }, { TEXT("stopped"), EHVPCaptureState::Stopped } };
	if (const EHVPCaptureState* Found = States.Find(State))
	{
		Capture.State = *Found;
	}
	FString File;
	if (Json->TryGetStringField(TEXT("file"), File) && !File.IsEmpty())
	{
		Capture.File = Normalized(File);
	}
	Json->TryGetStringField(TEXT("playScript"), Capture.PlayScript);
	Json->TryGetStringField(TEXT("error"), Capture.Error);
	Json->TryGetNumberField(TEXT("takeSeconds"), Capture.TakeSeconds);
	Json->TryGetNumberField(TEXT("wallSeconds"), Capture.WallSeconds);
	Json->TryGetNumberField(TEXT("frames"), Capture.Frames);
	Json->TryGetBoolField(TEXT("sound"), Capture.bSound);
	return true;
}

void FHVPCaptureLauncher::Update(FHVPCapture& Capture)
{
	const EHVPCaptureState Before = Capture.State;
	const bool bStatus = ReadStatus(Capture);
	if (Capture.Proc.IsValid())
	{
		if (!FPlatformProcess::IsProcRunning(Capture.Proc))
		{
			int32 Code = 0;
			FPlatformProcess::GetProcReturnCode(Capture.Proc, &Code);
			FPlatformProcess::CloseProc(Capture.Proc);
			ReadStatus(Capture);  // its last word
			if (Capture.IsRunning())
			{
				Capture.State = EHVPCaptureState::Interrupted;
				if (Capture.Error.IsEmpty())
				{
					Capture.Error = FString::Printf(TEXT("the game exited (code %d) before finishing; see game.log"), Code);
				}
			}
		}
		else if (!bStatus)
		{
			Capture.State = EHVPCaptureState::Starting;
		}
	}
	else if (Capture.IsRunning())
	{
		// Not launched by this editor (another session, or before a restart): running while its game still writes.
		const FDateTime Status = IFileManager::Get().GetTimeStamp(*FPaths::Combine(Capture.Folder, StatusName));
		const FDateTime Log = IFileManager::Get().GetTimeStamp(*FPaths::Combine(Capture.Folder, LogName));
		const FDateTime Latest = FMath::Max(Status, Log);
		if (Latest == FDateTime::MinValue() || (FDateTime::UtcNow() - Latest).GetTotalSeconds() > 60.0)
		{
			Capture.State = EHVPCaptureState::Interrupted;
			if (Capture.Error.IsEmpty())
			{
				Capture.Error = TEXT("it stopped reporting; see game.log");
			}
		}
	}
	if (Capture.bOwned && Before != Capture.State && Capture.IsRunning() == false)
	{
		Notify(Capture);
		Sort();
		++ListSerial;
	}
}

bool FHVPCaptureLauncher::Tick(float)
{
	for (const TSharedPtr<FHVPCapture>& Capture : Captures)
	{
		if (Capture->IsRunning())
		{
			Update(*Capture);
		}
	}
	return true;
}

void FHVPCaptureLauncher::Refresh(bool bRescan)
{
	const double Now = FPlatformTime::Seconds();
	const FString Root = UHVPRecorderSettings::Get()->GetOutputFolder();
	if (bRescan || Now >= NextRescan || Root != ScannedFolder)
	{
		NextRescan = Now + 3.0;
		Rescan();
	}
	Tick(0.f);
}

void FHVPCaptureLauncher::Rescan()
{
	const UHVPRecorderSettings* Settings = UHVPRecorderSettings::Get();
	const FString Root = Normalized(Settings->GetOutputFolder());
	ScannedFolder = Settings->GetOutputFolder();

	struct FFound
	{
		FString Folder;
		FDateTime Created;
	};
	TArray<FFound> Found;
	IFileManager::Get().IterateDirectoryStat(*Root, [&Found](const TCHAR* Path, const FFileStatData& Stat)
	{
		if (Stat.bIsDirectory && LooksLikeCapture(Path))
		{
			Found.Add({ Normalized(Path), ToLocal(Stat.CreationTime) });
		}
		return true;
	});
	Found.Sort([](const FFound& A, const FFound& B) { return A.Created > B.Created; });

	TArray<TSharedPtr<FHVPCapture>> Next;
	auto Existing = [this](const FString& Folder) -> TSharedPtr<FHVPCapture>
	{
		const TSharedPtr<FHVPCapture>* Match = Captures.FindByPredicate([&Folder](const TSharedPtr<FHVPCapture>& Capture)
		{
			return Capture->Folder.Equals(Folder, ESearchCase::IgnoreCase);
		});
		return Match ? *Match : nullptr;
	};
	// This editor's running captures stay, wherever they are.
	for (const TSharedPtr<FHVPCapture>& Capture : Captures)
	{
		if (Capture->bOwned && (Capture->IsRunning() || Capture->Proc.IsValid()))
		{
			Next.Add(Capture);
		}
	}
	int32 Finished = 0;
	for (const FFound& Item : Found)
	{
		TSharedPtr<FHVPCapture> Capture = Existing(Item.Folder);
		if (Capture && Next.Contains(Capture))
		{
			continue;
		}
		if (!Capture)
		{
			Capture = MakeShared<FHVPCapture>();
			Capture->Name = FPaths::GetCleanFilename(Item.Folder);
			Capture->Folder = Item.Folder;
			Capture->Created = Item.Created;
			if (!ReadStatus(*Capture))
			{
				// Not one of ours (a capture made some other way): done if there's a video.
				Capture->File = FindVideo(Item.Folder);
				Capture->State = Capture->File.IsEmpty() ? EHVPCaptureState::Interrupted : EHVPCaptureState::Done;
				Capture->Error = Capture->File.IsEmpty() ? TEXT("no video in it") : FString();
				Capture->TakeSeconds = Capture->File.IsEmpty() ? 0.0 : FMath::Max(0.0, ReadMp4Seconds(Capture->File));
			}
			else if (Capture->IsRunning())
			{
				Update(*Capture);
			}
		}
		if (FPaths::FileExists(Capture->File) == false && !Capture->IsRunning())
		{
			const FString Video = FindVideo(Item.Folder);
			if (!Video.IsEmpty())
			{
				Capture->File = Video;
			}
		}
		if (Capture->IsRunning() || Finished < Settings->RecentCaptures)
		{
			Finished += Capture->IsRunning() ? 0 : 1;
			Next.Add(Capture);
		}
	}

	bool bSame = Next.Num() == Captures.Num();
	for (int32 Index = 0; bSame && Index < Next.Num(); ++Index)
	{
		bSame = Next[Index] == Captures[Index];
	}
	Captures = MoveTemp(Next);
	Sort();
	if (!bSame)
	{
		++ListSerial;
	}
}

void FHVPCaptureLauncher::Sort()
{
	Captures.StableSort([](const TSharedPtr<FHVPCapture>& A, const TSharedPtr<FHVPCapture>& B)
	{
		if (A->IsRunning() != B->IsRunning())
		{
			return A->IsRunning();
		}
		return A->Created > B->Created;
	});
}

void FHVPCaptureLauncher::Notify(const FHVPCapture& Capture) const
{
	if (!UHVPRecorderSettings::Get()->bNotifyWhenDone)
	{
		return;
	}
	const bool bDone = Capture.State == EHVPCaptureState::Done;
	FNotificationInfo Info(FText::Format(bDone ? LOCTEXT("NotifyDone", "Capture {0} is done") : LOCTEXT("NotifyEnded", "Capture {0} ended"),
		FText::FromString(Capture.Name)));
	Info.SubText = bDone
		? FText::Format(Capture.bSound ? LOCTEXT("NotifySound", "{0}, with sound") : LOCTEXT("NotifyVideo", "{0}, video only"), HVPCaptureText::Duration(Capture.TakeSeconds))
		: HVPCaptureText::Status(Capture);
	Info.ExpireDuration = bDone ? 8.f : 15.f;
	Info.bFireAndForget = true;
	Info.bUseSuccessFailIcons = true;
	const FString Target = FPaths::FileExists(Capture.File) ? Capture.File : Capture.Folder;
	Info.Hyperlink = FSimpleDelegate::CreateLambda([Target]() { FPlatformProcess::ExploreFolder(*Target); });
	Info.HyperlinkText = LOCTEXT("NotifyOpen", "Open folder");
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(bDone ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
	UE_LOG(LogHVPRecorderEditor, Display, TEXT("Capture %s: %s, %s"), *Capture.Name, *HVPCaptureText::Status(Capture).ToString(), *Info.SubText.Get().ToString());
}

#undef LOCTEXT_NAMESPACE
