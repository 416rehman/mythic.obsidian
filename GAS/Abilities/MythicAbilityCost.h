// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "MassAbilityAction.h"
#include "MythicAbilityCost.generated.h"

class UMythicAbilityCost;
class UMythicLifeComponent;

/** A quote borrows its inputs for one check or payment. Never keep it across a windup. */
struct FMythicAbilityPayment {
    UMythicLifeComponent *Life = nullptr;
    AActor *Owner = nullptr;
    const UObject *Ability = nullptr;
    const UObject *Source = nullptr;
    int32 Level = 1;

    FMassAbilityPrice Stamina;
    FMassAbilityPrice HealthFraction;
    FGameplayTag StaminaFailure;
    TArray<FMythicItemCharge, TInlineAllocator<1>> Items;

    bool Collect(TConstArrayView<TObjectPtr<UMythicAbilityCost>> Costs, bool bIncludeHitCosts, FGameplayTagContainer *Failure = nullptr);
    bool AddItem(const UItemDefinition *Definition, const UMythicItemInstance *Stack, float Quantity, FGameplayTag Failure);
    bool CanPay(FGameplayTagContainer *Failure = nullptr) const;
    bool Pay(float &StaminaPaid) const;
    double SecondsUntilChange() const;

private:
    double SecondsUntilHealthChanges() const;
    bool Resolve(float *Receipt, FGameplayTagContainer *Failure) const;
};

UCLASS(MinimalAPI, DefaultToInstanced, EditInlineNew, Abstract)
class UMythicAbilityCost : public UObject {
    GENERATED_BODY()

public:
    virtual bool AddTo(FMythicAbilityPayment &Price) const
        PURE_VIRTUAL(UMythicAbilityCost::AddTo, return false;);

    bool ShouldOnlyApplyCostOnHit() const { return bOnlyApplyCostOnHit; }

protected:
    /** If true, this cost should only be applied if this ability hits successfully */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Costs)
    bool bOnlyApplyCostOnHit = false;
};
