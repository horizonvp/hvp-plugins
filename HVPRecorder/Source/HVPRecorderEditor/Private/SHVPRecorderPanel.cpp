#include "SHVPRecorderPanel.h"

#include "HVPRecorderSettings.h"
#include "ISettingsModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "HVPRecorderEditor"

namespace HVPRecorderPanel
{
	const TCHAR* const PrefsSection = TEXT("HVPRecorder");

	FHVPCaptureLauncher& Launcher() { return FHVPCaptureLauncher::Get(); }

	TSharedRef<SWidget> SectionHeader(const FText& Title, const FText& Description)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text(Title).Font(FAppStyle::GetFontStyle("HeadingExtraSmall"))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 8.f)
			[
				SNew(STextBlock).Text(Description).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
	}

	TSharedRef<SWidget> Group(TSharedRef<SWidget> Content)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(10.f)
			[
				Content
			];
	}

	TSharedRef<SWidget> Label(const FText& Text)
	{
		return SNew(STextBlock).Text(Text);
	}

	/** A small icon button. */
	TSharedRef<SWidget> IconButton(const FName& Icon, const FText& Tip, FOnClicked OnClicked, TAttribute<bool> IsEnabled = true)
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(Tip)
			.ContentPadding(FMargin(4.f, 2.f))
			.IsEnabled(IsEnabled)
			.OnClicked(OnClicked)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush(Icon))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	FSlateColor StateColor(EHVPCaptureState State)
	{
		switch (State)
		{
		case EHVPCaptureState::Starting:
		case EHVPCaptureState::Recording:
		case EHVPCaptureState::Finishing:   return FStyleColors::Primary;
		case EHVPCaptureState::Done:        return FStyleColors::Success;
		case EHVPCaptureState::Failed:      return FStyleColors::Error;
		default:                            return FStyleColors::Warning;
		}
	}

	FText When(const FDateTime& Local)
	{
		return FText::FromString(Local.ToString(TEXT("%Y-%m-%d %H:%M")));
	}

	/** The take's length: live while it records, empty until there's one. */
	FText Length(const FHVPCapture& Capture)
	{
		const bool bHasLength = Capture.State != EHVPCaptureState::Starting && Capture.State != EHVPCaptureState::Stopped && Capture.TakeSeconds > 0.0;
		return bHasLength ? HVPCaptureText::Duration(Capture.TakeSeconds) : FText::GetEmpty();
	}

	const FName ColumnMarker = TEXT("Marker");
	const FName ColumnName = TEXT("Name");
	const FName ColumnRecorded = TEXT("Recorded");
	const FName ColumnDuration = TEXT("Duration");
	const FName ColumnActions = TEXT("Actions");

	/** A dot in the state's colour; a running capture's breathes. */
	TSharedRef<SWidget> MakeMarker(TSharedPtr<FHVPCapture> Capture)
	{
		return SNew(SBox)
			.WidthOverride(10.f)
			.HeightOverride(10.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.FilledCircle"))
				.DesiredSizeOverride(FVector2D(10.f))
				.ColorAndOpacity_Lambda([Capture]()
				{
					FLinearColor Color = StateColor(Capture->State).GetSpecifiedColor();
					if (Capture->IsRunning())
					{
						Color.A = 0.55f + 0.45f * FMath::Sin(FPlatformTime::Seconds() * 4.0);
					}
					return FSlateColor(Color);
				})
			];
	}

	/** A path under the project shown relative to it. */
	FString Shown(const FString& Path)
	{
		FString Relative = Path;
		FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		if (FPaths::MakePathRelativeTo(Relative, *ProjectDir) && !Relative.StartsWith(TEXT("..")))
		{
			return Relative;
		}
		return Path;
	}
}

using namespace HVPRecorderPanel;

