
#pragma once

#include "CoreMinimal.h"
#include "MythicDeathStakeTypes.generated.h"

class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;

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

    /** The name of a player's gravestone and, as its Stationary Mesh, the stone itself. A death takes no gold while
     * this is empty. The base material needs Used with Instanced Static Meshes. */
    UPROPERTY(EditAnywhere, Category = "Death Stake")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> Stone;

    /** The action that returns the gold to its owner. The owner and their party get it. It sets the key, the hold time,
     * the range in centimeters and the line of sight. */
    UPROPERTY(EditAnywhere, Category = "Death Stake")
    TSoftObjectPtr<UMythicContextActionDefinition> RecoverAction;

    /** The action that shows everyone else the epitaph below. It sets the key, the range in centimeters and the line of sight. */
    UPROPERTY(EditAnywhere, Category = "Death Stake")
    TSoftObjectPtr<UMythicContextActionDefinition> ReadAction;

    /** What the stone says to everyone else. {name} stands for the name of the player who died. */
    UPROPERTY(EditAnywhere, Category = "Death Stake")
    FText Epitaph;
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
};
