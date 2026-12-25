#pragma once

#include "CoreMinimal.h"
#include "MythicCropLook.generated.h"

/** What viewers see grow on a farm plot. */
USTRUCT()
struct FMythicCropLook {
    GENERATED_BODY()

    /** Item definition of the seed it grew from, which names the crop. */
    UPROPERTY()
    FName Seed;

    UPROPERTY()
    uint8 Stage = 0;

    UPROPERTY()
    bool bWithered = false;

    bool operator==(const FMythicCropLook&) const = default;
};
