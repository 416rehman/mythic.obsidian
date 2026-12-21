#include "World/LivingWorld/LivingWorldSubsystem.h"

#include "Settings/MythicPersistenceSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Itemization/InventoryProviderInterface.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicItemRoll.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Death/MythicCorpse.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

FMythicCreateItemRequest FMythicResidentPossession::Request(const FMythicEntityId &Id, int32 Index) const {
    FMythicCreateItemRequest Input;
    Input.ItemDefinition = Cast<UItemDefinition>(Definition.ResolveObject());
    Input.Quantity = Quantity;
    Input.ServerSeed = HashCombine(GetTypeHash(Id), GetTypeHash(Index));
    return Input;
}

bool FMythicResidentPossession::Issue(UMythicItemFactorySubsystem &Factory, const FMythicEntityId &Id, int32 Index) {
    if (Issued) return Issued->Roll.Definition.IsValid();
    auto Item = MakeShared<FMythicIssuedItem>();
    FName Error;
    if (Factory.RollItem(Request(Id, Index), true, Item->Roll, Error) != EMythicCreateItemStatus::Success) {
        UE_LOG(LogMythLivingWorld, Warning, TEXT("Cannot issue %s to %s (%s)"),
            *Definition.ToString(), *Id.ToDebugString(), *Error.ToString());
        return false;
    }
    Issued = MoveTemp(Item);
    return true;
}

UMythicItemInstance *FMythicResidentPossession::Materialize(
    UMythicItemFactorySubsystem &Factory, UObject &Outer, const FMythicEntityId &Id, int32 Index) const {
    const auto Result = Factory.BuildReadyItem(Request(Id, Index), &Outer, Issued ? &Issued->Roll : nullptr);
    return Result.IsSuccess() ? Result.Item.Get() : nullptr;
}

namespace {
void DiscardStagedPossession(UMythicItemInstance *Item) {
    if (!IsValid(Item) || Item->GetInventoryComponent()) return;
    if (IsValid(Item->GetOwningActor())) Item->Destroy();
    else Item->MarkAsGarbage();
}

FName PossessionMap(const UWorld &World) {
    return FName(*UGameplayStatics::GetCurrentLevelName(&World, true));
}

bool CapturePossessions(UMythicInventoryComponent &Source, FMythicPendingPossessions &Pending) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    TArray<FMythicPossessionLine> Lines;
    int64 Total = 0;
    for (const auto &Slot : Source.GetAllSlots()) {
        auto *Item = Slot.SlottedItemInstance.Get();
        if (!Slot.bCanPlayerTake || !Item) continue;
        auto &Line = Lines.AddDefaulted_GetRef();
        if (!IsValid(Item) || Item->GetInventoryComponent() != &Source || !Line.Item.Capture(*Item)) return false;
        Line.Authored.Definition = FSoftObjectPath(Item->GetItemDefinition());
        Total += Line.Item.ByteData.Num();
        if (Total > Limits.MaxInventoryBytes || Lines.Num() > Limits.MaxInventorySlots) return false;
    }
    Pending.Lines = MoveTemp(Lines);
    return true;
}

}

bool FMythicPossessionLine::Stage(UWorld &World, const FMythicEntityId &Id, int32 Index,
        TStrongObjectPtr<UMythicItemInstance> &Out) {
    auto *State = World.GetGameState();
    if (!State) return false;
    if (!Item.ByteData.IsEmpty()) return Item.Stage(State, Index, Out);
    auto *Factory = UGameInstance::GetSubsystem<UMythicItemFactorySubsystem>(World.GetGameInstance());
    if (!Factory) return false;
    Out.Reset(Authored.Materialize(*Factory, *State, Id, Index));
    if (!Out.Get()) return false;
    if (Item.Capture(*Out.Get())) {
        Authored.Issued.Reset();
        return true;
    }
    DiscardStagedPossession(Out.Get());
    Item = {};
    return false;
}

