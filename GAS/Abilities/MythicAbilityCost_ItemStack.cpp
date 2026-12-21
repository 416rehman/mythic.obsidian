// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicAbilityCost_ItemStack.h"

#include "MythicGameplayAbility.h"
#include "NativeGameplayTags.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"

namespace {
UMythicItemInstance* StackCostSource(const UMythicGameplayAbility* Ability) {
    if (!Ability) return nullptr;
    if (auto* Fragment=Cast<UActionableItemFragment>(Ability->GetCurrentSourceObject())) {
        auto* Item=Fragment->GetOwningItemInstance();
        return IsValid(Item) && Item->ContainsFragment(Fragment) ? Item : nullptr;
    }
    return Cast<UMythicItemInstance>(Ability->GetCurrentSourceObject());
}
}

UMythicAbilityCost_ItemTagStack::UMythicAbilityCost_ItemTagStack() {
    Quantity.SetValue(1.0f);
    FailureTag = NOTIFY_ABILITY_ACTIVATION_FAILED_COST;
}

bool UMythicAbilityCost_ItemTagStack::AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32 Level) const {
    const auto *Item = StackCostSource(Ability);
    return IsValid(Item) && Price.AddItem(Item->GetItemDefinition(), Item, Quantity.GetValueAtLevel(Level), FailureTag);
}
