
#pragma once

#include "RewardBase.h"
#include "ItemReward.h"
#include "LootReward.h"
#include "XPReward.h"
#include "AbilityReward.h"
#include "AttributeReward.h"
#include "GAS/Progression/MythicRenownReward.h"
#include "Mythic.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerController.h"

bool FRewardsToGive::HasAny() const {
    for (TFieldIterator<FObjectProperty> It(StaticStruct()); It; ++It) {
        if (It->GetObjectPropertyValue_InContainer(this)) return true;
    }
    return false;
}

bool FRewardsToGive::Give(APlayerController *PlayerController, bool IsPrivateItem, int32 ItemLevel, FVector SpawnLocation) const {
    FItemRewardContext Items(PlayerController);
    Items.bIsPrivate = IsPrivateItem;
    Items.ItemLevel = ItemLevel;
    Items.SpawnLocation = SpawnLocation;
    FLootRewardContext Loot(PlayerController);
    Loot.ItemLevel = ItemLevel;
    Loot.SpawnLocation = SpawnLocation;
    return GiveAll(Items, Loot);
}

bool FRewardsToGive::GiveToPack(AMythicPlayerController& Player) const {
    FItemRewardContext Items(&Player);
    Items.InventoryProvider = &Player;
    FLootRewardContext Loot(&Player);
    Loot.PutInInventory = Player.GetInventoryView()[0];
    return GiveAll(Items, Loot);
}

bool FRewardsToGive::GiveAll(FItemRewardContext& Items, FLootRewardContext& Loot) const {
    auto* PlayerController = Items.PlayerController;
    if (!IsValid(PlayerController) || !PlayerController->HasAuthority()) {
        UE_LOG(Myth, Error, TEXT("FRewardsToGive::Give PlayerController is null"));
        return false;
    }

    auto retval = true;

    if (this->XPReward) {
        auto Context = FXPRewardContext(PlayerController);
        Context.Level = Items.ItemLevel;
        retval = this->XPReward->Give(Context) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave XP Reward"))
    }

    if (this->ItemReward) {
        retval = this->ItemReward->Give(Items) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave Item Reward"))
    }

    if (this->LootReward) {
        retval = this->LootReward->Give(Loot) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave Loot Reward"))
    }

    if (this->AbilityReward) {
        auto Context = FRewardContext(PlayerController);
        retval = this->AbilityReward->Give(Context) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave Ability Reward"))
    }

    if (this->AttributeReward) {
        auto Context = FRewardContext(PlayerController);
        retval = this->AttributeReward->Give(Context) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave Attribute Reward"));
    }

    if (this->RenownReward) {
        auto Context = FRewardContext(PlayerController);
        retval = this->RenownReward->Give(Context) && retval;
        UE_LOG(Myth, Log, TEXT("FRewardsToGive::Give Gave Renown Reward"));
    }

    return retval;
}

FText FRewardsToGive::GetPreviewText() const {
    TArray<FString> Lines;

    if (XPReward) {
        FText Preview = XPReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (ItemReward) {
        FText Preview = ItemReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (LootReward) {
        FText Preview = LootReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (AbilityReward) {
        FText Preview = AbilityReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (AttributeReward) {
        FText Preview = AttributeReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (RenownReward) {
        FText Preview = RenownReward->GetPreviewText();
        if (!Preview.IsEmpty()) {
            Lines.Add(Preview.ToString());
        }
    }

    if (Lines.Num() == 0) {
        return FText::GetEmpty();
    }

    return FText::FromString(FString::Join(Lines, TEXT("\n")));
}