bool UMythicLivingWorldSubsystem::SettleNpcPossessions(
    FMythicEntityId Id, FGuid Incident, FVector Location, UMythicInventoryComponent *Source, AMythicCorpse *Body) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    auto *Registry = PersistentNPCRegistry.Get();
    if (!World || World->GetNetMode() == NM_Client || !Incident.IsValid() || Location.ContainsNaN()
        || !Registry || !Registry->IsPermaDead(Id) || Registry->DeliveringPossessions.Contains(Id)
        || Registry->PendingPossessions.Contains(Id)) return false;
    if (Source) {
        const auto *Owner = IsValid(Source) ? Source->GetOwner() : nullptr;
        const auto *Provider = Cast<IInventoryProviderInterface>(Owner);
        if (!Provider || !Owner->HasAuthority() || Owner->GetWorld() != World || MythicCurrency::ResolveEntityId(Owner) != Id
            || Provider->GetEquipmentInventory() != Source) return false;
    }
    // A temporary kit row can retire independently. The exact source still belongs to the dying identity.
    if (!Registry->CommitEquipment(Id)) return false;
    const auto *Record = Registry->FindNpcInventory(Id);
    if ((!Record && !Source) || (Record && Record->bPossessionsClaimed)) return false;

    Registry->DeliveringPossessions.Add(Id);
    ON_SCOPE_EXIT { Registry->DeliveringPossessions.Remove(Id); };
    if (!IsValid(Body) || Body->GetWorld() != World || Body->GetSourceEntityId() != Id
        || Body->GetDeathIncidentId() != Incident || !Body->CanReceivePossessions()) Body = nullptr;

    if (Source && Body) {
        TArray<UMythicItemInstance *, TInlineAllocator<16>> Items;
        for (const auto &Slot : Source->GetAllSlots()) {
            if (Slot.bCanPlayerTake && Slot.SlottedItemInstance) Items.Add(Slot.SlottedItemInstance);
        }
        auto *Destination = Body->GetContainerInventory();
        if (Items.IsEmpty() || Destination->TryInsertItemsIntoEmptyCarriedSlots(Items, true)) {
            Registry->CompletePossessions(Id);
            return true;
        }
    }

    auto &Pending = Registry->AddPossessions(Id);
    Pending.Incident = Incident;
    Pending.Map = PossessionMap(*World);
    Pending.Location = Location;
    Pending.Body = Body;
    // The live slots supersede the previous checkpoint, even when every slot was emptied.
    if (Source) {
        Pending.Source = Source;
        return RetireNpcPossessions(Id, *Source);
    }
    auto *Resident = Registry->FindMutableNpcInventory(Id);
    if (!Resident) return false;
    Resident->Gear.Reset();
    auto Snapshot = MoveTemp(Resident->InventorySnapshot);
    auto AuthoredItems = MoveTemp(Resident->Possessions);
    if (!Snapshot.IsEmpty()) {
        FSerializedInventoryData Data;
        if (!Data.ReadResident(Snapshot, Id)) {
            if (auto *Row = Registry->FindMutableNpcInventory(Id)) {
                Row->InventorySnapshot = MoveTemp(Snapshot);
                Row->Possessions = MoveTemp(AuthoredItems);
            }
            UE_LOG(LogMythLivingWorld, Error, TEXT("Invalid inventory on death for %s"), *Id.ToDebugString());
            return false;
        }
        for (auto &Slot : Data.Slots) {
            if (Slot.bHasItem && Slot.bCanPlayerTake) {
                Pending.Lines.AddDefaulted_GetRef().Item = MoveTemp(Slot.ItemData);
            }
        }
    } else {
        for (auto &Authored : AuthoredItems) {
            if (!Authored.Issued || Authored.Issued->bCanPlayerTake) {
                Pending.Lines.AddDefaulted_GetRef().Authored = MoveTemp(Authored);
            }
        }
    }
    if (Pending.Lines.IsEmpty()) Registry->CompletePossessions(Id);
    return true;
}

