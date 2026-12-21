#pragma once

#include "CoreMinimal.h"
#include "HVPCaptureLauncher.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

/**
 * Window > HVP Recorder: launches a background capture with Project Settings > Plugins > HVP Recorder, and lists
 * the captures running and recently finished, each with Stop, Play, Open folder and Delete. Reads the launcher
 * twice a second; it holds no state of its own beyond what's typed in.
 */
class SHVPRecorderPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SHVPRecorderPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	using FCapturePtr = TSharedPtr<FHVPCapture>;

	TSharedRef<SWidget> MakeLaunchSection();
	TSharedRef<SWidget> MakeCapturesSection();
	TSharedRef<ITableRow> OnGenerateRow(FCapturePtr Capture, const TSharedRef<STableViewBase>& Owner);
	EActiveTimerReturnType OnTimer(double InCurrentTime, float InDeltaTime);
	FReply OnLaunch();
	FReply OnDelete(FCapturePtr Capture);
	FText GetSummary() const;
	/** The play script to launch with: the one picked, if the project still has it, else its first. Empty if it has none. */
	FString GetPlayScript() const;
	void SyncPlayScripts();
	void SyncItems();

	FString CaptureName;
	FString PickedPlayScript;
	TArray<TSharedPtr<FString>> PlayScripts;
	float StopAfterSeconds = 600.f;
	FText Message;
	bool bMessageIsError = false;

	TArray<FCapturePtr> Items;
	TSharedPtr<SListView<FCapturePtr>> List;
	uint32 SeenSerial = 0;
};
