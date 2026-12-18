#pragma once
#include "CoreMinimal.h"
#include "MythicAbilityCost.h"
#include "MythicAbilityCost_Health.generated.h"

UCLASS(EditInlineNew)
class MYTHIC_API UMythicAbilityCost_Health : public UMythicAbilityCost {
    GENERATED_BODY()
public:
    UMythicAbilityCost_Health();

    /** Fraction of maximum health spent, from zero to one. Higher values leave less health. Mythic Combat caps every cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cost", meta = (ClampMin = "0", ClampMax = "1"))
    float MaxHealthFraction;

    /** Optional ability parameter that replaces the fraction. A larger fraction makes the ability more expensive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cost")
    FGameplayTag FractionParameter;

    static bool CanSpend(float Health, float Cost);
    virtual bool CheckCost(const UMythicGameplayAbility* Ability,FGameplayAbilitySpecHandle Handle,const FGameplayAbilityActorInfo* ActorInfo,FGameplayTagContainer* OptionalRelevantTags) const override;
    virtual double SecondsUntilCostChanges(const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle Handle,
                                           const FGameplayAbilityActorInfo *ActorInfo) const override;
    virtual void ApplyCost(const UMythicGameplayAbility* Ability,FGameplayAbilitySpecHandle Handle,const FGameplayAbilityActorInfo* ActorInfo,FGameplayAbilityActivationInfo ActivationInfo) override;
private:
    float ResolveFraction(const UMythicGameplayAbility* Ability) const;
};
