
#pragma once

#include "CoreMinimal.h"
#include "MythicDeathStakeTypes.generated.h"

USTRUCT(BlueprintType)
struct FMythicDeathStakeConfig {
    GENERATED_BODY()

    /** Share of carried gold at risk before danger, from zero to one. Raising it increases loss on death.
     * Zero leaves a marker without taking gold. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0", ClampMax = "1"))
    float StakeFractionOfGold = 0;

    /** Stake multiplier in the most dangerous territory, at least one. Raising it makes travel in hostile
     * regions costlier. One makes the stake independent of territory danger. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "1"))
    float DangerScaleMax = 0;

    /** Gold at risk on any enabled stake, at least zero. Raise to increase losses on small purses.
     * The cap and gold carried still limit the loss. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0"))
    int32 MinStake = 0;

    /** Maximum gold per death, at least zero. Raise to risk more of a large purse or lower to protect it. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0"))
    int32 MaxStake = 0;

    /** World seconds of owner play before the cell holder receives the gold. Raise to give the party more time
     * or lower to shorten recovery. Zero keeps the marker until recovery. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0", Units = "s"))
    float GravestoneLifetimeSeconds = 0;

    /** Server recovery distance in centimetres. Raise to interact from farther away or lower to require
     * approaching the grave. Zero disables the distance check. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0", Units = "cm"))
    float RecoveryDistance = 0;

    /** Radius of the interaction sphere in centimetres, above zero. Raise to make the marker easier to focus
     * or lower to avoid masking nearby items. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0", Units = "cm"))
    float InteractionRadius = 0;

    /** Network culling distance in centimetres, above zero. Raise for earlier visibility at greater replication
     * cost or lower to limit traffic. Keep it greater than recovery distance. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Stake", meta = (ClampMin = "0", Units = "cm"))
    float ReplicationDistance = 0;
};

struct FMythicDeathStakeRules {
    static int32 ComputeStakeAmount(int32 CarriedGold, float RegionDanger01, const FMythicDeathStakeConfig &Config) {
        if (CarriedGold <= 0) {
            return 0;
        }
        const float Frac = FMath::Clamp(Config.StakeFractionOfGold, 0.0f, 1.0f);
        if (Frac <= 0.0f) {
            return 0;
        }
        const float Danger = FMath::Clamp(RegionDanger01, 0.0f, 1.0f);
        const float ScaleMax = FMath::Max(1.0f, Config.DangerScaleMax);
        const float DangerMult = 1.0f + Danger * (ScaleMax - 1.0f);

        const double Raw = static_cast<double>(CarriedGold) * Frac * DangerMult;
        const int32 UpperCap = FMath::Min(FMath::Max(0, Config.MaxStake), CarriedGold);
        if (Raw >= static_cast<double>(UpperCap)) {
            return UpperCap;
        }
        const int32 MinS = FMath::Clamp(Config.MinStake, 0, UpperCap);
        return FMath::Clamp(FMath::FloorToInt32(Raw), MinS, UpperCap);
    }

    static bool CanRecover(bool bIsOwner, bool bIsPartyMember, bool bRecoverInRange) {
        if (!bRecoverInRange) {
            return false;
        }
        return bIsOwner || bIsPartyMember;
    }
};
