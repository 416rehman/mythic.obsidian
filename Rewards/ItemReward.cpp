#include "ItemReward.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Engine/World.h"

#include "Mythic.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Player/MythicPlayerController.h"

bool UItemReward::Give(FRewardContext &Context) const {
    FItemRewardContext *ItemContext = static_cast<FItemRewardContext *>(&Context);
    ItemContext->bDropped = false;

    auto ItemDef = this->Item;
    if (!IsValid(ItemDef) || !IsValid(ItemContext->PlayerController)) return false;

    auto MythicLootManager = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(ItemContext->PlayerController->GetWorld());
    if (!MythicLootManager) return false;

    auto ItemLvl = ItemContext->ItemLevel;

    APlayerController *TargetPlayer = ItemContext->bIsPrivate ? ItemContext->PlayerController : nullptr;

    if (ItemContext->InventoryProvider) {
        const auto Delivery = MythicLootManager->CreateAndGive(ItemDef, this->Quantity, ItemContext->InventoryProvider, TargetPlayer, ItemContext->ItemLevel);
        if (Delivery == EMythicItemDelivery::Refused) return false;
        ItemContext->bDropped = Delivery == EMythicItemDelivery::Dropped;
        NotifyCelebration(*ItemContext);
        return true;
    }

    auto SpawnLoc = ItemContext->SpawnLocation;
    if (SpawnLoc.IsZero()) {
        auto Pawn = ItemContext->PlayerController->GetPawn();
        if (!IsValid(Pawn)) {
            UE_LOG(Myth, Warning,
                   TEXT("ItemReward::Give - ZeroVector spawn location and no pawn to resolve a drop spot (recipient is "
                        "pawn-less); skipping the world-drop of item %s."),
                   *GetNameSafe(ItemDef));
            return false;
        }
        SpawnLoc = Pawn->GetActorLocation();
    }

    const bool bGranted = MythicLootManager->CreateAndSpawn(ItemDef, SpawnLoc, TargetPlayer, ItemLvl, this->Quantity);
    ItemContext->bDropped = bGranted;
    if (bGranted) {
        NotifyCelebration(*ItemContext);
    }
    return bGranted;
}

void UItemReward::NotifyCelebration(const FItemRewardContext &Context) const {
    if (!bCelebrate || Context.bAnnouncedByMilestone || !Item) return;
    if (auto *Player = Cast<AMythicPlayerController>(Context.PlayerController)) {
        Player->ClientNotifyRewardCelebration(Item, Quantity, Context.bDropped);
    }
}

bool UItemReward::GiveItemReward(UItemReward *Reward, FItemRewardContext Context) {
    return Reward->Give(Context);
}

FText UItemReward::GetPreviewText() const {
    if (!Item || Quantity <= 0) return FText::GetEmpty();
    if (Quantity == 1) return Item->Name;
    return FText::Format(NSLOCTEXT("Mythic", "ItemRewardQuantity", "{0} × {1}"), FText::AsNumber(Quantity), Item->Name);
}

TSoftObjectPtr<UTexture2D> UItemReward::GetPreviewIcon() const {
    return Item ? Item->Icon2d : nullptr;
}
