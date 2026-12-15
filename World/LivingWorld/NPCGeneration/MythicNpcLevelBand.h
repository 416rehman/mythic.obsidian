#pragma once

#include "CoreMinimal.h"
#include "MythicNpcLevelBand.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcLevelBand {
    GENERATED_BODY()

    /** Lowest combat level at creation, at least one. Raising it keeps this kind or role dangerous in safer regions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat", meta = (ClampMin = "1"))
    int32 Minimum = 0;

    /** Highest combat level at creation, at least Minimum. Lower it to limit how far danger and world tier scale this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat", meta = (ClampMin = "1"))
    int32 Maximum = 0;

    bool IsValid() const { return Minimum > 0 && Maximum >= Minimum; }
    int32 Resolve(int32 RegionalLevel) const { return FMath::Clamp(RegionalLevel, Minimum, Maximum); }
};
