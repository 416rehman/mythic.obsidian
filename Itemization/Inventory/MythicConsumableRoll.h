#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicConsumableRoll.generated.h"

/** One value that differs between batches of the same item. */
USTRUCT()
struct MYTHIC_API FMythicConsumableRoll {
    GENERATED_BODY()

    UPROPERTY(SaveGame) FGameplayTag Tag;
    UPROPERTY(SaveGame) float Magnitude = 0.f;

    bool operator==(const FMythicConsumableRoll &Other) const {
        return Tag == Other.Tag && Magnitude == Other.Magnitude;
    }

    friend uint32 GetTypeHash(const FMythicConsumableRoll &Roll) {
        return HashCombineFast(GetTypeHash(Roll.Tag), GetTypeHash(Roll.Magnitude == 0.f ? 0.f : Roll.Magnitude));
    }
};
