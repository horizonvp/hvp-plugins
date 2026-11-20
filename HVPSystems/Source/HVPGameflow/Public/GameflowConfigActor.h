#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Info.h"
#include "GameflowLevelBindingComponent.h"
#include "GameflowPath.h"
#include "GameflowConfigActor.generated.h"

class UGameflowControllerComponent;

/**
 * Level-authored startup configuration for the gameflow — entirely optional.
 *
 * The dependency runs one way: nothing in the gameflow system knows this class exists. The
 * controller and the level-binding component behave identically whether or not one of these is in
 * the map. Drop one into a level and it primes the pump on BeginPlay:
 *
 *  1. Installs LevelBindings onto the level's UGameflowLevelBindingComponent — the one already in
 *     the map if there is one, otherwise one lazily added to the world settings (see
 *     UGameflowBlueprintLibrary::GetGameflowLevelBinding). Existing entries win unless
 *     bOverrideExistingBindings is set, so hand-authored bindings are never clobbered.
 *  2. Runs its initial flow as a transition queue: the first state is requested, and each
 *     ContinueToNextState from there walks the rest. The initial flow is the path named by
 *     InitialPath, or InitialStates when that is empty.
 *
 * Paths are separate flows the experience can branch into: a lobby (the initial flow) offers a
 * choice, and the choice calls the gameflow controller's StartPath (or this actor's), which
 * replaces the queue with that path's states. The path started is remembered for
 * the game instance (UGameflowPathSubsystem), and with bResumeActivePath a reload of the map
 * starts that path again instead of the initial flow: a reset returns to the start of the chosen
 * path, not to the lobby. The controller's ClearActivePath forgets it.
 *
 * A path need not be known here at all: the controller's Start Path Data starts a value built in
 * Blueprint, and the subsystem keeps a copy of it, so a reload resumes it too.
 *
 * Startup is deferred until the player controller (and therefore the gameflow controller) exists,
 * and every level-binding component in the world is bound to the controller before the first state
 * is requested — otherwise the first state's sublevel would miss its own entry gate.
 *
 * Placing two of these in one map is fine as long as only one carries an initial flow:
 * bSkipIfFlowAlreadyStarted keeps a config actor in a streamed-in sublevel from yanking a running
 * flow back to the beginning.
 */
UCLASS(Blueprintable, BlueprintType, ClassGroup = (HVP), meta = (DisplayName = "Gameflow Config"))
class HVPGAMEFLOW_API AGameflowConfigActor : public AInfo
{
	GENERATED_BODY()

public:
	AGameflowConfigActor();

	// --- Level bindings ---

	/** State (subtree root) -> sublevel, copied onto the level's binding component at BeginPlay. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Levels")
	TMap<FString, FGameflowLevelBinding> LevelBindings;

	/** Replace bindings the target component already has for the same key instead of keeping them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Levels")
	bool bOverrideExistingBindings = false;

	// --- Paths ---

	/**
	 * Named flows, each its own transition queue, keyed case-insensitively. StartPath runs one.
	 * The only copy of each list: the controller is handed a copy when a path starts.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Paths")
	TMap<FString, FGameflowPath> Paths;

	/**
	 * When the map loads having already started a path this game instance (StartPath, then a
	 * reload: the headset-off reset, say), start that path again instead of the initial flow.
	 * Off: every load starts the initial flow.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Paths")
	bool bResumeActivePath = true;

	// --- Startup sequence ---

	/**
	 * The path (a key of Paths) to start on startup: the outermost flow, such as the lobby that leads
	 * to the others. Takes precedence over InitialStates.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Startup")
	FString InitialPath;

	/**
	 * States to walk through on startup, in order, when InitialPath is empty. The first is requested
	 * immediately; the rest sit in the controller's transition queue for ContinueToNextState. Leave
	 * both empty to configure bindings only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Startup")
	TArray<FString> InitialStates;

	/** Uncheck to configure everything by hand and call Apply() yourself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Startup")
	bool bApplyOnBeginPlay = true;

	/** Grace period before the first state is requested — for splash fades, late-spawning rigs, XR handshakes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Startup",
		meta = (ClampMin = "0.0", EditCondition = "bApplyOnBeginPlay"))
	float StartDelaySeconds = 0.0f;

	/** Don't start the sequence if the gameflow has already left its initial state or has a queue. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow|Startup")
	bool bSkipIfFlowAlreadyStarted = true;

	// --- Manual driving ---

	/**
	 * Install the bindings and start the sequence, retrying each frame until the gameflow controller
	 * exists. One-shot: both halves are guarded, so calling this again does nothing. Drive the
	 * controller directly to re-run a flow.
	 */
	UFUNCTION(BlueprintCallable, Category = "Gameflow")
	void Apply();

	/** Copy LevelBindings onto the resolved binding component. Returns the component written to. */
	UFUNCTION(BlueprintCallable, Category = "Gameflow")
	UGameflowLevelBindingComponent* InstallLevelBindings();

	/**
	 * Start the initial flow (the resumed path, InitialPath or InitialStates) as the controller's
	 * transition queue. Returns false only while the gameflow controller doesn't exist yet (caller
	 * should retry); a skip under bSkipIfFlowAlreadyStarted counts as done and returns true.
	 */
	UFUNCTION(BlueprintCallable, Category = "Gameflow")
	bool StartInitialSequence();

	// --- Paths ---

	/**
	 * Replace the transition queue with a path's states and request its first, recording it as the
	 * active path. False (with a log) for an unknown or empty path, or before the gameflow
	 * controller exists.
	 */
	UFUNCTION(BlueprintCallable, Category = "Gameflow|Paths")
	bool StartPath(const FString& PathName);

	/** Is PathName one of Paths' keys (case-insensitive)? */
	UFUNCTION(BlueprintPure, Category = "Gameflow|Paths")
	bool HasPath(const FString& PathName) const;

	/** The path a name refers to here (Paths, case-insensitive, trimmed). Null if none. */
	const FGameflowPath* FindPath(const FString& PathName) const;

	/**
	 * The startup choice, without a world: the path to start (empty for InitialStates) and its
	 * queue, trimmed of blank entries. ActivePath is the remembered path, honoured when
	 * bResumeActivePath is set and it is known here, or when ActivePathData carries its states
	 * (a path started as data); either way its ResetToPath, when set, is looked up here.
	 * bOutUsedActivePathData: the queue came from ActivePathData itself (no reset-to hop).
	 */
	void ResolveStartupFlow(const FString& ActivePath, FString& OutPathName, TArray<FString>& OutQueue,
		const FGameflowPath* ActivePathData = nullptr, bool* bOutUsedActivePathData = nullptr) const;

	/** States, trimmed, with blank entries dropped (each logged against Context). */
	static TArray<FString> CleanQueue(const TArray<FString>& States, const FString& Context);

	/** The binding component this actor writes to — resolved at BeginPlay, null before that. */
	UFUNCTION(BlueprintPure, Category = "Gameflow")
	UGameflowLevelBindingComponent* GetTargetBindingComponent() const { return TargetBindingComponent; }

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	/** A component on this actor if a subclass added one, else the world's (see FindOrAddLevelBinding). */
	UGameflowLevelBindingComponent* ResolveBindingComponent();

	UPROPERTY(Transient)
	TObjectPtr<UGameflowLevelBindingComponent> TargetBindingComponent;

	bool bBindingsInstalled = false;
	bool bSequenceStarted = false;

	FTimerHandle StartDelayTimer;
};
