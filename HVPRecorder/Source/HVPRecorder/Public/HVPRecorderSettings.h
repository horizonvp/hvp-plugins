#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "UObject/SoftObjectPath.h"
#include "HVPRecorderSettings.generated.h"

/**
 * Project Settings > Plugins > HVP Recorder, saved in the project's Config/DefaultHVPRecorder.ini.
 *
 * Take: how every take is made. A session reads these as it starts; the hvp.Record.* console variables and the
 * -HVPRecord* command-line arguments override them.
 * Launch: what Window > HVP Recorder starts when you launch a background capture from the editor.
 */
UCLASS(config = HVPRecorder, defaultconfig, meta = (DisplayName = "HVP Recorder", PrioritizeCategories = "Debug Take Launch"))
class HVPRECORDER_API UHVPRecorderSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UHVPRecorderSettings();

	static const UHVPRecorderSettings* Get() { return GetDefault<UHVPRecorderSettings>(); }

	// --- Debug ---

	/** Keep each take's video-only file, WAV and ffmpeg logs beside it (hvp.Record.KeepParts). */
	UPROPERTY(config, EditAnywhere, Category = "Debug")
	bool bKeepParts = false;

	/**
	 * Moves a take's sound later (positive) or earlier as it's muxed in (hvp.Record.AudioOffsetMs). A calibration
	 * from HVPRecord.SyncTest; normally 0.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Debug", meta = (Units = "ms"))
	float AudioOffsetMs = 0.f;

	// --- Take ---

	/**
	 * Frames per second of the video, and of the fixed game clock (hvp.Record.FPS). A rate that divides 48000 keeps
	 * every sound on its frame's first sample: 24, 25, 30, 48, 50, 60, 75, 80, 96, 100, 120, 150, 160, 200 or 240.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Take", meta = (ClampMin = "1", ClampMax = "240"))
	int32 FrameRate = 30;

	/** ffmpeg's output options for the video (hvp.Record.VideoArgs). */
	UPROPERTY(config, EditAnywhere, Category = "Take")
	FString VideoArguments = TEXT("-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p");

	/**
	 * Offline, in an editor build (the editor's -game): a frame drawn while shaders were still compiling, its parts
	 * that were waiting drawn with the default material (or not at all), is drawn again once they're in, and that's
	 * the one recorded (hvp.Record.WaitForShaders). Each frame is finished before the next starts, which costs speed.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Take")
	bool bWaitForShaders = true;

	/** ffmpeg.exe to encode with (hvp.Record.FFmpeg). Empty: the first one on the PATH. */
	UPROPERTY(config, EditAnywhere, Category = "Take", meta = (FilePathFilter = "exe"))
	FFilePath FFmpeg;

	// --- Launch (Window > HVP Recorder) ---

	/** Where captures go, a folder each (<Name>-<date>-<time>). Relative to the project. */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (RelativeToGameDir))
	FDirectoryPath OutputFolder;

	/** The map the game starts on. Empty: the project's Game Default Map. */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath Map;

	/** The game's size, and the video's. */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (ClampMin = "16"))
	FIntPoint Resolution = FIntPoint(1920, 1080);

	/** Record sound too (-DeterministicAudio: the sound is mixed in step with the frames). Off: video only. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	bool bRecordSound = true;

	/** Seconds of game time between the world beginning play and the take starting. */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (ClampMin = "0", Units = "s"))
	float StartDelaySeconds = 0.f;

	/**
	 * The longest a capture runs, in seconds of the take: then it ends and the game quits. Something in the game can
	 * end it sooner (Stop Recording, HVPRecord.Stop), and so can the window's Stop. 0: no limit.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (ClampMin = "0", Units = "s"))
	float TimeoutSeconds = 600.f;

	/** -nohmd: the headset stays off, and a VR pawn uses its desktop camera. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	bool bNoHMD = true;

	/** Console commands run once the game has started (-ExecCmds), in order. A command can't contain a comma. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	TArray<FString> StartupCommands;

	/**
	 * Python scripts run as the game starts (needs the Python Editor Script Plugin): one that plays the game and
	 * calls Stop Recording when it's done, say. Relative to the project.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (FilePathFilter = "py", RelativeToGameDir))
	TArray<FFilePath> PythonStartupScripts;

	/**
	 * The ways this project can be played for a capture, by name: Window > HVP Recorder offers them, the first unless
	 * another's picked. The name is passed on to the game (-HVPPlayScript), and whatever plays it there reads it with
	 * the recorder's Get Play Script and decides what it means. Empty: there's just the one way.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	TArray<FString> PlayScripts;

	/** Anything else for the game's command line. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	FString ExtraArguments;

	/** Run the game below normal priority, so the editor stays responsive. The take is the same; it takes longer. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	bool bBelowNormalPriority = true;

	/** A notification in the editor when a capture ends. */
	UPROPERTY(config, EditAnywhere, Category = "Launch")
	bool bNotifyWhenDone = true;

	/** How many finished captures Window > HVP Recorder lists, newest first. */
	UPROPERTY(config, EditAnywhere, Category = "Launch", meta = (ClampMin = "1", ClampMax = "500"))
	int32 RecentCaptures = 20;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Play Scripts, tidied: no blanks, no repeats. */
	TArray<FString> GetPlayScripts() const;
	/** Output Folder, absolute. */
	FString GetOutputFolder() const;
	/** FFmpeg, absolute, or empty. */
	FString GetFFmpeg() const;
	/** The ffmpeg.exe a take would use: FFmpeg if set (empty if it doesn't exist), else the first on the PATH. */
	FString FindFFmpeg() const;
	/** The first Exe in a folder on the PATH, or empty. */
	static FString FindOnPath(const FString& Exe);
};
