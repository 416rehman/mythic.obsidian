
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicRegionalPressureRules.generated.h"

struct FMythicPressureKey {
    FMythicCellCoord Cell;
    FGameplayTag Channel;

    FMythicPressureKey() = default;
    FMythicPressureKey(const FMythicCellCoord &InCell, const FGameplayTag &InChannel) : Cell(InCell), Channel(InChannel) {}

    bool operator==(const FMythicPressureKey &Other) const { return Cell == Other.Cell && Channel == Other.Channel; }

    friend uint32 GetTypeHash(const FMythicPressureKey &Key) {
        return HashCombine(GetTypeHash(Key.Cell), GetTypeHash(Key.Channel));
    }
};

struct FMythicPressureCellState {
    float Value = 0.0f;
    double LastUpdateTime = 0.0;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicRegionalPressureConfig {
    GENERATED_BODY()

    /** Seconds between pressure checks (ONE repeating server timer, armed only while >= 1 rated source is live). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "10.0"))
    float CheckIntervalSeconds = 60.0f;

    /** Pressure shed per second per (cell, channel) accumulator — the lazy linear decay rate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float DecayPerSecond = 0.005f;

    /** Cell edge (cm) for the fallback spatial quantizer when no territory grid is available, at least 1000 cm and a whole multiple of the territory cell size. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "1000.0"))
    float FallbackCellSizeCm = 12000.0f;

    // ── Farm channel (Pressure.Farm) ──
    /** Pressure a MATURE plot emits per second (a lone plot crosses the default threshold in ~25 min of ripeness). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "0.0"))
    float FarmPressurePerMaturePlotPerSecond = 0.01f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFarmRaidConfig {
    GENERATED_BODY()

    /** Pressure needed before crops attract a raid, nonnegative. Raise for safer farms or lower for earlier raids. Zero disables raids. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "0.0"))
    float FarmRaidThreshold = 0.f;

    /** Nonnegative threshold increase per point of crop protection. Raise to make deterrence stronger or lower to weaken it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "0.0"))
    float DeterrenceThresholdFactor = 0.f;

    /** Seconds of warning before dispatch, zero or more. Raise for more time to respond or lower for a faster encounter. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "0.0"))
    float TelegraphDelaySeconds = 0.f;

    /** Distance in cm from the event centre, at least 500. Raise to include more nearby players or lower to require closer proximity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "500.0"))
    float PlayerNearRadius = 0.f;

    /** Minimum seconds between raids on a cell, zero or more. Raise to space raids out or lower for earlier attacks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "0.0"))
    float PerCellCooldownSeconds = 0.f;

    /** Combat assignment to raid a farm. A parent tag draws from its eligible jobs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag RaidAssignment;

    /** NPCs in a basic farm raid, at least one. Raise for larger groups or lower to reduce pressure on farmers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "1"))
    int32 RaidBaseCount = 0;

    /** Maximum NPCs per farm raid, at least one. Raise to permit larger raids or lower to cap Population demand. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "1"))
    int32 RaidMaxCount = 0;

    /** Inner spawn radius in cm, at least 500. Raise to keep pursuers farther away or lower for closer encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "500.0"))
    float MinSpawnDistance = 0.f;

    /** Outer spawn radius in cm, at least the inner radius. Raise to spread arrivals or lower to keep them near the target. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "500.0"))
    float MaxSpawnDistance = 0.f;

    /** Growth stages lost per raid, nonnegative. Raise to delay the next harvest or lower to protect crops without losing seeds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm", meta = (ClampMin = "1"))
    int32 StageRegressionPerRaid = 0;
};

struct FMythicRegionalPressureRules {
    static float ValueAtTime(float Value, double LastUpdateTime, double Now, float DecayPerSecond) {
        const double Gap = FMath::Max(0.0, Now - LastUpdateTime);
        return FMath::Max(0.0f, Value - FMath::Max(0.0f, DecayPerSecond) * static_cast<float>(Gap));
    }

    static float Resolve(FMythicPressureCellState &State, double Now, float DecayPerSecond) {
        State.Value = ValueAtTime(State.Value, State.LastUpdateTime, Now, DecayPerSecond);
        State.LastUpdateTime = FMath::Max(State.LastUpdateTime, Now);
        return State.Value;
    }

    static float Accumulate(FMythicPressureCellState &State, float Amount, double Now, float DecayPerSecond) {
        Resolve(State, Now, DecayPerSecond);
        State.Value += FMath::Max(0.0f, Amount);
        return State.Value;
    }

    static bool CrossesThreshold(float ValueBefore, float ValueAfter, float Threshold) {
        return Threshold > 0.0f && ValueBefore < Threshold && ValueAfter >= Threshold;
    }

    static float EffectiveRaidThreshold(float BaseThreshold, float EffectiveDeterrence, float DeterrenceThresholdFactor) {
        return FMath::Max(0.0f, BaseThreshold) *
               (1.0f + FMath::Max(0.0f, EffectiveDeterrence) * FMath::Max(0.0f, DeterrenceThresholdFactor));
    }

    static int32 RaidPackCount(float Value, float Threshold, int32 BaseCount, int32 MaxCount) {
        const int32 Base = FMath::Max(1, BaseCount);
        const int32 Max = FMath::Max(Base, MaxCount);
        if (Threshold <= 0.0f) {
            return Base;
        }
        const int32 Extra = FMath::FloorToInt(FMath::Max(0.0f, Value - Threshold) / Threshold);
        return FMath::Clamp(Base + Extra, Base, Max);
    }

    static FMythicCellCoord QuantizeToCell(const FVector &WorldLocation, float CellSizeCm) {
        const float Size = FMath::Max(1.0f, CellSizeCm);
        return FMythicCellCoord(FMath::FloorToInt(WorldLocation.X / Size), FMath::FloorToInt(WorldLocation.Y / Size));
    }
};
