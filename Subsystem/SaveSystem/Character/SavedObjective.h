#pragma once

#include "CoreMinimal.h"
#include "SavedObjective.generated.h"

USTRUCT(BlueprintType)
struct FSerializedObjectiveData {
    GENERATED_BODY()

    // Reference to the UObjectiveDefinition data asset.
    UPROPERTY(BlueprintReadWrite)
    FSoftObjectPath ObjectiveAsset;

    // Stable ID of an imported task, whose runtime object path is generated each session.
    UPROPERTY(BlueprintReadWrite)
    FString NarrativeTaskId;

    // Occurrences accumulated so far (clamped to the definition's RequiredCount on completion).
    UPROPERTY(BlueprintReadWrite)
    int32 CurrentCount = 0;

    // Whether the objective was already completed (rewards granted) — restored complete so it neither re-advances
    // nor re-grants.
    UPROPERTY(BlueprintReadWrite)
    bool bCompleted = false;
};
