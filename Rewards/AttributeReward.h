
#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicEffectContext.h"
#include "MassAbilityProfile.h"
#include "RewardBase.h"
#include "Stats/MythicStatTypes.h"
#include "AttributeReward.generated.h"

/** Reusable permanent-stat reward template applied through the authoritative source-addressed stat ledger. */
UCLASS(BlueprintType, Blueprintable)
class MYTHIC_API UAttributeReward : public URewardBase {
    GENERATED_BODY()

public:
    UAttributeReward() {}

    /**
     * Stable operational identity for direct grants. Contextual compilers such as proficiency tracks replace this on
     * a transient clone with an identity derived from the typed owning definition and reward placement.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Reward")
    FGuid PermanentSourceGuid;

    /** Stat that receives this permanent reward. It keeps the bonus through death and saves, and gear multiplies it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Reward")
    FMythicStatDefinitionHandle TargetStat;

    /** Arithmetic operation applied to the unmodified permanent base. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Reward")
    EMassAbilityOperation Modifier = EMassAbilityOperation::AddBase;

    /** Amount this reward adds, in the stat's own unit: points for Armor or Max Health, a fraction for a chance or percentage. 0.03 on Critical Hit Chance adds 3%. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Reward")
    float Magnitude = 1.0f;

    virtual bool Give(FRewardContext &Context) const override;

    virtual FText GetPreviewText() const override;

    /** A track can preview its next gain before the server creates the reward. */
    static FText DescribeChange(const FMythicStatDefinitionHandle &Stat, EMassAbilityOperation Operation, float Amount);

    virtual bool CanReapplyOnLoad() const override { return true; }

#if WITH_EDITOR
    /** Validates the typed stat target and permanent-ledger operation before the reward can ship. */
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif

    /** Gives this reward through the supplied player's authoritative permanent-stat ledger. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Attribute Reward")
    static bool GiveAttributeReward(UAttributeReward *Reward, APlayerController *PlayerController) {
        if (!Reward || !PlayerController) {
            return false;
        }
        auto Context = FRewardContext(PlayerController);
        return Reward->Give(Context);
    }
};
