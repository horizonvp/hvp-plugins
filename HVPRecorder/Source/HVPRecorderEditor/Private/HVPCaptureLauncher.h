#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"

DECLARE_LOG_CATEGORY_EXTERN(LogHVPRecorderEditor, Log, All);

/** Where a capture is. Starting to Finishing: the game is still running. */
enum class EHVPCaptureState : uint8
{
	Starting,
	Recording,
	Finishing,
	Done,
	Failed,
	/** Stopped before its take started. */
	Stopped,
	/** The game ended without finishing it (a crash, or killed). */
	Interrupted,
};

/** One capture: a folder in the output folder, and the game process recording it if this editor launched it. */
struct FHVPCapture
{
	/** The folder's name: <Name>-<date>-<time>. */
	FString Name;
	FString Folder;
	/** The video, once known. */
	FString File;
	/** When the folder was made, local time. */
	FDateTime Created;
	EHVPCaptureState State = EHVPCaptureState::Starting;
	double TakeSeconds = 0.0;
	/** Wall seconds since the take started, for its speed. */
	double WallSeconds = 0.0;
	int64 Frames = 0;
	bool bSound = false;
	/** How it was played (Project Settings > HVP Recorder > Play Scripts), if that was picked. */
	FString PlayScript;
	FString Error;

	/** Launched by this editor: its process. */
	FProcHandle Proc;
	bool bOwned = false;
	bool bStopAsked = false;

	bool IsRunning() const { return State == EHVPCaptureState::Starting || State == EHVPCaptureState::Recording || State == EHVPCaptureState::Finishing; }
};

/**
 * Launches background captures and keeps track of them: each is the project run as its own game process (the
 * running editor's executable, -game -RenderOffScreen), recording through the HVP Recorder's command-line take into
 * a folder of its own under Project Settings > HVP Recorder > Output Folder. The game reports its progress in
 * <folder>/capture.json; a <folder>/capture.stop file asks it to end the take early.
 */
class FHVPCaptureLauncher
{
public:
	static FHVPCaptureLauncher& Get();
	/** Lets go of the processes (they finish on their own) and stops ticking. */
	static void Shutdown();

	/** False, and why, if a capture can't be launched as things are set. */
	bool CanLaunch(FText* OutWhy = nullptr) const;
	/**
	 * Launches one: Name for its folder and video, StopAfterSeconds the take's limit (0: none), PlayScript one of the
	 * project's Play Scripts (empty: the first, if there are any).
	 */
	bool Launch(const FString& Name, float StopAfterSeconds, const FString& PlayScript, FText& OutError);
	/** The game command line a launch would use, for a given folder (shown, and saved beside each take). */
	FString MakeCommandLine(const FString& Folder, const FString& Name, float StopAfterSeconds, const FString& PlayScript) const;

	/** Asks a running capture to end its take now; it's written out as usual. */
	void Stop(const TSharedPtr<FHVPCapture>& Capture);
	/** Deletes a capture's folder, ending its game first if this editor launched it. */
	bool Delete(const TSharedPtr<FHVPCapture>& Capture, FText& OutError);
	void OpenFolder(const TSharedPtr<FHVPCapture>& Capture) const;
	void Play(const TSharedPtr<FHVPCapture>& Capture) const;
	/** Opens the output folder. */
	void OpenOutputFolder() const;

	/** Running ones first, then the most recent (Recent Captures of them). */
	const TArray<TSharedPtr<FHVPCapture>>& GetCaptures() const { return Captures; }
	/** Changes whenever captures are added, removed or reordered. */
	uint32 GetListSerial() const { return ListSerial; }
	/** Reads the running captures' status; rescans the output folder too if bRescan, or every few seconds. */
	void Refresh(bool bRescan);

	~FHVPCaptureLauncher();

private:
	FHVPCaptureLauncher();

	bool Tick(float DeltaTime);
	void Rescan();
	void Sort();
	/** Its capture.json, if there is one; false if not. */
	bool ReadStatus(FHVPCapture& Capture) const;
	void Update(FHVPCapture& Capture);
	void Notify(const FHVPCapture& Capture) const;
	/** Folder is one of the output folder's own and looks like a capture: safe to delete. */
	bool IsCaptureFolder(const FString& Folder) const;

	TArray<TSharedPtr<FHVPCapture>> Captures;
	FTSTicker::FDelegateHandle TickHandle;
	uint32 ListSerial = 1;
	double NextRescan = 0.0;
	FString ScannedFolder;
};

namespace HVPCaptureText
{
	/** m:ss. */
	FText Duration(double Seconds);
	/** What a capture is doing, in a few words. */
	FText Status(const FHVPCapture& Capture);
}
