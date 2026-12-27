
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Containers/ArrayView.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MythicBountyRules.generated.h"

USTRUCT(BlueprintType)
struct FMythicBountyConfig {
    GENERATED_BODY()

    /** Coins that a player must owe one faction for each tier of hunters, smallest first. Raise them to delay the hunt or lower them for earlier hunters. An empty list sends nobody. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "1"))
    TArray<int32> TierThresholds;

    /** Minimum seconds between pursuits of the same player, zero or more. Raise for longer breaks or lower to allow earlier pursuit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "0.0"))
    float CooldownSeconds = 0.f;

    /** Hunters allowed per pursued player, at least one. Raise to permit larger groups or lower to reduce Population demand. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "1"))
    int32 MaxSimultaneousHunters = 0;

    /** Chance that a qualifying bounty check triggers a warning, from zero to one. Raise for more hunts or lower for fewer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SpawnChancePerCheck = 0.f;

    /** Seconds of warning before dispatch, zero or more. Raise for more time to respond or lower for a faster encounter. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "0.0"))
    float TelegraphDelaySeconds = 0.f;

    /** Seconds between authority checks, at least 5. Raise to check less often or lower for faster responses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "5.0"))
    float CheckIntervalSeconds = 0.f;

    /** Hunters in the first bounty tier, at least one. Raise for larger groups or lower for smaller pursuits. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "1"))
    int32 BaseHunters = 0;

    /** Additional hunters for each higher bounty tier, zero or more. Raise to escalate faster or lower for smaller groups. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "0"))
    int32 HuntersPerTier = 0;

    /** Combat assignment to hunt a wanted player. A parent tag draws from its eligible jobs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag HunterAssignment;

    /** Inner spawn radius in cm, at least 500. Raise to keep pursuers farther away or lower for closer encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "500.0"))
    float MinSpawnDistance = 0.f;

    /** Outer spawn radius in cm, at least the inner radius. Raise to spread arrivals or lower to keep them near the target. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bounty Hunters", meta = (ClampMin = "500.0"))
    float MaxSpawnDistance = 0.f;
};


namespace MythicBounty {
inline int32 ResolveBountyTier(int32 Coins, TConstArrayView<int32> Thresholds) {
    int32 Tier = -1;
    for (int32 i = 0; i < Thresholds.Num(); ++i) {
        if (Coins >= Thresholds[i]) {
            Tier = i;
        }
    }
    return Tier;
}

inline bool ShouldDispatchHunters(int32 Tier, double TimeSinceLast, double CooldownSeconds, int32 LiveHunters,
                                  int32 MaxSimultaneous, float Roll01, float Chance) {
    if (Tier < 0) {
        return false;
    }
    if (TimeSinceLast < CooldownSeconds) {
        return false;
    }
    if (LiveHunters >= MaxSimultaneous) {
        return false;
    }
    return MythicCombat::RollSucceeds(Chance, Roll01);
}

inline int32 HunterCountForTier(int32 Tier, int32 BaseHunters, int32 HuntersPerTier, int32 MaxSimultaneous) {
    if (Tier < 0) {
        return 0;
    }
    const int32 Base = FMath::Max(1, BaseHunters);
    const int32 PerTier = FMath::Max(0, HuntersPerTier);
    const int32 Cap = FMath::Max(1, MaxSimultaneous);
    return FMath::Clamp(Base + Tier * PerTier, 1, Cap);
}
}
