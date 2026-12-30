#pragma once

#include "CoreMinimal.h"
#include "Subsystems/EngineSubsystem.h"
#include "HVPRecorderSubsystem.generated.h"

class FHVPRecorderTake;
class FHVPRecorderSyncTest;
class FHVPRecorderMediaClock;
struct FHVPRecorderFrameHook;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FHVPRecorderFinished, bool, bSucceeded, const FString&, File);

/**
 * HVP Recorder: records the game's own frames and sound to an MP4, in the background. See Docs/Recorder.md.
 *
 * Offline mode, when the game is launched with -DeterministicAudio: the session runs on a fixed game clock
 * (hvp.Record.FPS) and the sound is mixed a frame's worth at a time at the end of each frame, so every
 * frame of video has exactly its own slice of sound. Nothing waits for the wall clock: the game runs as fast
 * as it can draw and encode, and the take plays back at real speed. Add -RenderOffScreen and there's no
 * window at all.
 *
 * Without -DeterministicAudio a take is video only (the sound card's clock can't be lined up with frames),
 * still on the fixed clock while it records.
 *
 * Start and stop a take from Blueprint or Python (this subsystem), the console (HVPRecord.Start, .Stop,
 * .Mark, .SyncTest), the command line (-HVPRecord=<file> [-HVPRecordDelay=<s>] [-HVPRecordSeconds=<s>]
 * [-HVPRecordQuit] [-HVPRecordSyncTest] [-HVPRecordStatus=<file.json>]) or the editor (Window > HVP Recorder,
 * which launches such a command line). Defaults: Project Settings > Plugins > HVP Recorder.
 */
