#include "HVPCaptureLauncher.h"
#include "HVPRecorderSettings.h"
#include "SHVPRecorderPanel.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"

DEFINE_LOG_CATEGORY(LogHVPRecorderEditor);

#define LOCTEXT_NAMESPACE "HVPRecorderEditor"

/** Window > HVP Recorder, plus HVPCapture.Launch/List/Stop/Delete/Window console commands for the same from the console or -ExecCmds. */
class FHVPRecorderEditorModule : public IModuleInterface
{
public:
	static inline const FName TabName = TEXT("HVPRecorder");
	static inline const FName IconName = TEXT("LevelEditor.Tabs.Cinematics");

	virtual void StartupModule() override
	{
		if (!GIsEditor || IsRunningCommandlet())
		{
			return;
		}

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
			{
				return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SHVPRecorderPanel)];
			}))
			.SetDisplayName(LOCTEXT("TabTitle", "HVP Recorder"))
			.SetTooltipText(LOCTEXT("TabTooltip", "Launch background captures of the game, and open or delete the ones made."))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), IconName))
			.SetMenuType(ETabSpawnerMenuType::Hidden);

		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FHVPRecorderEditorModule::RegisterMenus));

		RegisterCommands();
		bStarted = true;
	}

	virtual void ShutdownModule() override
	{
		if (!bStarted)
		{
			return;
		}

		// Lets go of the games it launched: they finish their takes on their own.
		FHVPCaptureLauncher::Shutdown();

		for (IConsoleObject* Command : Commands)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Command);
		}
		Commands.Reset();

		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
		}
	}

private:
	TArray<IConsoleObject*> Commands;
	bool bStarted = false;

	/**
	 * The capture a command names: by its folder's name (Name-yyyyMMdd-HHmmss), or by the name it was launched with
	 * for the latest of that name. Logs if there's none.
	 */
	static TSharedPtr<FHVPCapture> FindCapture(const TArray<FString>& Args)
	{
		if (Args.IsEmpty())
		{
			UE_LOG(LogHVPRecorderEditor, Error, TEXT("Name a capture (HVPCapture.List lists them)."));
			return nullptr;
		}
		FHVPCaptureLauncher::Get().Refresh(true);
		const TArray<TSharedPtr<FHVPCapture>>& Captures = FHVPCaptureLauncher::Get().GetCaptures();
		for (const TSharedPtr<FHVPCapture>& Capture : Captures)
		{
			if (Capture->Name.Equals(Args[0], ESearchCase::IgnoreCase))
			{
				return Capture;
			}
		}
		// Running ones first, then newest first: the first match is the latest.
		const FString Prefix = Args[0] + TEXT("-");
		for (const TSharedPtr<FHVPCapture>& Capture : Captures)
		{
			if (Capture->Name.StartsWith(Prefix, ESearchCase::IgnoreCase))
			{
				return Capture;
			}
		}
		UE_LOG(LogHVPRecorderEditor, Error, TEXT("No capture %s in the list (HVPCapture.List lists them)."), *Args[0]);
		return nullptr;
	}

	void RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		UToolMenu* WindowMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
		if (!WindowMenu)
		{
			return;
		}
		FToolMenuSection& Section = WindowMenu->FindOrAddSection("WindowLayout");
		Section.AddMenuEntry(
			"OpenHVPRecorder",
			LOCTEXT("MenuLabel", "HVP Recorder"),
			LOCTEXT("MenuTooltip", "Launch background captures of the game, and open or delete the ones made."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), IconName),
			FUIAction(FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(TabName); })));
	}

	void RegisterCommands()
	{
		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("HVPCapture.Launch"),
			TEXT("HVPCapture.Launch [Name] [Seconds] [Play Script]: launches a background capture with Project Settings > Plugins > HVP Recorder, as Window > HVP Recorder does. Seconds limits the take (default: Timeout Seconds; 0: none). Play Script is one of the project's (default: the first)."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				const FString Name = Args.Num() > 0 ? Args[0] : FString(TEXT("Capture"));
				float Seconds = UHVPRecorderSettings::Get()->TimeoutSeconds;
				if (Args.Num() > 1)
				{
					LexFromString(Seconds, *Args[1]);
				}
				// The rest of the line: a play script's name may have spaces.
				FString PlayScript;
				for (int32 Index = 2; Index < Args.Num(); ++Index)
				{
					PlayScript += (Index > 2 ? TEXT(" ") : TEXT("")) + Args[Index];
				}
				FText Error;
				if (!FHVPCaptureLauncher::Get().Launch(Name, Seconds, PlayScript.TrimQuotes(), Error))
				{
					UE_LOG(LogHVPRecorderEditor, Error, TEXT("Couldn't launch a capture: %s"), *Error.ToString());
					return;
				}
				const TArray<TSharedPtr<FHVPCapture>>& Captures = FHVPCaptureLauncher::Get().GetCaptures();
				UE_LOG(LogHVPRecorderEditor, Display, TEXT("Launched a capture into %s"), Captures.IsEmpty() ? TEXT("?") : *Captures[0]->Folder);
			})));

		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("HVPCapture.List"),
			TEXT("Lists the captures Window > HVP Recorder shows: running, then the most recent."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				FHVPCaptureLauncher::Get().Refresh(true);
				for (const TSharedPtr<FHVPCapture>& Capture : FHVPCaptureLauncher::Get().GetCaptures())
				{
					UE_LOG(LogHVPRecorderEditor, Display, TEXT("%s: %s, %s (%s)"), *Capture->Name, *HVPCaptureText::Status(*Capture).ToString(),
						Capture->TakeSeconds > 0.0 ? *HVPCaptureText::Duration(Capture->TakeSeconds).ToString() : TEXT("no length yet"), *Capture->Folder);
				}
			})));

		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("HVPCapture.Stop"),
			TEXT("HVPCapture.Stop <Name>: ends a running capture's take now (by its folder's name, or the latest launched with Name), as its Stop button does. The take is written out as usual."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				if (const TSharedPtr<FHVPCapture> Capture = FindCapture(Args))
				{
					FHVPCaptureLauncher::Get().Stop(Capture);
				}
			})));

		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("HVPCapture.Delete"),
			TEXT("HVPCapture.Delete <Name>: deletes a capture's folder (by its folder's name, or the latest launched with Name), as its Delete button does (ending its game first if this editor launched it)."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				if (const TSharedPtr<FHVPCapture> Capture = FindCapture(Args))
				{
					FText Error;
					if (FHVPCaptureLauncher::Get().Delete(Capture, Error))
					{
						UE_LOG(LogHVPRecorderEditor, Display, TEXT("Deleted %s"), *Capture->Folder);
					}
					else
					{
						UE_LOG(LogHVPRecorderEditor, Error, TEXT("Couldn't delete %s: %s"), *Capture->Name, *Error.ToString());
					}
				}
			})));

		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("HVPCapture.Window"),
			TEXT("Opens Window > HVP Recorder."),
			FConsoleCommandDelegate::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(TabName); })));
	}
};

IMPLEMENT_MODULE(FHVPRecorderEditorModule, HVPRecorderEditor)

#undef LOCTEXT_NAMESPACE
