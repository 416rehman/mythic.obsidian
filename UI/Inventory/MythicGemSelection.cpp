// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicGemSelection.h"

#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "Player/MythicPlayerController.h"

FGameplayTag FMythicGemSelection::GetGemType(const UMythicItemInstance *Item, const UMythicItemInstance *Host) {
    const auto *Gem = IsValid(Item) ? Item->GetFragment<UMythicGemFragment>() : nullptr;
    const FMythicGemUse *Use = nullptr;
    if (!Gem || !Gem->IsGem() || (Host && (Item == Host || !Gem->FindUse(*Host, Use)))) return {};
    return Gem->GetGemType();
}

void FMythicGemSelection::CollectGems(const APlayerController *PC, TArray<UMythicItemInstance *> &OutGems,
                                      FGameplayTag Restriction, const UMythicItemInstance *Host) {
    OutGems.Reset();
    const auto *Player = Cast<AMythicPlayerController>(PC);
    if (!Player) return;
    for (const auto *Inventory : Player->GetInventoryView()) {
        if (!Inventory) continue;
        for (const auto &Slot : Inventory->GetAllSlots()) {
            if (!Slot.bCanPlayerTake || Slot.IsGearSlot()) continue;
            auto *Item = Slot.SlottedItemInstance.Get();
            const auto Type = GetGemType(Item, Host);
            if (Type.IsValid() && FMythicSocketMath::IsGemCompatible(Type, Restriction)) OutGems.Add(Item);
        }
    }
}

bool FMythicGemSelection::CanSet(const UMythicItemInstance *Item, int32 Index, FGameplayTag Gem) {
    const auto *Settings = IsValid(Item) ? Item->GetFragment<USocketsFragment>() : nullptr;
    return Settings && Gem.IsValid() && Index >= 0 && Index < Settings->GetSocketCount() && !Settings->IsSocketFilled(Index)
        && FMythicSocketMath::IsGemCompatible(Gem, Settings->GetSocketColor(Index));
}

TArray<int32> FMythicGemSelection::Destinations(const UMythicItemInstance *Item, FGameplayTag Gem) {
    TArray<int32> Free;
    const auto *Settings = IsValid(Item) ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (Settings && Gem.IsValid()) {
        for (int32 Index = 0; Index < Settings->GetSocketCount(); ++Index) {
            if (CanSet(Item, Index, Gem)) Free.Add(Index);
        }
    }
    return Free;
}