UCLASS(DisplayName = "HVP Recorder")
class HVPRECORDER_API UHVPRecorderSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	// Out of line, where the private types are complete (the vtable helper too, or UHT would inline it).
	UHVPRecorderSubsystem();
	UHVPRecorderSubsystem(FVTableHelper& Helper);
	virtual ~UHVPRecorderSubsystem();

	/**
	 * The recorder. For Python in a game session, where unreal.get_engine_subsystem returns None (it only
	 * works with the editor running): unreal.HVPRecorderSubsystem.get().
	 */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder", DisplayName = "Get HVP Recorder")
	static UHVPRecorderSubsystem* Get();

	/**
	 * Starts a take with the next frame. File: an .mp4 path; a relative one lands in Saved/HVPRecorder, and an
	 * empty one gets a timestamped name there. False if a take is already running or ffmpeg can't be started.
	 */
	UFUNCTION(BlueprintCallable, Category = "HVP Recorder")
	bool StartRecording(const FString& File = TEXT(""));

	/**
	 * Ends the take: takes the frames still being read back, waits for the encoder and muxes the sound in.
	 * Blocks for as long as ffmpeg takes to finish (a second or two). Safe to follow with quit.
	 */
	UFUNCTION(BlueprintCallable, Category = "HVP Recorder")
	void StopRecording();

	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	bool IsRecording() const;

	/** Launched with -DeterministicAudio: a fixed game clock, and sound mixed in step with it. */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	bool IsOffline() const { return bOffline; }

	/** Where the frame being made now will sit in the take, in seconds (its frame number / FPS). -1 if not recording. */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	double GetTakeSeconds() const;

	/**
	 * The engine's clock (FApp's current time): game time in offline mode, wall time otherwise. Time scripted
	 * waits with this rather than the wall clock, so they land at the same place in every take.
	 */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	double GetClockSeconds() const;

	/**
	 * Which way to play the game for this capture: the play script picked in Window > HVP Recorder
	 * (-HVPPlayScript=<name>), one of the project's Play Scripts. Empty if none was. What it means is up to whatever
	 * plays the game.
	 */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	FString GetPlayScript() const { return PlayScript; }

	/** Notes a moment of the take: a line "<seconds><tab><label>" in <take>.markers.txt, for cutting later. */
	UFUNCTION(BlueprintCallable, Category = "HVP Recorder")
	void AddMarker(const FString& Label, double TakeSeconds = -1.0);

	/** The last finished take's file, or empty. */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	FString GetLastFile() const { return LastFile; }

	/** The take's file: the one recording, or about to start. Empty if there's none. */
	UFUNCTION(BlueprintPure, Category = "HVP Recorder")
	FString GetTakeFile() const;

	/**
	 * A sync check: a white flash and a 1 kHz beep, started on the same frame, every Interval seconds for
	 * Seconds. Records a take of its own if none is running. Measure the result with Tools/measure_sync.py.
	 */
	UFUNCTION(BlueprintCallable, Category = "HVP Recorder")
	void RunSyncTest(float Seconds = 10.f, float Interval = 1.f);

	/** Called when a take has been written (or failed to be). */
	UPROPERTY(BlueprintAssignable, Category = "HVP Recorder")
	FHVPRecorderFinished OnRecordingFinished;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	friend struct FHVPRecorderFrameHook;

	/** In the engine tick, before the frame is drawn: starts a pending take and queues the frame for capture. */
	void BeginFrame();
	/** After the frame is drawn and the audio device updated: mixes the frame's sound, hands frames to the encoder. */
	void EndFrame();
	/**
	 * Offline, in an editor build (hvp.Record.WaitForShaders): once the frame's drawn, if shaders were still
	 * compiling, finishes them and draws the frame again, and the take records that drawing instead.
	 */
	void RedrawForShaders();
	/** Once the audio device exists: offline mode if it's the non-realtime renderer. */
	void DetectOffline();
	/** The command-line take's start and stop. */
	void TickCommandLineTake();
	/** The fixed clock: on for the whole session offline, and for the length of a take otherwise. */
	void ApplyClock(bool bFixed);
	/** Offline, once: moves the renderer to half a buffer ahead of the clock, well clear of a frame boundary. */
	void AlignAudioPhase();
	void BeginTake();
	void Finish();
	/**
	 * -HVPRecordStatus=<file>: the session's state, as JSON, for whoever launched it (Window > HVP Recorder):
	 * starting, recording, finishing, then done, failed or stopped. Written atomically.
	 */
	void WriteStatus(const TCHAR* State);
	/** While recording, the status every half second; and a <status>.stop file beside it ends the take. */
	void TickStatus();

	TUniquePtr<FHVPRecorderFrameHook> FrameHook;
	TUniquePtr<FHVPRecorderTake> Take;
	TUniquePtr<FHVPRecorderSyncTest> SyncTest;
	/** Offline: keeps Media Framework movies in step with the game. */
	TUniquePtr<FHVPRecorderMediaClock> MediaClock;
	FDelegateHandle EndFrameHandle;
	FDelegateHandle PreExitHandle;

	/** Requested by StartRecording, begun by the next BeginFrame. */
	FString PendingFile;
	bool bStartPending = false;
	bool bOffline = false;
	bool bDetected = false;
	bool bClockFixed = false;
	bool bPrevUseFixedTimeStep = false;
	double PrevFixedDeltaTime = 1.0 / 30.0;
	float PrevUnfocusedVolume = 1.f;
	int32 PrevRenderEveryTick = 1;
	/** Offline audio switches' values before (see OfflineAudioSwitches). */
	int32 PrevOfflineSwitches[2] = { 0, 0 };
	/** Offline: the sound mixed each frame, the same as the fixed clock's step. */
	double FrameSeconds = 1.0 / 30.0;
	bool bPhaseAligned = false;
	FString LastFile;

	/** -HVPRecord on the command line. */
	bool bCommandLineTake = false;
	bool bCommandLineStarted = false;
	bool bCommandLineQuit = false;
	bool bCommandLineSyncTest = false;
	double CommandLineDelay = 0.0;
	double CommandLineSeconds = 0.0;
	double CommandLineStartClock = -1.0;
	FString CommandLineFile;

	/** -HVPPlayScript. */
	FString PlayScript;

	/** -HVPRecordStatus. */
	FString StatusFile;
	FString StatusState;
	/** Why the last take didn't start or finish. */
	FString LastError;
	FString StatusTakeFile;
	double StatusTakeSeconds = 0.0;
	int64 StatusFrames = 0;
	double TakeStartWallSeconds = 0.0;
	double NextStatusWallSeconds = 0.0;
	double NextStopCheckWallSeconds = 0.0;
};
