// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicAbilityCost_ItemStack.h"

#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"

namespace {
const UMythicItemInstance *StackCostSource(const UObject *Source) {
    if (const auto *Fragment = Cast<UActionableItemFragment>(Source)) {
        const auto *Item = Fragment->GetOwningItemInstance();
        return IsValid(Item) && Item->ContainsFragment(Fragment) ? Item : nullptr;
    }
    return Cast<UMythicItemInstance>(Source);
}
}

UMythicAbilityCost_ItemTagStack::UMythicAbilityCost_ItemTagStack() {
    Quantity.SetValue(1.0f);
    FailureTag = NOTIFY_ABILITY_ACTIVATION_FAILED_COST;
}

bool UMythicAbilityCost_ItemTagStack::AddTo(FMythicAbilityPayment &Price) const {
    const auto *Item = StackCostSource(Price.Source);
    return IsValid(Item) && Price.AddItem(Item->GetItemDefinition(), Item, Quantity.GetValueAtLevel(Price.Level), FailureTag);
}