bool UMythicLivingWorldSubsystem::ReleaseNpcPossessions(FMythicEntityId Id, UMythicInventoryComponent &Source) {
    check(IsInGameThread());
    auto *Registry = PersistentNPCRegistry.Get();
    if (!Registry || !Registry->IsPermaDead(Id) || Registry->DeliveringPossessions.Contains(Id)) return false;
    auto *Pending = Registry->FindPossessions(Id);
    if (!Pending || !Pending->Source.IsValid()) {
        return !Source.GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Slot) {
            return Slot.bCanPlayerTake && Slot.SlottedItemInstance;
        });
    }
    if (Pending->Source.Get() != &Source || !Source.GetOwner() || !Source.GetOwner()->HasAuthority()) return false;
    Registry->DeliveringPossessions.Add(Id);
    ON_SCOPE_EXIT { Registry->DeliveringPossessions.Remove(Id); };
    return RetireNpcPossessions(Id, Source);
}

bool UMythicLivingWorldSubsystem::RetireNpcPossessions(const FMythicEntityId &Id, UMythicInventoryComponent &Source) {
    auto *Registry = PersistentNPCRegistry.Get();
    auto *Pending = Registry->FindPossessions(Id);
    if (!CapturePossessions(Source, *Pending)) return false;
    if (auto *Row = Registry->FindMutableNpcInventory(Id)) {
        Row->InventorySnapshot.Empty();
        Row->Possessions.Empty();
    }
    if (!Source.TryResetSlots()) return false;
    Pending->Source.Reset();
    if (Pending->Lines.IsEmpty()) Registry->CompletePossessions(Id);
    return true;
}

bool UMythicLivingWorldSubsystem::TransferNpcPossessionsToCorpse(AMythicCorpse &Body) {
    check(IsInGameThread());
    const FMythicEntityId Id = Body.GetSourceEntityId();
    UWorld *World = GetWorld();
    auto *Registry = PersistentNPCRegistry.Get();
    auto *Pending = Registry ? Registry->FindPossessions(Id) : nullptr;
    if (!Pending || !World || World->GetNetMode() == NM_Client || Registry->DeliveringPossessions.Contains(Id)
        || Pending->Source.IsValid() || Pending->Drop.IsValid()
        || Pending->Incident != Body.GetDeathIncidentId() || Body.GetWorld() != World || !Body.CanReceivePossessions()
        || (Pending->Body.IsValid() && Pending->Body.Get() != &Body) || Pending->Map != PossessionMap(*World)) return false;

    Pending->Body = &Body;
    auto *Inventory = Body.GetContainerInventory();
    const int32 Count = Inventory->CountEmptyPickupSlots(Pending->Lines.Num());
    if (!Count) return false;
    Registry->DeliveringPossessions.Add(Id);
    ON_SCOPE_EXIT { Registry->DeliveringPossessions.Remove(Id); };
    // Commit only a suffix, preserving the original seed index of every unmaterialized line.
    TArray<TStrongObjectPtr<UMythicItemInstance>, TInlineAllocator<16>> Staged;
    TArray<UMythicItemInstance *, TInlineAllocator<16>> Batch;
    Staged.Reserve(Count);
    Batch.Reserve(Count);
    const int32 Start = Pending->Lines.Num() - Count;
    for (int32 Index = Start; Index < Pending->Lines.Num(); ++Index) {
        auto &Item = Staged.AddDefaulted_GetRef();
        if (!Pending->Lines[Index].Stage(*World, Id, Index, Item)) break;
        Batch.Add(Item.Get());
    }
    if (Batch.Num() != Count || !Inventory->TryInsertItemsIntoEmptyCarriedSlots(Batch)) {
        for (auto *Item : Batch) DiscardStagedPossession(Item);
        return false;
    }
    Pending->Lines.SetNum(Start, EAllowShrinking::No);
    if (Pending->Lines.IsEmpty()) Registry->CompletePossessions(Id);
    return true;
}

