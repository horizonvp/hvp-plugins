#include "GameflowConfigActor.h"

#include "Engine/World.h"
#include "GameflowBlueprintLibrary.h"
#include "GameflowControllerComponent.h"
#include "GameflowPathSubsystem.h"
#include "TimerManager.h"

AGameflowConfigActor::AGameflowConfigActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void AGameflowConfigActor::BeginPlay()
{
	Super::BeginPlay();

	// Bindings go in unconditionally and first: they have to be in place before anything requests a
	// state, including whoever drives the flow when this actor isn't the one starting it.
	InstallLevelBindings();

	if (!bApplyOnBeginPlay)
	{
		return;
	}
	if (StartDelaySeconds > 0.0f)
	{
		GetWorldTimerManager().SetTimer(StartDelayTimer, this, &AGameflowConfigActor::Apply, StartDelaySeconds, /*bLoop=*/false);
	}
	else
	{
		Apply();
	}
}

void AGameflowConfigActor::Apply()
{
	InstallLevelBindings();
	if (!StartInitialSequence())
	{
		// No player controller yet, so no gameflow controller to start. Retry every frame until
		// there is one; Tick turns itself back off the moment it succeeds.
		SetActorTickEnabled(true);
	}
}

void AGameflowConfigActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (StartInitialSequence())
	{
		SetActorTickEnabled(false);
	}
}

UGameflowLevelBindingComponent* AGameflowConfigActor::InstallLevelBindings()
{
	if (bBindingsInstalled)
	{
		return TargetBindingComponent;
	}
	if (LevelBindings.IsEmpty())
	{
		bBindingsInstalled = true;
		return nullptr;
	}

	TargetBindingComponent = ResolveBindingComponent();
	if (!TargetBindingComponent)
	{
		UE_LOG(LogHVPGameflow, Error, TEXT("%s: no level-binding component available — %d binding(s) not installed"),
			*GetName(), LevelBindings.Num());
		return nullptr;
	}
	bBindingsInstalled = true;

	for (const TPair<FString, FGameflowLevelBinding>& Pair : LevelBindings)
	{
		const FString Key = Pair.Key.TrimStartAndEnd();
		if (Key.IsEmpty())
		{
			UE_LOG(LogHVPGameflow, Warning, TEXT("%s: level binding with an empty state key ignored"), *GetName());
			continue;
		}

		// TMap<FString> keys compare case-insensitively, matching how the gameflow compares states.
		const bool bAlreadyBound = TargetBindingComponent->Bindings.Contains(Key);
		if (bAlreadyBound && !bOverrideExistingBindings)
		{
			UE_LOG(LogHVPGameflow, Log,
				TEXT("%s: '%s' is already bound on %s — keeping the placed binding"),
				*GetName(), *Key, *GetNameSafe(TargetBindingComponent->GetOwner()));
			continue;
		}

		TargetBindingComponent->Bindings.Add(Key, Pair.Value);
		UE_LOG(LogHVPGameflow, Log, TEXT("%s: bound '%s' -> %s%s"),
			*GetName(), *Key, *Pair.Value.Level.GetAssetName(),
			bAlreadyBound ? TEXT(" (overriding)") : TEXT(""));
	}

	return TargetBindingComponent;
}

bool AGameflowConfigActor::StartInitialSequence()
{
	if (bSequenceStarted)
	{
		return true;
	}

	UGameflowControllerComponent* Controller = UGameflowBlueprintLibrary::FindOrAddController(this);
	if (!Controller)
	{
		return false;
	}
	bSequenceStarted = true;

	UGameflowPathSubsystem* PathMemory = UGameflowPathSubsystem::Get(this);
	FString PathName;
	TArray<FString> Queue;
	ResolveStartupFlow(PathMemory ? PathMemory->GetActivePath() : FString(), PathName, Queue);
	if (Queue.IsEmpty())
	{
		return true;
	}

	if (bSkipIfFlowAlreadyStarted && (!Controller->CurrentState.IsEmpty() || !Controller->TransitionQueue.IsEmpty()))
	{
		UE_LOG(LogHVPGameflow, Log,
			TEXT("%s: gameflow already running (state '%s') — initial sequence skipped"),
			*GetName(), *Controller->CurrentState);
		return true;
	}

	// Every binding component has to be listening before the first state is requested, or that
	// state's sublevel never registers its entry requirement and the state is entered early. Their
	// own BeginPlay usually handles it; when the player controller spawned late they are waiting on
	// tick, and tick order is no guarantee. This is.
	for (UGameflowLevelBindingComponent* Component : UGameflowBlueprintLibrary::GetAllGameflowLevelBindings(this))
	{
		Component->EnsureBoundToController();
	}

	if (PathMemory && !PathName.IsEmpty())
	{
		PathMemory->SetActivePath(PathName);
	}
	UE_LOG(LogHVPGameflow, Log, TEXT("%s: starting %s — %d state(s), first '%s'"),
		*GetName(), PathName.IsEmpty() ? TEXT("initial sequence") : *FString::Printf(TEXT("path '%s'"), *PathName),
		Queue.Num(), *Queue[0]);
	Controller->StartTransitionQueue(Queue);
	return true;
}

