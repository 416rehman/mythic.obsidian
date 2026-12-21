// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MythicAbilityCost.h"
#include "ScalableFloat.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/ItemDefinition.h"

#include "MythicAbilityCost_InventoryItem.generated.h"

UCLASS(meta=(DisplayName="Inventory Item"))
class UMythicAbilityCost_InventoryItem : public UMythicAbilityCost {
    GENERATED_BODY()

public:
    UMythicAbilityCost_InventoryItem();

    virtual bool AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32 Level) const override;

protected:
    /** Whole carried items spent per activation at each level. A higher count requires more items of this type. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AbilityCost)
    FScalableFloat Quantity;

    /** Which item to consume */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AbilityCost)
    UItemDefinition *ItemDefinition;

    /** Message the HUD shows when the character lacks these items. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AbilityCost)
    FGameplayTag FailureTag;
};