/** One capture in the list: marker, name and status, when it was recorded, how long it is, and its buttons. */
class SHVPCaptureRow : public SMultiColumnTableRow<TSharedPtr<FHVPCapture>>
{
public:
	SLATE_BEGIN_ARGS(SHVPCaptureRow) {}
		SLATE_ARGUMENT(TSharedPtr<FHVPCapture>, Capture)
		SLATE_EVENT(FOnClicked, OnDelete)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Owner)
	{
		Capture = InArgs._Capture;
		OnDelete = InArgs._OnDelete;
		FSuperRowType::Construct(FTableRowArgs().Padding(FMargin(0.f, 4.f)), Owner);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
	{
		const TSharedPtr<FHVPCapture> Item = Capture;
		if (Column == ColumnMarker)
		{
			return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[MakeMarker(Item)];
		}
		if (Column == ColumnName)
		{
			return SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Item->Name))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ToolTipText(FText::FromString(Item->Folder))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text_Lambda([Item]()
					{
						const FText Status = HVPCaptureText::Status(*Item);
						return Item->PlayScript.IsEmpty() ? Status
							: FText::Format(LOCTEXT("ScriptAndStatus", "{0}: {1}"), FText::FromString(Item->PlayScript), Status);
					})
					.ToolTipText_Lambda([Item]() { return HVPCaptureText::Status(*Item); })
					.ColorAndOpacity_Lambda([Item]()
					{
						return Item->State == EHVPCaptureState::Failed || Item->State == EHVPCaptureState::Interrupted
							? StateColor(Item->State) : FSlateColor::UseSubduedForeground();
					})
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				];
		}
		if (Column == ColumnRecorded)
		{
			return SNew(STextBlock)
				.Text(When(Item->Created))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground());
		}
		if (Column == ColumnDuration)
		{
			return SNew(STextBlock).Text_Lambda([Item]() { return Length(*Item); });
		}
		// Actions: Stop while it runs, then Play, Open folder, Delete.
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Stop", "Stop"))
				.ToolTipText(LOCTEXT("StopTip", "End the take now: what's recorded so far is written out as usual, and the game quits."))
				.Visibility_Lambda([Item]() { return Item->IsRunning() ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsEnabled_Lambda([Item]() { return !Item->bStopAsked; })
				.OnClicked_Lambda([Item]()
				{
					Launcher().Stop(Item);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				IconButton("Icons.Play", LOCTEXT("PlayTip", "Play the video"),
					FOnClicked::CreateLambda([Item]()
					{
						Launcher().Play(Item);
						return FReply::Handled();
					}),
					TAttribute<bool>::CreateLambda([Item]() { return !Item->IsRunning() && !Item->File.IsEmpty() && FPaths::FileExists(Item->File); }))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				IconButton("Icons.FolderOpen", LOCTEXT("FolderTip", "Open the capture's folder"),
					FOnClicked::CreateLambda([Item]()
					{
						Launcher().OpenFolder(Item);
						return FReply::Handled();
					}))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				IconButton("Icons.Delete", LOCTEXT("DeleteTip", "Delete the capture's folder (and end its game, if it's running)"), OnDelete)
			];
	}

private:
	TSharedPtr<FHVPCapture> Capture;
	FOnClicked OnDelete;
};

void SHVPRecorderPanel::Construct(const FArguments& InArgs)
{
	CaptureName = TEXT("Capture");
	GConfig->GetString(PrefsSection, TEXT("CaptureName"), CaptureName, GEditorPerProjectIni);
	GConfig->GetString(PrefsSection, TEXT("PlayScript"), PickedPlayScript, GEditorPerProjectIni);
	SyncPlayScripts();
	StopAfterSeconds = UHVPRecorderSettings::Get()->TimeoutSeconds;

	Launcher().Refresh(true);
	SyncItems();

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 8.f, 8.f, 0.f)
		[
			Group(MakeLaunchSection())
		]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(8.f)
		[
			Group(MakeCapturesSection())
		]
	];

	RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateSP(this, &SHVPRecorderPanel::OnTimer));
}

