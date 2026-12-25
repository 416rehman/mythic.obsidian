#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "SavedWorldFlags.generated.h"

USTRUCT()
struct FSerializedPOIUnlock {
    GENERATED_BODY()

    /** The place of this row in the list of discoveries. The map and fast travel use it. */
    UPROPERTY()
    int32 POIId = INDEX_NONE;

    /** The copy of the landmark in the level. */
    UPROPERTY()
    FGuid Landmark;

    UPROPERTY()
    FVector Anchor = FVector::ZeroVector;

    UPROPERTY()
    FGameplayTag POITag;

    UPROPERTY()
    FText DisplayName;

    UPROPERTY()
    float Radius = 0.0f;
};
