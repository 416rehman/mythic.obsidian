
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MythicMourningRules.generated.h"

USTRUCT(BlueprintType)
struct FMythicAvengerConfig {
    GENERATED_BODY()

    /** Chance of vengeance after a qualifying death from zero to one. Raise for more pursuits or lower for fewer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseChance = 0.f;

    /** Extra pursuit chance per point of standing below neutral with the victim’s faction, zero or more. Raise for stronger reprisals or lower for fewer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0.0"))
    float ChancePerStandingPoint = 0.f;

    /** Maximum vengeance probability from zero to one. Raise to make low standing riskier or lower to limit retaliation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxChance = 0.f;

    /** Minimum seconds between pursuits of the same player, zero or more. Raise for longer breaks or lower to allow earlier pursuit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0.0"))
    float CooldownSeconds = 0.f;

    /** Seconds of warning before dispatch, zero or more. Raise for more time to respond or lower for a faster encounter. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0.0"))
    float TelegraphDelaySeconds = 0.f;

    /** Seconds between authority checks, at least 5. Raise to check less often or lower for faster responses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "5.0"))
    float CheckIntervalSeconds = 0.f;

    /** Avengers allowed per killer, at least one. Raise for more simultaneous pursuers or lower to ease pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "1"))
    int32 MaxSimultaneousAvengers = 0;

    /** Combat assignment to avenge a death. A parent tag draws from its eligible jobs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag AvengerAssignment;

    /** Inner spawn radius in cm, at least 500. Raise to keep pursuers farther away or lower for closer encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "500.0"))
    float MinSpawnDistance = 0.f;

    /** Outer spawn radius in cm, at least the inner radius. Raise to spread arrivals or lower to keep them near the target. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "500.0"))
    float MaxSpawnDistance = 0.f;

    /** Search radius in cm around the selected pursuit point, zero or more. Raise to let Identity try more distant ground or lower for tighter arrivals. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Avengers", meta = (ClampMin = "0"))
    float ScatterRadius = 0.f;
};


namespace MythicMourning {
inline float AvengerChance(float Standing, const FMythicAvengerConfig &Config) {
    const float Chance = Config.BaseChance + Config.ChancePerStandingPoint * FMath::Max(0.f, -Standing);
    return FMath::Clamp(Chance, 0.0f, FMath::Clamp(Config.MaxChance, 0.0f, 1.0f));
}

inline bool ShouldSpawnAvenger(bool bNotableDeath, float Standing, double TimeSinceLast, int32 LiveAvengers,
                               float Roll01, const FMythicAvengerConfig &Config) {
    if (!bNotableDeath) {
        return false;
    }
    if (TimeSinceLast < Config.CooldownSeconds) {
        return false;
    }
    if (LiveAvengers >= FMath::Max(1, Config.MaxSimultaneousAvengers)) {
        return false;
    }
    return MythicCombat::RollSucceeds(AvengerChance(Standing, Config), Roll01);
}
}