TSharedRef<SWidget> SHVPRecorderPanel::MakeLaunchSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SectionHeader(LOCTEXT("LaunchTitle", "Background capture"),
				LOCTEXT("LaunchDesc", "Runs the game off screen in a process of its own and records it, picture and sound in sync. The editor stays free while it runs, and the game quits when the take ends: when something in it stops the take, or at the limit."))
		]

		// Name, limit, launch.
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				Label(LOCTEXT("NameLabel", "Name:"))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SEditableTextBox)
				.Text_Lambda([this]() { return FText::FromString(CaptureName); })
				.ToolTipText(LOCTEXT("NameTip", "The capture's name: its folder is <Name>-<date>-<time>, and its video <Name>.mp4."))
				.OnTextChanged_Lambda([this](const FText& Text) { CaptureName = Text.ToString(); })
			]
			// Only for a project with more than one way to play it.
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]() { return GetPlayScript().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					Label(LOCTEXT("PlayScriptLabel", "Play script:"))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SComboBox<TSharedPtr<FString>>)
					.OptionsSource(&PlayScripts)
					.ToolTipText(LOCTEXT("PlayScriptTip", "How the game is played for the capture. The list is Play Scripts in the settings; what each does is up to the project."))
					.OnComboBoxOpening(this, &SHVPRecorderPanel::SyncPlayScripts)
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> Option) { return SNew(STextBlock).Text(FText::FromString(*Option)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Option, ESelectInfo::Type)
					{
						if (Option)
						{
							PickedPlayScript = *Option;
						}
					})
					[
						SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(GetPlayScript()); })
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				Label(LOCTEXT("LimitLabel", "Stop after (s):"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SBox).WidthOverride(90.f)
				[
					SNew(SSpinBox<float>)
					.MinValue(0.f)
					.MaxSliderValue(1800.f)
					.Delta(5.f)
					.MinDesiredWidth(80.f)
					.MinFractionalDigits(0)
					.MaxFractionalDigits(0)
					.ToolTipText(LOCTEXT("LimitTip", "The longest the take runs, in seconds of the take (0: no limit). Something in the game can end it sooner. Defaults to Timeout Seconds in the settings."))
					.Value_Lambda([this]() { return StopAfterSeconds; })
					.OnValueChanged_Lambda([this](float Value) { StopAfterSeconds = Value; })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
				.Text(LOCTEXT("Launch", "Launch"))
				.ToolTipText_Lambda([]()
				{
					FText Why;
					return Launcher().CanLaunch(&Why) ? LOCTEXT("LaunchTip", "Launch a background capture with these settings.") : Why;
				})
				.IsEnabled_Lambda([]() { return Launcher().CanLaunch(); })
				.OnClicked(this, &SHVPRecorderPanel::OnLaunch)
			]
		]

		// What it'll be, with the settings a click away.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &SHVPRecorderPanel::GetSummary)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("SettingsTip", "Project Settings > Plugins > HVP Recorder"))
				.OnClicked_Lambda([]()
				{
					if (ISettingsModule* Settings = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
					{
						Settings->ShowViewer("Project", "Plugins", "HVPRecorderSettings");
					}
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("Icons.Settings")).ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("Settings", "Settings"))
					]
				]
			]
		]

		// Why it can't launch, or how the last launch went.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text_Lambda([this]()
			{
				FText Why;
				return Launcher().CanLaunch(&Why) ? Message : Why;
			})
			.ColorAndOpacity_Lambda([this]()
			{
				return (!Launcher().CanLaunch() || bMessageIsError) ? FStyleColors::Error : FStyleColors::Foreground;
			})
			.Visibility_Lambda([this]()
			{
				return (!Launcher().CanLaunch() || !Message.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
			})
		];
}

TSharedRef<SWidget> SHVPRecorderPanel::MakeCapturesSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SectionHeader(LOCTEXT("CapturesTitle", "Captures"),
					LOCTEXT("CapturesDesc", "Running, then the most recent in the Output Folder."))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					IconButton("Icons.Refresh", LOCTEXT("RefreshTip", "Look in the Output Folder again"), FOnClicked::CreateLambda([this]()
					{
						Launcher().Refresh(true);
						SyncItems();
						return FReply::Handled();
					}))
				]
			]
		]

		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(List, SListView<FCapturePtr>)
				.ListItemsSource(&Items)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SHVPRecorderPanel::OnGenerateRow)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(ColumnMarker).FixedWidth(28.f).DefaultLabel(FText::GetEmpty()).VAlignCell(VAlign_Center)
					+ SHeaderRow::Column(ColumnName).FillWidth(1.f).DefaultLabel(LOCTEXT("ColumnName", "Capture")).VAlignCell(VAlign_Center)
					+ SHeaderRow::Column(ColumnRecorded).FixedWidth(130.f).DefaultLabel(LOCTEXT("ColumnRecorded", "Recorded")).VAlignCell(VAlign_Center)
					+ SHeaderRow::Column(ColumnDuration).FixedWidth(80.f).DefaultLabel(LOCTEXT("ColumnDuration", "Duration"))
						.HAlignHeader(HAlign_Center).HAlignCell(HAlign_Center).VAlignCell(VAlign_Center)
					+ SHeaderRow::Column(ColumnActions).FixedWidth(150.f).DefaultLabel(FText::GetEmpty()).HAlignCell(HAlign_Right).VAlignCell(VAlign_Center)
				)
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoCaptures", "No captures yet."))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([this]() { return Items.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			]
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([]() { return FText::FromString(Shown(UHVPRecorderSettings::Get()->GetOutputFolder())); })
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.OverflowPolicy(ETextOverflowPolicy::MiddleEllipsis)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("OpenOutputTip", "Open the Output Folder"))
				.OnClicked_Lambda([]()
				{
					Launcher().OpenOutputFolder();
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("Icons.FolderOpen")).ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("OpenOutput", "Output Folder"))
					]
				]
			]
		];
}