bool UMythicLivingWorldSubsystem::CollectNpcPossession(AMythicWorldItem &Drop, UMythicInventoryComponent &Destination) {
    check(IsInGameThread());
    const FMythicEntityId Id = Drop.PossessionVictim;
    auto *Registry = PersistentNPCRegistry.Get();
    auto *Pending = Registry ? Registry->FindPossessions(Id) : nullptr;
    if (!Pending || Pending->Drop.Get() != &Drop || !Drop.HasAuthority() || Drop.GetNetMode() == NM_Client
        || Drop.IsActorBeingDestroyed()
        || Drop.GetWorld() != GetWorld() || Destination.GetWorld() != GetWorld() || !IsValid(Drop.ItemInstance)
        || Drop.ItemInstance->GetOwningActor() != &Drop || Registry->DeliveringPossessions.Contains(Id)) return false;
    Registry->DeliveringPossessions.Add(Id);
    ON_SCOPE_EXIT { Registry->DeliveringPossessions.Remove(Id); };
    UMythicItemInstance *Batch[] = {Drop.ItemInstance};
    if (!Destination.TryInsertItemsIntoEmptyCarriedSlots(Batch)) return false;
    Pending->Drop.Reset();
    Pending->Lines.Pop(EAllowShrinking::No);
    if (Pending->Lines.IsEmpty()) Registry->CompletePossessions(Id);
    return true;
}

void UMythicLivingWorldSubsystem::RetryNpcPossessions() {
    check(IsInGameThread());
    auto *Registry = PersistentNPCRegistry.Get();
    UWorld *World = GetWorld();
    if (!Registry || Registry->PossessionOrder.IsEmpty() || !World || World->GetNetMode() == NM_Client
        || !TerritoryGrid || World->bIsTearingDown) return;

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorld_RetryNpcPossessions);
    const FName Map = PossessionMap(*World);
    auto *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    TSet<FMythicCellCoord, DefaultKeyFuncs<FMythicCellCoord>, TInlineSetAllocator<4>> Observed;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        const auto *Controller = It->Get();
        const auto *Pawn = Controller ? Controller->GetPawn().Get() : nullptr;
        if (IsValid(Pawn)) Observed.Add(TerritoryGrid->WorldToCell(Pawn->GetActorLocation()));
    }
    bool bAtCapacity = !Loot;
    const int32 Budget = FMath::Min(UMythicPopulationSettings::Get().Spawner.MaxSpawnsPerTick, Registry->PossessionOrder.Num());
    for (int32 Work = 0; Work < Budget && !Registry->PossessionOrder.IsEmpty(); ++Work) {
        auto &Cursor = Registry->NextPossession;
        if (Cursor >= Registry->PossessionOrder.Num()) Cursor = 0;
        const FMythicEntityId Id = Registry->PossessionOrder[Cursor++];
        auto *Pending = Registry->FindPossessions(Id);
        if (Registry->DeliveringPossessions.Contains(Id) || Pending->Map != Map) continue;
        if (auto *Source = Pending->Source.Get()) {
            ReleaseNpcPossessions(Id, *Source);
            continue;
        }
        const bool bObserved = Observed.Contains(TerritoryGrid->WorldToCell(Pending->Location));
        if (auto *Drop = Pending->Drop.Get()) {
            if (!bObserved) Drop->Destroy();
            continue;
        }
        if (!bObserved) continue;
        if (auto *Body = Pending->Body.Get(); Body && Body->CanReceivePossessions()) {
            if (Body->HasSearchableLoot()) continue;
            if (TransferNpcPossessionsToCorpse(*Body)) {
                Body->ServerPublishLoot(false);
                continue;
            }
            // An empty, incompatible corpse must not strand the receipt until decomposition.
            Pending->Body.Reset();
            continue;
        }
        if (bAtCapacity) continue;
        if (!Loot->HasWorldItemCapacity()) {
            bAtCapacity = true;
            continue;
        }
        Registry->DeliveringPossessions.Add(Id);
        ON_SCOPE_EXIT { Registry->DeliveringPossessions.Remove(Id); };
        TStrongObjectPtr<UMythicItemInstance> Item;
        if (!Pending->Lines.Last().Stage(*World, Id, Pending->Lines.Num() - 1, Item)) continue;
        Pending->Drop = Loot->Spawn(Item.Get(), Pending->Location, 0.f, nullptr, false, Id);
        if (!Pending->Drop.IsValid()) DiscardStagedPossession(Item.Get());
    }
}
