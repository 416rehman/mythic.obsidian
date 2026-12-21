#pragma once
#include "CoreMinimal.h"
#include "MythicAbilityCost.h"
#include "MythicAbilityCost_Health.generated.h"

UCLASS(EditInlineNew)
class MYTHIC_API UMythicAbilityCost_Health : public UMythicAbilityCost {
    GENERATED_BODY()
public:
    UMythicAbilityCost_Health();

    /** Fraction of maximum health spent, from zero to one. Higher values leave less health. The total must leave the caster alive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cost", meta = (ClampMin = "0", ClampMax = "1"))
    float MaxHealthFraction;

    /** Optional ability parameter that replaces the fraction. A larger fraction makes the ability more expensive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cost")
    FGameplayTag FractionParameter;

    static bool CanSpend(float Health, float Cost);
    virtual bool AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32 Level) const override;
};
