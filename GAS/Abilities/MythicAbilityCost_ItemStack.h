// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "MythicAbilityCost.h"
#include "ScalableFloat.h"
#include "MythicAbilityCost_ItemStack.generated.h"

UCLASS(meta=(DisplayName="Item Stack"))
class UMythicAbilityCost_ItemTagStack : public UMythicAbilityCost {
    GENERATED_BODY()

public:
    UMythicAbilityCost_ItemTagStack();

    virtual bool AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32 Level) const override;

protected:
    /** Whole units spent from the granting stack at each level. Larger amounts require a fuller stack. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Costs)
    FScalableFloat Quantity;

    /** Which tag to send back as a response if this cost cannot be applied */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Costs)
    FGameplayTag FailureTag;
};