TSharedRef<ITableRow> SHVPRecorderPanel::OnGenerateRow(FCapturePtr Capture, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(SHVPCaptureRow, Owner)
		.Capture(Capture)
		.OnDelete(FOnClicked::CreateSP(this, &SHVPRecorderPanel::OnDelete, Capture));
}

FText SHVPRecorderPanel::GetSummary() const
{
	const UHVPRecorderSettings* Settings = UHVPRecorderSettings::Get();
	const FText Map = Settings->Map.IsValid() ? FText::FromString(Settings->Map.GetAssetName()) : LOCTEXT("DefaultMap", "the Game Default Map");
	int32 Scripts = 0;
	for (const FFilePath& Script : Settings->PythonStartupScripts)
	{
		Scripts += Script.FilePath.TrimStartAndEnd().IsEmpty() ? 0 : 1;
	}
	// The numbers as written (FText would group 1600 as 1,600).
	FString Extras;
	if (Scripts > 0)
	{
		Extras += FString::Printf(TEXT("; %d startup %s"), Scripts, Scripts == 1 ? TEXT("script") : TEXT("scripts"));
	}
	if (Settings->StartupCommands.Num() > 0)
	{
		Extras += FString::Printf(TEXT("%s%d startup %s"), Scripts > 0 ? TEXT(" and ") : TEXT("; "), Settings->StartupCommands.Num(),
			Settings->StartupCommands.Num() == 1 ? TEXT("command") : TEXT("commands"));
	}
	return FText::Format(LOCTEXT("Summary", "{0} at {1} fps, {2}, from {3}{4}."),
		FText::FromString(FString::Printf(TEXT("%dx%d"), Settings->Resolution.X, Settings->Resolution.Y)),
		FText::FromString(FString::FromInt(Settings->FrameRate)),
		Settings->bRecordSound ? LOCTEXT("WithSound", "with sound") : LOCTEXT("VideoOnly", "video only"), Map, FText::FromString(Extras));
}

FString SHVPRecorderPanel::GetPlayScript() const
{
	const TArray<FString> Names = UHVPRecorderSettings::Get()->GetPlayScripts();
	return Names.Contains(PickedPlayScript) ? PickedPlayScript : Names.IsEmpty() ? FString() : Names[0];
}

void SHVPRecorderPanel::SyncPlayScripts()
{
	PlayScripts.Reset();
	for (const FString& Name : UHVPRecorderSettings::Get()->GetPlayScripts())
	{
		PlayScripts.Add(MakeShared<FString>(Name));
	}
}

void SHVPRecorderPanel::SyncItems()
{
	Items = Launcher().GetCaptures();
	SeenSerial = Launcher().GetListSerial();
	if (List)
	{
		List->RequestListRefresh();
	}
}

EActiveTimerReturnType SHVPRecorderPanel::OnTimer(double InCurrentTime, float InDeltaTime)
{
	Launcher().Refresh(false);
	if (SeenSerial != Launcher().GetListSerial())
	{
		SyncItems();
	}
	return EActiveTimerReturnType::Continue;
}

FReply SHVPRecorderPanel::OnLaunch()
{
	GConfig->SetString(PrefsSection, TEXT("CaptureName"), *CaptureName, GEditorPerProjectIni);
	GConfig->SetString(PrefsSection, TEXT("PlayScript"), *GetPlayScript(), GEditorPerProjectIni);
	FText Error;
	if (Launcher().Launch(CaptureName, StopAfterSeconds, GetPlayScript(), Error))
	{
		Message = FText::Format(LOCTEXT("Launched", "Launched {0}."), FText::FromString(Launcher().GetCaptures().IsEmpty() ? CaptureName : Launcher().GetCaptures()[0]->Name));
		bMessageIsError = false;
	}
	else
	{
		Message = Error;
		bMessageIsError = true;
	}
	SyncItems();
	return FReply::Handled();
}

FReply SHVPRecorderPanel::OnDelete(FCapturePtr Capture)
{
	const FText Question = Capture->IsRunning()
		? FText::Format(LOCTEXT("DeleteRunning", "{0} is still running. End its game and delete its folder?\n\n{1}"), FText::FromString(Capture->Name), FText::FromString(Capture->Folder))
		: FText::Format(LOCTEXT("DeleteDone", "Delete {0} and everything in its folder?\n\n{1}"), FText::FromString(Capture->Name), FText::FromString(Capture->Folder));
	if (FMessageDialog::Open(EAppMsgType::YesNo, Question, LOCTEXT("DeleteTitle", "Delete capture")) != EAppReturnType::Yes)
	{
		return FReply::Handled();
	}
	FText Error;
	if (!Launcher().Delete(Capture, Error))
	{
		Message = Error;
		bMessageIsError = true;
	}
	SyncItems();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
