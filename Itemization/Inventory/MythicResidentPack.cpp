#include "Itemization/Inventory/MythicResidentPack.h"

#include "Engine/World.h"
#include "Algo/AnyOf.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GameFramework/GameStateBase.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicItemRoll.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/Inventory/MythicResidentGear.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityView.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicPersistenceSettings.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace {
using FSlots = TArray<FMythicInventorySlotEntry>;
using FOccupant = TFunctionRef<const UItemDefinition *(int32)>;

FSlots MakeSlots() {
    FSlots Slots;
    if (const auto *Profile = UMythicLootSettings::Get().NpcInventory.Get()) {
        FMythicInventorySlotEntry::VisitProfile(*Profile, [&Slots](const auto &Slot) { Slots.Add(Slot); });
    }
    return Slots;
}

/** Items under Outer. Keep Staged for as long as the slots are read. */
bool Unpack(const TArray<uint8> &Snapshot, const FMythicEntityId &Id, UObject &Outer, FSlots &Slots,
        TArray<FMythicInventoryRestoreSlot> &Staged) {
    if (Snapshot.IsEmpty()) return true;
    FSerializedInventoryData Data;
    if (!Data.ReadResident(Snapshot, Id) || !Data.StageItems(Slots, Outer, Staged)) return false;
    for (const auto &Row : Staged) Slots[Row.TargetIndex].SlottedItemInstance = Row.Item.Get();
    return true;
}

TArray<FMythicCarriedStack> ListSlots(TConstArrayView<FMythicInventorySlotEntry> Slots) {
    TArray<FMythicCarriedStack> Stacks;
    for (int32 I = 0; I < Slots.Num(); ++I) {
        auto *Item = Slots[I].SlottedItemInstance.Get();
        if (!Item) continue;
        auto &Stack = Stacks.Add_GetRef(FMythicCarriedStack::Of(*Item));
        Stack.Index = I;
        Stack.bWorn = Slots[I].AppliesEquipmentEffects();
    }
    return Stacks;
}

struct FWornChoice {
    int32 Slot = INDEX_NONE;
    int32 Gain = 0;
};

/** The worn slot where this item is the greatest improvement, going by what each item sells for. */
FWornChoice FindWornSlot(TConstArrayView<FMythicInventorySlotEntry> Slots, const UItemDefinition &Definition,
        const FGameplayTagContainer &Types, FOccupant Occupant) {
    FWornChoice Best;
    for (int32 I = 0; I < Slots.Num(); ++I) {
        const auto &Slot = Slots[I];
        if (!Slot.AppliesEquipmentEffects() || !Slot.AcceptsType(Types)) continue;
        const auto *Worn = Occupant(I);
        const auto Others = [&](int32 Other) { return Other == I ? nullptr : Occupant(Other); };
        const int32 Gain = Definition.Value - (Worn ? Worn->Value : 0);
        if (Gain > Best.Gain && Slot.AllowsCopy(Slots, &Definition, Others)) Best = {I, Gain};
    }
    return Best;
}

int32 FindPackSlot(TConstArrayView<FMythicInventorySlotEntry> Slots, const UMythicItemInstance &Item) {
    return Slots.IndexOfByPredicate([&](const auto &Slot) {
        return Slot.IsEmptyPickupSlot() && Slot.AcceptsType(Item) && Slot.AllowsCopy(Slots, Item);
    });
}

/** Only people have a role, and everybody with hands can put on what they carry. */
bool WearsGear(const UMythicLivingWorldSubsystem &Living, const FMythicResidentRecord &Record) {
    return Living.GetRoleCatalog().Find(Record.RoleTag) != nullptr;
}

/** The slot this item goes into, after what it replaces has moved into the pack. */
int32 MakeRoom(TArrayView<FMythicInventorySlotEntry> Slots, const UMythicItemInstance &Item, bool bWears) {
    const int32 Pack = FindPackSlot(Slots, Item);
    FGameplayTagContainer Types;
    Item.AppendTypeTags(Types);
    const auto Worn = !bWears ? FWornChoice() : FindWornSlot(Slots, *Item.GetItemDefinition(), Types, [&Slots](int32 Slot) {
        const auto *Held = Slots[Slot].SlottedItemInstance.Get();
        return Held ? Held->GetItemDefinition() : nullptr;
    });
    if (Worn.Slot == INDEX_NONE) return Pack;
    auto &Slot = Slots[Worn.Slot];
    if (auto *Old = Slot.SlottedItemInstance.Get()) {
        const int32 Place = FindPackSlot(Slots, *Old);
        if (Place == INDEX_NONE) return Pack;
        Slots[Place].SlottedItemInstance = Old;
        Slot.SlottedItemInstance = nullptr;
    }
    return Worn.Slot;
}
}

bool FMythicResidentPack::Roll(const MythicNpcSpawner::FRoleCatalog &Roles, uint32 Seed, FMythicResidentRecord &Record) {
    const auto *Role = Roles.Find(Record.RoleTag);
    if (!Role) return false;
    FRandomStream Random(HashCombine(Seed, 0xB34A2705u));
    for (const auto &Rule : Role->Possessions) {
        if (Random.FRand() < Rule.Chance) {
            Record.Possessions.Add({Rule.Item.ToSoftObjectPath(), Random.RandRange(Rule.MinQuantity, Rule.MaxQuantity)});
        }
    }
    return true;
}

const FMythicResidentRecord *FMythicResidentPack::Prepare(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) {
    auto &Registry = *Living.GetPersistentNPCRegistry();
    if (const auto *Known = Registry.FindNpcInventory(Id)) return Known;
    const auto Body = MythicCurrency::ResolveNpc(*Living.GetWorld(), Id);
    if (!Body.IsSet()) return nullptr;
    const auto &Identity = Body.GetFragmentData<FMythicIdentityFragment>();
    FMythicResidentRecord Record;
    Record.RoleTag = Identity.GetRoleTag();
    Roll(Living.GetRoleCatalog(), Identity.GetNameSeed(), Record);
    return &Registry.TemporaryNpcInventories.Add(Id, MoveTemp(Record));
}

const FSlots &FMythicResidentPack::GetSlots(UMythicLivingWorldSubsystem &Living) {
    auto &Empty = Living.GetPersistentNPCRegistry()->EmptyPack;
    if (!Empty || Empty->IsEmpty()) Empty = MakeShared<FSlots>(MakeSlots());
    return *Empty;
}

TConstArrayView<FMythicCarriedStack> FMythicResidentPack::Read(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) {
    check(IsInGameThread());
    auto &Registry = *Living.GetPersistentNPCRegistry();
    const auto *Record = Prepare(Living, Id);
    if (!Record || Record->bPossessionsClaimed) return {};
    if (Record->Carried) return *Record->Carried;

    auto &Game = *Living.GetWorld()->GetGameInstance();
    const auto *Items = Game.GetSubsystem<UItemizationSubsystem>();
    if (!Items || !Items->AreItemCreationClosuresPrewarmed()) return {};
    auto Slots = GetSlots(Living);
    TArray<FMythicCarriedStack> Stacks;
    auto Possessions = Record->Possessions;
    if (Record->InventorySnapshot.IsEmpty() && !Possessions.IsEmpty()) {
        TArray<const FMythicItemRoll *> Rolls;
        if (!FMythicNpcEquipment::Issue(*Game.GetSubsystem<UMythicItemFactorySubsystem>(), Id, Possessions, Slots, Rolls)) return {};
        for (int32 I = 0; I < Rolls.Num(); ++I) {
            if (!Rolls[I]) continue;
            auto &Stack = Stacks.Add_GetRef(FMythicCarriedStack::Of(*Rolls[I]->Definition));
            UMythicItemInstance::AppendTypeTags(Stack.Types, {}, Stack.Definition, Rolls[I]->Tags);
            Stack.Quantity = Rolls[I]->Quantity;
            Stack.Index = I;
            Stack.bWorn = Slots[I].AppliesEquipmentEffects();
        }
    } else {
        TArray<FMythicInventoryRestoreSlot> Staged;
        if (!Unpack(Record->InventorySnapshot, Id, Registry, Slots, Staged)) return {};
        Stacks = ListSlots(Slots);
    }
    // Making items can run other code that adds records.
    auto *Fresh = Registry.FindMutableNpcInventory(Id);
    if (!Fresh) return {};
    Fresh->Possessions = MoveTemp(Possessions);
    Fresh->Carried = MakeShared<TArray<FMythicCarriedStack>>(MoveTemp(Stacks));
    return *Fresh->Carried;
}

TSharedPtr<const TArray<FMythicCarriedStack>> FMythicResidentPack::Hold(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) {
    if (Read(Living, Id).IsEmpty()) return nullptr;
    return Living.GetPersistentNPCRegistry()->FindNpcInventory(Id)->Carried;
}

bool FMythicResidentPack::Edit(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, FEdit Change) {
    check(IsInGameThread());
    auto &World = *Living.GetWorld();
    auto &Registry = *Living.GetPersistentNPCRegistry();
    // An item has to belong to an actor before its stack can change.
    auto *Holder = World.GetGameState();
    const auto Body = MythicCurrency::ResolveNpc(World, Id);
    if (!Holder) return false;
    Read(Living, Id);
    if (!Registry.FindNpcInventory(Id) || !Registry.FlushEquipment(Id, true)) return false;
    ON_SCOPE_EXIT {
        if (Body.IsSet()) Living.MassCombat().QueueEquipment(Body.GetEntity());
    };

    const auto *Record = Registry.FindNpcInventory(Id);
    if (!Record || Record->bPossessionsClaimed) return false;
    auto Slots = GetSlots(Living);
    TArray<FMythicInventoryRestoreSlot> Staged;
    FSerializedInventoryData Data;
    TArray<uint8> Snapshot;
    if (!Unpack(Record->InventorySnapshot, Id, *Holder, Slots, Staged)) return false;
    for (const auto &Row : Staged) {
        if (Row.Item) Row.Item->SetOwner(Holder);
    }
    if (!Change(Slots) || !Data.WriteResident(Slots, Id, Snapshot)
        || Snapshot.Num() > UMythicPersistenceSettings::Get().MaxResidentInventoryBytes) return false;
    auto *Fresh = Registry.FindMutableNpcInventory(Id);
    if (!Fresh) return false;
    Fresh->InventorySnapshot = MoveTemp(Snapshot);
    Fresh->Carried = MakeShared<TArray<FMythicCarriedStack>>(ListSlots(Slots));
    return true;
}

UMythicItemInstance *FMythicResidentPack::Take(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        int32 Count) {
    if (Count <= 0) return nullptr;
    const int32 Index = Stack.Index;
    const auto *Definition = Stack.Definition;
    UMythicItemInstance *Taken = nullptr;
    const bool bSaved = Edit(Living, Id, [&](auto &Slots) {
        auto *Item = Slots.IsValidIndex(Index) ? Slots[Index].SlottedItemInstance.Get() : nullptr;
        if (!Item || Item->GetItemDefinition() != Definition || Item->GetStacks() < Count) return false;
        if (Item->GetStacks() == Count) {
            Taken = Item;
            Slots[Index].SlottedItemInstance = nullptr;
            return true;
        }
        Taken = Item->CloneForStackSplit(Living.GetWorld()->GetGameState(), Count);
        Item->SetStackSize(Item->GetStacks() - Count);
        return Taken != nullptr;
    });
    return bSaved ? Taken : nullptr;
}

bool FMythicResidentPack::Remove(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        int32 Count) {
    return Take(Living, Id, Stack, Count) != nullptr;
}

bool FMythicResidentPack::Spend(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id,
        TFunctionRef<bool(TConstArrayView<UMythicItemInstance *>, TArray<FMythicSpentItem> &)> Choose) {
    return Edit(Living, Id, [&Choose](auto &Slots) {
        TArray<UMythicItemInstance *> Pack;
        for (const auto &Slot : Slots) {
            if (Slot.SlottedItemInstance && !Slot.IsGearSlot()) Pack.Add(Slot.SlottedItemInstance.Get());
        }
        TArray<FMythicSpentItem> Spent;
        if (!Choose(Pack, Spent)) return false;
        for (const auto &Row : Spent) {
            auto *Slot = Slots.FindByPredicate([&Row](const auto &Held) { return Held.SlottedItemInstance == Row.Item; });
            if (!Slot || Row.Item->GetStacks() < Row.Count) return false;
            if (Row.Item->GetStacks() == Row.Count) Slot->SlottedItemInstance = nullptr;
            else Row.Item->SetStackSize(Row.Item->GetStacks() - Row.Count);
        }
        return true;
    });
}

