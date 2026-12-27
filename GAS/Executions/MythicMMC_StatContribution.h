#pragma once

#include "GAS/Effects/MythicEffect.h"
#include "MythicMMC_StatContribution.generated.h"

/**
 * One derived stat, worked out from the primary stats the Combat Settings rows name for it.
 *
 * Attach it to a Multiply Additive modifier. It returns the whole factor (1 + contribution), so 1 changes nothing.
 * Two stats that feed the same target add up inside one factor. Multiplying them would grow quadratically.
 *
 * A designer covers a new derived stat with a Blueprint child of this that names another target.
 */
UCLASS(Blueprintable)
class MYTHIC_API UMythicMMC_StatContribution : public UMythicStatCalculation {
    GENERATED_BODY()

public:
    /** Turns a bonus fraction into a factor. An invalid bonus changes nothing. */
    static float MakeMultiplicativeFactor(float Contribution);
    virtual bool Bind(const FMythicEffectModifier &Mod, TArray<FMythicStat> &Keys, UE::MassAbilities::FModifierCalculation &Out) const override;

protected:
    /** The derived stat this feeds. Only Combat Settings rows with the same target count, and the modifier must change this stat. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStat TargetAttribute;
};
