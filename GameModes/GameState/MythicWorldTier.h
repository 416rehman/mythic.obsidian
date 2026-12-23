#pragma once

#include "CoreMinimal.h"
#include "Engine/CurveTable.h"
#include "MythicWorldTier.generated.h"

class FDataValidationContext;

/** What the current world tier does to enemies and rewards. */
struct FMythicWorldTierRates {
    float EnemyHealth = 1.f;
    float EnemyDamage = 1.f;
    float Experience = 1.f;
    float Gold = 1.f;
    float LegendaryDrops = 1.f;
    float MythicDrops = 1.f;
    int32 ItemLevel = 1;
};

/** One curve per rate, read at the world tier's number (1, 2, 3 and so on). An empty row changes nothing. */
USTRUCT(BlueprintType)
struct FMythicWorldTierCurves {
    GENERATED_BODY()

    /**
     * Multiplies every enemy's health. 1 is normal, 2 is twice as much. Raise it for longer fights at higher world
     * tiers. Party size, enemy rank and combat level multiply it again.
     */
    UPROPERTY(EditAnywhere, Category = "Enemies")
    FCurveTableRowHandle EnemyHealth;

    /**
     * Multiplies the damage every enemy deals. 1 is normal, 2 is twice as much. Raise it to make higher world tiers
     * deadlier. Party size, enemy rank and combat level multiply it again.
     */
    UPROPERTY(EditAnywhere, Category = "Enemies")
    FCurveTableRowHandle EnemyDamage;

    /**
     * Multiplies all proficiency XP a player earns. 1 is normal, 1.5 is half again as much. Raise it to speed up
     * leveling at higher world tiers.
     */
    UPROPERTY(EditAnywhere, Category = "Rewards")
    FCurveTableRowHandle Experience;

    /** Multiplies the gold in every loot roll. 1 is normal, 2 is twice as much. Raise it to make higher world tiers pay more. */
    UPROPERTY(EditAnywhere, Category = "Rewards")
    FCurveTableRowHandle Gold;

    /**
     * Multiplies the chance of a Legendary item in every loot roll. 1 is normal, 0 stops Legendary drops at that
     * tier. The Legendary Loot Chance curve sets the chance it multiplies.
     */
    UPROPERTY(EditAnywhere, Category = "Rewards")
    FCurveTableRowHandle LegendaryDrops;

    /**
     * Multiplies the chance of a Mythic item in every loot roll. 1 is normal, 0 stops Mythic drops at that tier.
     * The Mythic Loot Chance curve sets the chance it multiplies.
     */
    UPROPERTY(EditAnywhere, Category = "Rewards")
    FCurveTableRowHandle MythicDrops;

    /**
     * The lowest item level of anything an enemy drops, in whole levels from 1. Enemies gain combat levels with it, so
     * raising it lifts the fight and the reward together. Enemy rank adds more levels to the drop.
     */
    UPROPERTY(EditAnywhere, Category = "Rewards")
    FCurveTableRowHandle ItemLevel;

    FMythicWorldTierRates At(int32 Tier) const;

#if WITH_EDITOR
    /** Reports each row that is missing from its table or gives an unusable value at a tier the world can reach. */
    bool Validate(FDataValidationContext &Context, int32 MaxTier) const;
#endif
};
