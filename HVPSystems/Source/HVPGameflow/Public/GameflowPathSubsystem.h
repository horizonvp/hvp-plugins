#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GameflowPathSubsystem.generated.h"

/**
 * Which gameflow path the app is on, kept for the life of the game instance so it outlives level
 * loads. The gameflow controller lives on the player controller and goes with every level change;
 * this does not. AGameflowConfigActor records the path it starts here, and on BeginPlay (with
 * bResumeActivePath) starts the recorded path again instead of its initial one, so reopening the
 * map (a reset, say) lands at the start of the path the visitor chose, not back in the lobby
 * before it.
 *
 * Nothing here drives the flow: it is one remembered name. See AGameflowConfigActor::Paths.
 */
UCLASS()
class HVPGAMEFLOW_API UGameflowPathSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** The path last started (by name, as keyed in a config actor's Paths); empty for none. */
	const FString& GetActivePath() const { return ActivePath; }

	void SetActivePath(const FString& PathName);

	/** Forget the path, so the next load starts the config actor's initial flow (the lobby). */
	void ClearActivePath();

	/** The game instance's subsystem for WorldContextObject; null outside a game instance. */
	static UGameflowPathSubsystem* Get(const UObject* WorldContextObject);

private:
	FString ActivePath;
};
