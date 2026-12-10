#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameflowConfigActor.h"
#include "GameflowControllerComponent.h"
#include "GameflowPath.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHVPGameflowPathsTest, "HVP.Gameflow.Paths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHVPGameflowPathsTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("HVPGameflowPathsTest"));
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);

	AGameflowConfigActor* Config = World->SpawnActor<AGameflowConfigActor>();
	Config->Paths.Add(TEXT("Lobby"), FGameflowPath{ { TEXT("Top"), TEXT("Top/Choose") } });
	Config->Paths.Add(TEXT("DeviceManagement"), FGameflowPath{ { TEXT("XIQ/Menu"), TEXT("  "), TEXT(" XIQ/Interactive ") } });
	Config->Paths.Add(TEXT("Spelling"), FGameflowPath{ { TEXT("Spell") } });

	FString Name;
	TArray<FString> Queue;

	// No paths in use: InitialStates, as before.
	Config->InitialStates = { TEXT("A"), TEXT("B") };
	Config->ResolveStartupFlow(FString(), Name, Queue);
	TestTrue(TEXT("no initial path: initial states"), Name.IsEmpty() && Queue == TArray<FString>{ TEXT("A"), TEXT("B") });

	// The initial path wins over InitialStates.
	Config->InitialPath = TEXT("Lobby");
	Config->ResolveStartupFlow(FString(), Name, Queue);
	TestEqual(TEXT("initial path named"), Name, FString(TEXT("Lobby")));
	TestTrue(TEXT("initial path's states"), Queue == TArray<FString>{ TEXT("Top"), TEXT("Top/Choose") });

	// A remembered path resumes, case-insensitively; blank entries drop and entries trim.
	Config->ResolveStartupFlow(TEXT("devicemanagement"), Name, Queue);
	TestEqual(TEXT("resumed path named"), Name, FString(TEXT("devicemanagement")));
	TestTrue(TEXT("resumed path's states, cleaned"), Queue == TArray<FString>{ TEXT("XIQ/Menu"), TEXT("XIQ/Interactive") });

	// Resume off: every load is the initial flow.
	Config->bResumeActivePath = false;
	Config->ResolveStartupFlow(TEXT("Spelling"), Name, Queue);
	TestEqual(TEXT("resume off: initial path"), Name, FString(TEXT("Lobby")));
	Config->bResumeActivePath = true;

	// A path this actor does not have (another map's): its own initial flow.
	Config->ResolveStartupFlow(TEXT("Elsewhere"), Name, Queue);
	TestEqual(TEXT("unknown active path: initial path"), Name, FString(TEXT("Lobby")));

	// An initial path that is missing falls back to InitialStates.
	AddExpectedError(TEXT("Initial Path 'Missing' is not one of Paths"), EAutomationExpectedErrorFlags::Contains, 1);
	Config->InitialPath = TEXT("Missing");
	Config->ResolveStartupFlow(FString(), Name, Queue);
	TestTrue(TEXT("missing initial path: initial states"), Name.IsEmpty() && Queue == TArray<FString>{ TEXT("A"), TEXT("B") });

	// A path can reset to another (a hub menu): one hop, the other path's start.
	Config->InitialPath = TEXT("Lobby");
	Config->Paths[TEXT("Spelling")].ResetToPath = TEXT("lobby");
	Config->ResolveStartupFlow(TEXT("Spelling"), Name, Queue);
	TestEqual(TEXT("reset-to path: its target named"), Name, FString(TEXT("lobby")));
	TestTrue(TEXT("reset-to path: its target's states"), Queue == TArray<FString>{ TEXT("Top"), TEXT("Top/Choose") });
	Config->Paths[TEXT("Lobby")].ResetToPath = TEXT("Spelling");
	Config->ResolveStartupFlow(TEXT("Spelling"), Name, Queue);
	TestEqual(TEXT("reset-to: one hop, not followed further"), Name, FString(TEXT("lobby")));
	Config->Paths[TEXT("Lobby")].ResetToPath.Reset();

	// Empty: itself. Missing: itself, with an error.
	Config->ResolveStartupFlow(TEXT("DeviceManagement"), Name, Queue);
	TestEqual(TEXT("no reset-to: the path itself"), Name, FString(TEXT("DeviceManagement")));
	AddExpectedError(TEXT("resets to 'Nowhere'"), EAutomationExpectedErrorFlags::Contains, 1);
	Config->Paths[TEXT("Spelling")].ResetToPath = TEXT("Nowhere");
	Config->ResolveStartupFlow(TEXT("Spelling"), Name, Queue);
	TestTrue(TEXT("missing reset-to: the path itself"), Name == TEXT("Spelling") && Queue == TArray<FString>{ TEXT("Spell") });

	TestTrue(TEXT("HasPath is case-insensitive"), Config->HasPath(TEXT("SPELLING")));
	TestFalse(TEXT("HasPath: unknown"), Config->HasPath(TEXT("Nope")));
	Config->Paths[TEXT("Spelling")].ResetToPath.Reset();

	Config->Paths.Add(TEXT("Quiz"), FGameflowPath{ { TEXT("Quiz"), TEXT("Quiz/Ask") } });
	Config->Paths.Add(TEXT("Hub"), FGameflowPath{ { TEXT("HubState") } });
	TestTrue(TEXT("FindPath trims and ignores case"), Config->FindPath(TEXT(" lobby ")) == &Config->Paths[TEXT("Lobby")]);

	// A path started as data: resumes from its stored copy, known here or not.
	const FGameflowPath Custom{ { TEXT(" Custom/One "), TEXT(""), TEXT("Custom/Two") } };
	bool bUsedData = false;
	Config->ResolveStartupFlow(TEXT("Built"), Name, Queue, &Custom, &bUsedData);
	TestTrue(TEXT("data path resumes its own states"), Name == TEXT("Built") && bUsedData
		&& Queue == TArray<FString>{ TEXT("Custom/One"), TEXT("Custom/Two") });
	FGameflowPath CustomReset = Custom;
	CustomReset.ResetToPath = TEXT("hub");
	Config->ResolveStartupFlow(TEXT("Built"), Name, Queue, &CustomReset, &bUsedData);
	TestTrue(TEXT("data path's reset-to is looked up here"), Name == TEXT("hub") && !bUsedData
		&& Queue == TArray<FString>{ TEXT("HubState") });
	Config->ResolveStartupFlow(TEXT("Quiz"), Name, Queue, &Custom, &bUsedData);
	TestTrue(TEXT("stored data wins over a same-named path here"), bUsedData && Queue[0] == TEXT("Custom/One"));
	Config->bResumeActivePath = false;
	Config->ResolveStartupFlow(TEXT("Built"), Name, Queue, &Custom, &bUsedData);
	TestTrue(TEXT("resume off ignores data too"), Name == TEXT("Lobby") && !bUsedData);
	Config->bResumeActivePath = true;

	// The controller starts paths itself: by name (found on the config actor) or as data.
	UGameflowControllerComponent* Controller = NewObject<UGameflowControllerComponent>(Config);
	TestTrue(TEXT("controller: Start Path by name"), Controller->StartPath(TEXT(" quiz ")));
	TestEqual(TEXT("controller: named path's first state"), Controller->CurrentState, FString(TEXT("Quiz")));
	TestTrue(TEXT("controller: Start Path Data"), Controller->StartPathData(TEXT("Built"), Custom));
	TestEqual(TEXT("controller: data path's first state, cleaned"), Controller->CurrentState, FString(TEXT("Custom/One")));
	AddExpectedError(TEXT("no Gameflow Config in the world has that path"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("controller: unknown path"), Controller->StartPath(TEXT("Nope")));
	AddExpectedError(TEXT("the path has no states"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("controller: empty data path"), Controller->StartPathData(TEXT("Empty"), FGameflowPath()));

	// Get Path reads where Start Path looks: the config actors' Paths.
	FGameflowPath Got;
	TestTrue(TEXT("Get Path: a config actor's path"), Controller->GetPath(TEXT(" lobby "), Got)
		&& Got.States == TArray<FString>{ TEXT("Top"), TEXT("Top/Choose") });
	TestTrue(TEXT("Get Path: unknown is false and empty"), !Controller->GetPath(TEXT("Nope"), Got) && Got.States.IsEmpty());

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif
