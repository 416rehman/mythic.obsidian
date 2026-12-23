#include "Itemization/Inventory/MythicNpcEquipment.h"

#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemRoll.h"

bool FMythicNpcEquipment::Issue(UMythicItemFactorySubsystem &Factory, const FMythicEntityId &Id,
        TArrayView<FMythicResidentPossession> Possessions, TConstArrayView<FMythicInventorySlotEntry> Slots,
        TArray<const FMythicItemRoll *> &Equipped) {
    Equipped.Init(nullptr, Slots.Num());
    const auto Occupant = [&](int32 Slot) {
        return Equipped[Slot] ? Equipped[Slot]->Definition.Get() : nullptr;
    };
    for (int32 Index = 0; Index < Possessions.Num(); ++Index) {
        auto &Entry = Possessions[Index];
        if (!Entry.Issue(Factory, Id, Index)) return false;
        auto &Item = *Entry.Issued;
        auto *Definition = Item.Roll.Definition.Get();
        FGameplayTagContainer Types;
        UMythicItemInstance::AppendTypeTags(Types, {}, Definition, Item.Roll.Tags);
        int32 Pack = INDEX_NONE;
        int32 Gear = INDEX_NONE;
        for (int32 I = 0; I < Slots.Num(); ++I) {
            const auto &Slot = Slots[I];
            if (Equipped[I] || Slot.SlottedItemInstance || !Slot.AcceptsType(Types)
                || !Slot.AllowsCopy(Slots, Definition, Occupant)) continue;
            if (Slot.IsGearSlot()) {
                Gear = I;
                break;
            }
            if (Pack == INDEX_NONE && Slot.IsEmptyPickupSlot()) Pack = I;
        }
        const int32 Destination = Gear == INDEX_NONE ? Pack : Gear;
        if (Destination == INDEX_NONE || (Item.Slot != INDEX_NONE && Item.Slot != Destination)) return false;
        Item.Slot = Destination;
        Item.bCanPlayerTake = Slots[Destination].bCanPlayerTake;
        Equipped[Destination] = &Item.Roll;
    }
    return true;
}

bool FMythicNpcEquipment::Stage(UMythicItemFactorySubsystem &Factory, UObject &ItemOuter, const FMythicEntityId &Id,
        TConstArrayView<FMythicResidentPossession> Possessions, TArrayView<FMythicInventorySlotEntry> Slots,
        TArray<FMythicInventoryRestoreSlot> &Staged) {
    for (int32 Index = 0; Index < Possessions.Num(); ++Index) {
        const auto &Entry = Possessions[Index];
        if (!Entry.Issued) return false;
        const int32 Destination = Entry.Issued->Slot;
        if (!Slots.IsValidIndex(Destination) || Slots[Destination].SlottedItemInstance) return false;
        auto *Item = Entry.Materialize(Factory, ItemOuter, Id, Index);
        if (!Item || !Slots[Destination].AcceptsType(*Item) || !Slots[Destination].AllowsCopy(Slots, *Item)) return false;
        Staged.Add({Destination, TStrongObjectPtr<UMythicItemInstance>(Item), Destination});
        Slots[Destination].SlottedItemInstance = Item;
    }
    return true;
}

bool FMythicNpcEquipment::BuildOutfit(const FMythicIdentityFragment &Identity, bool bUniformed,
        TConstArrayView<FMythicInventorySlotEntry> Slots, FMythicAppearancePublicState &State,
        TConstArrayView<const FMythicItemRoll *> Issued) {
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!Catalog) return false;
    TArray<FMythicAppearanceEquippedItem> Worn;
    for (int32 Index = 0; Index < Slots.Num(); ++Index) {
        const auto &Slot = Slots[Index];
        if (!Slot.IsGearSlot() || !Slot.SlotDefinition) continue;
        const auto *Item = Slot.SlottedItemInstance.Get();
        const auto *Roll = Issued.IsValidIndex(Index) ? Issued[Index] : nullptr;
        auto *Definition = Item ? Item->GetItemDefinition() : Roll ? Roll->Definition.Get() : nullptr;
        if (!Definition || !Catalog->FindGear(Definition)) continue;
        Worn.Add({Definition, Slot.SlotDefinition->SlotType,
            Item ? Item->GetAppearanceData() : FMythicItemAppearanceData{}, Item ? Item->GetItemInstanceGuid() : Roll->Id});
    }
    const bool bFemale = (Identity.GetDemographicFlags() & (1u << 4)) != 0;
    if (!Catalog->ResolveAmbientOutfit(Identity.GetNameSeed(), bFemale, bUniformed, State, Worn)) return false;
    State.Incarnation = FGuid::NewGuid();
    State.Revision = 1;
    State.AmbientAnimationPhase = static_cast<uint8>(Identity.GetNameSeed() ^ (Identity.GetNameSeed() >> 16));
    return true;
}
