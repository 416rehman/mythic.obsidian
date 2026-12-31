
#pragma once

#include "RewardBase.h"
#include "ItemReward.h"
#include "LootReward.h"
#include "XPReward.h"
#include "AbilityReward.h"
#include "AttributeReward.h"
#include "Mythic.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"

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

FMythicRewardReceipt FRewardsToGive::GiveToPack(AMythicPlayerController &Player, bool bAnnouncedByMilestone) const {
    FItemRewardContext Items(&Player);
    Items.InventoryProvider = &Player;
    Items.bAnnouncedByMilestone = bAnnouncedByMilestone;
    FLootRewardContext Loot(&Player);
    Loot.PutInInventory = Player.GetInventoryComponent();
    if ((ItemReward || LootReward) && !IsValid(Loot.PutInInventory)) return {};
    const bool bSucceeded = GiveAll(Items, Loot);
    return {bSucceeded, Items.bDropped || Loot.bDropped};
}

FMythicRewardReceipt FRewardsToGive::GiveMilestoneGrant(URewardBase &Reward, AMythicPlayerController &Player) {
    if (!Player.HasAuthority()) return {};
    // Item, loot and XP rewards each read fields beyond the base context.
    FRewardsToGive Grant;
    if (auto *Item = Cast<UItemReward>(&Reward)) Grant.ItemReward = Item;
    else if (auto *Loot = Cast<ULootReward>(&Reward)) Grant.LootReward = Loot;
    else if (auto *XP = Cast<UXPReward>(&Reward)) Grant.XPReward = XP;
    else {
        FRewardContext Context(&Player);
        return {Reward.Give(Context), Context.bDropped};
    }
    return Grant.GiveToPack(Player, true);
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
    }

    if (this->ItemReward) {
        retval = this->ItemReward->Give(Items) && retval;
    }

    if (this->LootReward) {
        retval = this->LootReward->Give(Loot) && retval;
    }

    if (this->AbilityReward) {
        auto Context = FRewardContext(PlayerController);
        retval = this->AbilityReward->Give(Context) && retval;
    }

    if (this->AttributeReward) {
        auto Context = FRewardContext(PlayerController);
        retval = this->AttributeReward->Give(Context) && retval;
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

    if (Lines.Num() == 0) {
        return FText::GetEmpty();
    }

    return FText::FromString(FString::Join(Lines, TEXT("\n")));
}
