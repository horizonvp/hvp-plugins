#pragma once

#include "CoreMinimal.h"
#include "GameflowPath.generated.h"

/**
 * One flow: the states it walks, in order, as a transition queue (blocks allowed). Lives inline in
 * a config actor's Paths, or as a value built in Blueprint (Make Gameflow Path) and started with the
 * gameflow controller's Start Path Data.
 */
USTRUCT(BlueprintType)
struct HVPGAMEFLOW_API FGameflowPath
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow")
	TArray<FString> States;

	/**
	 * Where a reload lands while this path is active (with bResumeActivePath): the start of this other
	 * path (a key of the config actor's Paths), such as a hub menu. Empty: the start of
	 * this path again.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameflow")
	FString ResetToPath;
};
