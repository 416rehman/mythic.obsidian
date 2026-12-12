
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicDanger.generated.h"

struct FMythicTerritoryCell;


UENUM(BlueprintType)
enum class EMythicDangerTier : uint8 {
    Safe = 0 UMETA(DisplayName = "Safe"),
    Low UMETA(DisplayName = "Low"),
    Moderate UMETA(DisplayName = "Moderate"),
    High UMETA(DisplayName = "High"),
    Extreme UMETA(DisplayName = "Extreme"),
    COUNT UMETA(Hidden)
};


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicDangerTierParams {
    GENERATED_BODY()

    /**
     * How far from the nearest capital's centre, in cm (above 0, below Moderate), a cell stops being Safe and becomes Low
     * danger. Raising it widens the safe ring around every capital; lowering it brings threats closer to town. Read by encounters, NPC strength and affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Danger", meta = (ClampMin = "0.0", Units = "cm"))
    float LowTierDistance = 15000.0f;

    /**
     * How far from the nearest capital's centre, in cm (above Low, below High), a cell becomes Moderate danger. Raising
     * it stretches the gentle Low band; lowering it makes the world turn dangerous sooner. Read by encounters, NPC strength and affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Danger", meta = (ClampMin = "0.0", Units = "cm"))
    float ModerateTierDistance = 40000.0f;

    /**
     * How far from the nearest capital's centre, in cm (above Moderate, below Extreme), a cell becomes High danger.
     * Raising it gives mid-level players more Moderate ground; lowering it pushes High danger toward the capitals. Read by encounters, NPC strength and affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Danger", meta = (ClampMin = "0.0", Units = "cm"))
    float HighTierDistance = 75000.0f;

    /**
     * How far from the nearest capital's centre, in cm (above High), a cell becomes Extreme danger. Raising it keeps
     * the deadliest ground to the far frontier; lowering it brings endgame danger within reach of new players. Read by encounters, NPC strength and affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Danger", meta = (ClampMin = "0.0", Units = "cm"))
    float ExtremeTierDistance = 125000.0f;

    /**
     * Danger tiers a cell gains under a full-strength hostile hold (influence 1.0), scaled by the hold's strength and
     * rounded; 0 to about 4. 0 makes danger depend on distance alone; raising it makes enemy territory much deadlier
     * than its distance suggests, so conquest visibly reshapes danger. Read by encounters, NPC strength and affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Danger", meta = (ClampMin = "0.0"))
    float StrengthTierBoost = 2.0f;

    bool AreBandsAscending() const;
};


struct MYTHIC_API FMythicDanger {
    /** Influence of the strongest neighbouring hold hostile to the cell's holder, unset when none. Set marks a contested border. */
    static TOptional<float> StrongestHostileNeighbour(const FMythicTerritoryCell& Cell,
                                                      TConstArrayView<FMythicTerritoryCell> Neighbours,
                                                      TFunctionRef<bool(FMythicFactionId, FMythicFactionId)> AreHostile);

    /**
     * Strength [0,1] of the hostile hold a cell's holder faces: the cell's own influence when its holder is hostile
     * to the nearest capital's faction, or the strongest neighbouring hold hostile to the holder. Unheld cells face none.
     */
    static float HostileHoldStrength(const FMythicTerritoryCell& Cell, TConstArrayView<FMythicTerritoryCell> Neighbours,
                                     FMythicFactionId CapitalFaction,
                                     TFunctionRef<bool(FMythicFactionId, FMythicFactionId)> AreHostile);

    /** Distance is world distance to the nearest capital. A safe zone (capital or player-owned) is always Safe. */
    static EMythicDangerTier ComputeDangerTier(float Distance, float HostileStrength, bool bSafeZone,
                                               const FMythicDangerTierParams& Params);
};