bool FMythicResidentPack::EditCondition(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        TFunctionRef<void(UDurabilityFragment &)> Change) {
    return Edit(Living, Id, [&](auto &Slots) {
        const auto *Item = Slots.IsValidIndex(Stack.Index) ? Slots[Stack.Index].SlottedItemInstance.Get() : nullptr;
        auto *Condition = Item && Item->GetItemDefinition() == Stack.Definition
            ? const_cast<UDurabilityFragment *>(Item->GetFragment<UDurabilityFragment>()) : nullptr;
        if (!Condition) return false;
        Change(*Condition);
        return true;
    });
}

bool FMythicResidentPack::WearOut(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        int32 Points) {
    return EditCondition(Living, Id, Stack, [Points](UDurabilityFragment &Condition) { Condition.ApplyWear(Points); });
}

bool FMythicResidentPack::Mend(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        int32 Points) {
    return EditCondition(Living, Id, Stack, [Points](UDurabilityFragment &Condition) { Condition.ServerRepair(Points); });
}

bool FMythicResidentPack::IsArmed(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) {
    return Algo::AnyOf(Read(Living, Id), [](const auto &Stack) {
        return Stack.bWorn && !Stack.bBroken && UItemDefinition::GetFragment<UAttackFragment>(Stack.Definition);
    });
}

bool FMythicResidentPack::IsWearing(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) {
    return Algo::AnyOf(Read(Living, Id), [](const auto &Stack) { return Stack.bWorn; });
}

int32 FMythicResidentPack::Add(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, UMythicItemInstance &Item, int32 Count,
        bool bWhole) {
    int32 Left = Count;
    TStrongObjectPtr<UMythicItemInstance> Rest;
    const bool bSaved = Edit(Living, Id, [&](auto &Slots) {
        for (const auto &Slot : Slots) {
            auto *Held = Slot.SlottedItemInstance.Get();
            if (!Held || !Held->isStackableWith(&Item)) continue;
            const int32 Moved = FMath::Clamp(Item.GetItemDefinition()->StackSizeMax - Held->GetStacks(), 0, Left);
            if (Moved > 0) Held->SetStackSize(Held->GetStacks() + Moved);
            Left -= Moved;
        }
        const auto *Record = Living.GetPersistentNPCRegistry()->FindNpcInventory(Id);
        const int32 Room = Left > 0 ? MakeRoom(Slots, Item, WearsGear(Living, *Record)) : INDEX_NONE;
        if (Room != INDEX_NONE) {
            Rest.Reset(Left == Item.GetStacks() ? &Item : Item.CloneForStackSplit(Living.GetWorld()->GetGameState(), Left));
            if (!Rest) return false;
            Slots[Room].SlottedItemInstance = Rest.Get();
            Left = 0;
        }
        return bWhole ? Left == 0 : Left < Count;
    });
    return bSaved ? Count - Left : 0;
}

bool FMythicResidentPack::HasRoom(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition) {
    const auto Carried = Read(Living, Id);
    const auto &Slots = GetSlots(Living);
    FGameplayTagContainer Types;
    UMythicItemInstance::AppendTypeTags(Types, {}, &Definition, {});
    const auto Find = [&Carried](int32 Slot) {
        return Carried.FindByPredicate([Slot](const auto &Stack) { return Stack.Index == Slot; });
    };
    for (int32 I = 0; I < Slots.Num(); ++I) {
        const auto *Held = Find(I);
        if (Held ? Held->Definition == &Definition && Held->Quantity < Definition.StackSizeMax
                 : Slots[I].IsEmptyPickupSlot() && Slots[I].AcceptsType(Types)) return true;
    }
    return false;
}

int32 FMythicResidentPack::FindWornGain(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition) {
    const auto Carried = Read(Living, Id);
    const auto *Record = Living.GetPersistentNPCRegistry()->FindNpcInventory(Id);
    if (!Record || !WearsGear(Living, *Record)) return 0;
    FGameplayTagContainer Types;
    UMythicItemInstance::AppendTypeTags(Types, {}, &Definition, {});
    return FindWornSlot(GetSlots(Living), Definition, Types, [Carried](int32 Slot) {
        const auto *Held = Carried.FindByPredicate([Slot](const auto &Stack) { return Stack.Index == Slot; });
        return Held ? Held->Definition : nullptr;
    }).Gain;
}

bool FMythicResidentPack::CanWield(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition) {
    return UItemDefinition::GetFragment<UAttackFragment>(&Definition) && FindWornGain(Living, Id, Definition) > 0;
}