void AGameflowConfigActor::ResolveStartupFlow(const FString& ActivePath, FString& OutPathName, TArray<FString>& OutQueue) const
{
	OutPathName.Reset();
	OutQueue.Reset();

	const FString Active = ActivePath.TrimStartAndEnd();
	if (bResumeActivePath && !Active.IsEmpty())
	{
		if (const FGameflowPath* Path = Paths.Find(Active))
		{
			// The path can name another to reset to: one hop, not followed further.
			FString Resumed = Active;
			const FString ResetTo = Path->ResetToPath.TrimStartAndEnd();
			if (!ResetTo.IsEmpty())
			{
				if (const FGameflowPath* Target = Paths.Find(ResetTo))
				{
					Resumed = ResetTo;
					Path = Target;
				}
				else
				{
					UE_LOG(LogHVPGameflow, Error, TEXT("%s: path '%s' resets to '%s', which is not one of Paths — restarting '%s'"),
						*GetName(), *Active, *ResetTo, *Active);
				}
			}
			OutPathName = Resumed;
			OutQueue = CleanQueue(Path->States, *FString::Printf(TEXT("path '%s'"), *Resumed));
			return;
		}
		// Another map's path, most likely: this one starts its own flow.
		UE_LOG(LogHVPGameflow, Log, TEXT("%s: active path '%s' is not one of this actor's paths — starting the initial flow"),
			*GetName(), *Active);
	}

	const FString Initial = InitialPath.TrimStartAndEnd();
	if (!Initial.IsEmpty())
	{
		if (const FGameflowPath* Path = Paths.Find(Initial))
		{
			if (!InitialStates.IsEmpty())
			{
				UE_LOG(LogHVPGameflow, Warning, TEXT("%s: Initial Path '%s' is set, so Initial States (%d) are ignored"),
					*GetName(), *Initial, InitialStates.Num());
			}
			OutPathName = Initial;
			OutQueue = CleanQueue(Path->States, *FString::Printf(TEXT("path '%s'"), *Initial));
			return;
		}
		UE_LOG(LogHVPGameflow, Error, TEXT("%s: Initial Path '%s' is not one of Paths — falling back to Initial States"),
			*GetName(), *Initial);
	}
	OutQueue = CleanQueue(InitialStates, TEXT("Initial States"));
}

bool AGameflowConfigActor::StartPath(const FString& PathName)
{
	const FString Name = PathName.TrimStartAndEnd();
	const FGameflowPath* Path = Paths.Find(Name);
	if (!Path)
	{
		UE_LOG(LogHVPGameflow, Error, TEXT("%s: StartPath('%s'): no such path"), *GetName(), *Name);
		return false;
	}
	const TArray<FString> Queue = CleanQueue(Path->States, *FString::Printf(TEXT("path '%s'"), *Name));
	if (Queue.IsEmpty())
	{
		UE_LOG(LogHVPGameflow, Error, TEXT("%s: StartPath('%s'): the path has no states"), *GetName(), *Name);
		return false;
	}
	UGameflowControllerComponent* Controller = UGameflowBlueprintLibrary::FindOrAddController(this);
	if (!Controller)
	{
		UE_LOG(LogHVPGameflow, Error, TEXT("%s: StartPath('%s'): no gameflow controller yet"), *GetName(), *Name);
		return false;
	}

	// Recorded before the first state is requested, so its handlers already see the new path.
	if (UGameflowPathSubsystem* PathMemory = UGameflowPathSubsystem::Get(this))
	{
		PathMemory->SetActivePath(Name);
	}
	UE_LOG(LogHVPGameflow, Log, TEXT("%s: starting path '%s' — %d state(s), first '%s'"),
		*GetName(), *Name, Queue.Num(), *Queue[0]);
	Controller->StartTransitionQueue(Queue);
	return true;
}

bool AGameflowConfigActor::HasPath(const FString& PathName) const
{
	return Paths.Contains(PathName.TrimStartAndEnd());
}

TArray<FString> AGameflowConfigActor::CleanQueue(const TArray<FString>& States, const TCHAR* What) const
{
	TArray<FString> Queue;
	Queue.Reserve(States.Num());
	for (const FString& State : States)
	{
		const FString Trimmed = State.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			UE_LOG(LogHVPGameflow, Warning, TEXT("%s: empty entry in %s ignored"), *GetName(), What);
			continue;
		}
		Queue.Add(Trimmed);
	}
	return Queue;
}

UGameflowLevelBindingComponent* AGameflowConfigActor::ResolveBindingComponent()
{
	// A component on a Blueprint subclass of this actor is unambiguous authoring — prefer it over
	// whatever the world sweep turns up first.
	if (UGameflowLevelBindingComponent* Own = FindComponentByClass<UGameflowLevelBindingComponent>())
	{
		return Own;
	}
	return UGameflowBlueprintLibrary::FindOrAddLevelBinding(this);
}
