// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicAbilityCost_InventoryItem.h"
#include "GAS/MythicTags_GAS.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAbilityCost_InventoryItem)

UMythicAbilityCost_InventoryItem::UMythicAbilityCost_InventoryItem() {
    Quantity.SetValue(1.0f);
    FailureTag = NOTIFY_ABILITY_ACTIVATION_FAILED_COST;
}

bool UMythicAbilityCost_InventoryItem::AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *, int32 Level) const {
    return Price.AddItem(ItemDefinition, nullptr, Quantity.GetValueAtLevel(Level), FailureTag);
}
