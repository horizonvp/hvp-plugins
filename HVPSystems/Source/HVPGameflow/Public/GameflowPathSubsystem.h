#pragma once

#include "CoreMinimal.h"
#include "GameflowPath.h"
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
 * A path a config actor knows is remembered by name. A path started as data (built in Blueprint,
 * or a path asset no config actor lists) is remembered with a copy of itself, since the next
 * map's config actor has no other way to find its states.
 *
 * Nothing here drives the flow. See AGameflowConfigActor::Paths.
 */
UCLASS()
class HVPGAMEFLOW_API UGameflowPathSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** The path last started (by name, as keyed in a config actor's Paths); empty for none. */
	const FString& GetActivePath() const { return ActivePath; }

	/** The stored copy of the active path when it was started as data; null for a named path or none. */
	const FGameflowPath* GetActivePathData() const { return bHasActivePathData ? &ActivePathData : nullptr; }

	/** Remember a path by name, for a config actor to look up. Drops any stored copy. */
	void SetActivePath(const FString& PathName);

	/** Remember a path with a copy of its data, so a reload can resume it without any config actor knowing it. */
	void SetActivePathData(const FString& PathName, const FGameflowPath& Path);

	/** Forget the path, so the next load starts the config actor's initial flow (the lobby). */
	void ClearActivePath();

	/** The game instance's subsystem for WorldContextObject; null outside a game instance. */
	static UGameflowPathSubsystem* Get(const UObject* WorldContextObject);

private:
	FString ActivePath;

	FGameflowPath ActivePathData;
	bool bHasActivePathData = false;
};
