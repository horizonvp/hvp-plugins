#include "GameflowPathSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameflowControllerComponent.h"

void UGameflowPathSubsystem::SetActivePath(const FString& PathName)
{
	if (!ActivePath.Equals(PathName, ESearchCase::IgnoreCase) || bHasActivePathData)
	{
		UE_LOG(LogHVPGameflow, Log, TEXT("Gameflow path: '%s' -> '%s'"), *ActivePath, *PathName);
	}
	ActivePath = PathName;
	ActivePathData = FGameflowPath();
	bHasActivePathData = false;
}

void UGameflowPathSubsystem::SetActivePathData(const FString& PathName, const FGameflowPath& Path)
{
	UE_LOG(LogHVPGameflow, Log, TEXT("Gameflow path: '%s' -> '%s' (data, %d state(s))"), *ActivePath, *PathName, Path.States.Num());
	ActivePath = PathName;
	ActivePathData = Path;
	bHasActivePathData = true;
}

void UGameflowPathSubsystem::ClearActivePath()
{
	if (!ActivePath.IsEmpty())
	{
		UE_LOG(LogHVPGameflow, Log, TEXT("Gameflow path: '%s' cleared"), *ActivePath);
	}
	ActivePath.Reset();
	ActivePathData = FGameflowPath();
	bHasActivePathData = false;
}

UGameflowPathSubsystem* UGameflowPathSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UGameflowPathSubsystem>() : nullptr;
}
