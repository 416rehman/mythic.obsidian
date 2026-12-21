// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayAbilitySpec.h"
#include "Abilities/GameplayAbility.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "MassAbilityAction.h"
#include "MythicAbilityCost.generated.h"

class UMythicGameplayAbility;

/** One quote for all prices on a cast. A preview and a commitment read the same character values. */
struct FMythicAbilityPayment {
    FMassAbilityPrice Stamina;
    FMassAbilityPrice HealthFraction;
    FGameplayTag StaminaFailure;
    TArray<FMythicItemCharge, TInlineAllocator<1>> Items;

    bool Collect(const UMythicGameplayAbility &Ability, FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo &Info,
                 bool bIncludeHitCosts, FGameplayTagContainer *Failure = nullptr);
    bool AddItem(const UItemDefinition *Definition, const UMythicItemInstance *Source, float Quantity, FGameplayTag Failure);
    bool CanPay(const FGameplayAbilityActorInfo &Info, FGameplayTagContainer *Failure = nullptr) const;
    bool Pay(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability, float &StaminaPaid) const;
    double SecondsUntilChange(const FGameplayAbilityActorInfo &Info) const;

private:
    bool PrepareHealth(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability, FGameplayEffectSpecHandle *Spec) const;
    double SecondsUntilHealthChanges(const FGameplayAbilityActorInfo &Info) const;
    bool Resolve(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability, float *Receipt, FGameplayTagContainer *Failure) const;
};

UCLASS(MinimalAPI, DefaultToInstanced, EditInlineNew, Abstract)
class UMythicAbilityCost : public UObject {
    GENERATED_BODY()

public:
    virtual bool AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32 Level) const
        PURE_VIRTUAL(UMythicAbilityCost::AddTo, return false;);

    bool ShouldOnlyApplyCostOnHit() const { return bOnlyApplyCostOnHit; }

protected:
    /** If true, this cost should only be applied if this ability hits successfully */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Costs)
    bool bOnlyApplyCostOnHit = false;
};
