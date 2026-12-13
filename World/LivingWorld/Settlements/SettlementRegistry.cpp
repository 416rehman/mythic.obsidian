
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "Engine/GameInstance.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

int32 UMythicSettlementRegistry::RegisterSettlement(AMythicSettlement *Settlement, bool *OutRestored) {
    check(IsInGameThread());
    if (!Settlement || !Settlement->HasAuthority() || Settlement->GetNetMode() == NM_Client) {
        return INDEX_NONE;
    }

    if (!CapitalWeight.IsSet()) {
        const auto *Living = GetTypedOuter<UMythicLivingWorldSubsystem>();
        const auto *Settings = Living ? Living->GetSettings() : nullptr;
        if (const auto *Tuning = Settings ? Settings->SettlementSettings.LoadSynchronous() : nullptr) {
            CapitalWeight = Tuning->CapitalSignificanceMultiplier;
        }
    }
    FMythicSettlementData Data = Settlement->GetSettlementData();
    const FSettlementKey Key = KeyFor(Data);
    for (const auto &Pair : Settlements) {
        if (KeyFor(Pair.Value) == Key) {
            // A second registration must not seed territory twice or overwrite the first town's owners.
            return INDEX_NONE;
        }
    }

    FDetachedSettlement Saved;
    const bool bRestored = Detached.RemoveAndCopyValue(Key, Saved);
    if (OutRestored) {
        *OutRestored = bRestored;
    }
    const int32 AssignedId = Saved.RuntimeId == INDEX_NONE ? NextSettlementId++ : Saved.RuntimeId;
    Data.SettlementId = AssignedId;
    if (bRestored) {
        Data.GoverningFaction = Saved.GoverningFaction;
        Data.Shops = MoveTemp(Saved.Shops);
    }

    Settlements.Add(AssignedId, MoveTemp(Data));
    SettlementActors.Add(AssignedId, Settlement);

    const FMythicSettlementData &StoredData = Settlements[AssignedId];
    RebuildIndices();

    UE_LOG(LogMythSettlement, Log, TEXT("Registered settlement '%s' (ID=%d, Faction=%d, Cells=%d)"),
           *StoredData.DisplayName.ToString(), AssignedId, StoredData.GoverningFaction.Index, StoredData.RasterizedCells.Num());

    return AssignedId;
}

void UMythicSettlementRegistry::Detach(int32 SettlementId, FMythicSettlementData &Data) {
    Detached.Add(KeyFor(Data), FDetachedSettlement{Data.GoverningFaction, MoveTemp(Data.Shops), SettlementId});
}

void UMythicSettlementRegistry::DetachForTravel() {
    check(IsInGameThread());
    Detached.Reserve(Detached.Num() + Settlements.Num());
    for (auto &Pair : Settlements) {
        Detach(Pair.Key, Pair.Value);
    }
    SettlementActors.Reset();
    Settlements.Reset();
    RebuildIndices();
}

void UMythicSettlementRegistry::UnregisterSettlement(AMythicSettlement *Settlement) {
    check(IsInGameThread());
    if (!Settlement) {
        return;
    }
    const int32 *Id = SettlementActors.FindKey(TWeakObjectPtr<AMythicSettlement>(Settlement));
    if (Id) {
        const int32 SettlementId = *Id;
        Detach(SettlementId, Settlements[SettlementId]);
        SettlementActors.Remove(SettlementId);
        Settlements.Remove(SettlementId);
        RebuildIndices();
    }
}

const FMythicSettlementData *UMythicSettlementRegistry::GetSettlementData(int32 SettlementId) const {
    AdoptPublished();
    return ReadTowns.IsValidIndex(SettlementId) && ReadTowns[SettlementId].SettlementId != INDEX_NONE
        ? &ReadTowns[SettlementId] : nullptr;
}

const FMythicSettlementData *UMythicSettlementRegistry::GetSettlementAtCell(const FMythicCellCoord &Cell) const {
    const int32 Id = SettlementAt(Cell);
    return Id == INDEX_NONE ? nullptr : GetSettlementData(Id);
}

AMythicSettlement *UMythicSettlementRegistry::GetSettlementActor(int32 SettlementId) const {
    const TWeakObjectPtr<AMythicSettlement> *WeakPtr = SettlementActors.Find(SettlementId);
    if (WeakPtr && WeakPtr->IsValid()) {
        return WeakPtr->Get();
    }
    return nullptr;
}

void UMythicSettlementRegistry::GetSettlementsForFaction(FMythicFactionId Faction, TArray<int32> &OutSettlementIds) const {
    AdoptPublished();
    OutSettlementIds.Reset();
    for (int32 Id : ActiveIds) {
        if (ReadTowns[Id].GoverningFaction == Faction) {
            OutSettlementIds.Add(Id);
        }
    }
}

void UMythicSettlementRegistry::GetAllSettlementIds(TArray<int32> &OutIds) const {
    OutIds = ActiveIds;
}

void UMythicSettlementRegistry::MarkChanged() {
    bDirty = true;
    if (IsInGameThread()) {
        CommitWrites();
    }
}

void UMythicSettlementRegistry::CommitWrites() {
    if (!bDirty) {
        return;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSettlement_Publish);
    auto &View = Published.GetWriteBuffer();
    View.Towns.Reset(ActiveIds.Num());
    View.Shops.Reset();
    View.Owners.Reset();
    EarliestVacancy = TNumericLimits<double>::Max();
    const auto RecordOwner = [&](const FMythicShopSlot &Shop) {
        if (!Shop.bPlayerOwned) {
            if (Shop.OwnerEntityId.IsValid()) {
                View.Owners.Add(Shop.OwnerEntityId);
            } else if (Shop.VacatedTime.IsSet()) {
                EarliestVacancy = FMath::Min(EarliestVacancy, Shop.VacatedTime.GetValue());
            }
        }
    };
    for (int32 Id : ActiveIds) {
        const auto &Data = Settlements.FindChecked(Id);
        View.Towns.Add({Data.GoverningFaction, Data.Shops.Num()});
        for (const auto &Shop : Data.Shops) {
            View.Shops.Add({Shop.OwnerEntityId, Shop.VacatedTime});
            RecordOwner(Shop);
        }
    }
    for (const auto &Pair : Detached) {
        for (const auto &Shop : Pair.Value.Shops) {
            RecordOwner(Shop);
        }
    }
    bHasNPCOwners = !View.Owners.IsEmpty();
    bDirty = false;
    Published.SwapWriteBuffers();
    if (IsInGameThread()) {
        AdoptPublished();
    }
}

const UMythicSettlementRegistry::FSnapshot &UMythicSettlementRegistry::AdoptPublished() const {
    check(IsInGameThread());
    if (bVisiting || !Published.IsDirty()) {
        return Published.Read();
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSettlement_Adopt);
    const auto &View = Published.SwapAndRead();
    check(View.Towns.Num() == ActiveIds.Num());
    int32 Slot = 0;
    for (int32 Index = 0; Index < ActiveIds.Num(); ++Index) {
        auto &Data = ReadTowns[ActiveIds[Index]];
        const auto &State = View.Towns[Index];
        if (Data.GoverningFaction != State.Governor) {
            Data.GoverningFaction = State.Governor;
            ++PublicRevision;
        }
        check(Data.Shops.Num() == State.ShopCount);
        for (auto &Shop : Data.Shops) {
            const auto &Current = View.Shops[Slot++];
            Shop.OwnerEntityId = Current.Owner;
            Shop.VacatedTime = Current.Vacancy;
        }
    }
    return View;
}

uint64 UMythicSettlementRegistry::GetPublicRevision() const {
    AdoptPublished();
    return PublicRevision;
}

void UMythicSettlementRegistry::HandleNPCDeaths(const TMap<FMythicEntityId, double> &Deaths) {
    if (!bHasNPCOwners || Deaths.IsEmpty()) {
        return;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSettlementRegistry_HandleNPCDeaths);
    bool bChanged = false;
    ForEachShop([&](FMythicShopSlot &Shop) {
        if (!Shop.bPlayerOwned && Shop.OwnerEntityId.IsValid()) {
            const double *DeathTime = Deaths.Find(Shop.OwnerEntityId);
            if (DeathTime && *DeathTime >= 0.0 && FMath::IsFinite(*DeathTime)) {
                Shop.OwnerEntityId.Reset();
                Shop.VacatedTime = *DeathTime;
                EarliestVacancy = FMath::Min(EarliestVacancy, *DeathTime);
                bChanged = true;
            }
        }
    });
    if (bChanged) {
        MarkChanged();
    }
}

void UMythicSettlementRegistry::TickShopSuccession(double CurrentWorldTime, double SuccessionDelay) {
    if (CurrentWorldTime < EarliestVacancy + SuccessionDelay) {
        return;
    }
    ForEachShop([&](FMythicShopSlot &Shop) {
        if (Shop.VacatedTime.IsSet() && CurrentWorldTime >= Shop.VacatedTime.GetValue() + SuccessionDelay) {
            Shop.VacatedTime.Reset();
        }
    });
    MarkChanged();
}

bool UMythicSettlementRegistry::CanClaimShop(const FMythicShopSlot &Shop, const FGameplayTag &ClaimantRole) {
    return !Shop.OwnerEntityId.IsValid() && !Shop.bPlayerOwned && !Shop.VacatedTime.IsSet()
        && Shop.RequiredRole.IsValid() && ClaimantRole.MatchesTag(Shop.RequiredRole);
}

int32 UMythicSettlementRegistry::ClaimVacantShop(
    int32 SettlementId, const FMythicEntityId &ClaimantEntityId, const FGameplayTag &ClaimantRole) {
    check(IsInGameThread());
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || ClaimantEntityId.GetDomain() != EMythicEntityDomain::LivingWorld) {
        return INDEX_NONE;
    }
    const UGameInstance *Game = World->GetGameInstance();
    const auto *Living = Game ? Game->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const auto *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    const auto *Identity = People ? People->FindIdentityRecord(ClaimantEntityId) : nullptr;
    if (!Identity || Identity->IsPermaDead()) {
        return INDEX_NONE;
    }
    if (auto *Data = Settlements.Find(SettlementId)) {
        for (int32 Index = 0; Index < Data->Shops.Num(); ++Index) {
            FMythicShopSlot &Shop = Data->Shops[Index];
            if (CanClaimShop(Shop, ClaimantRole)) {
                Shop.OwnerEntityId = ClaimantEntityId;
                MarkChanged();
                return Index;
            }
        }
    }
    return INDEX_NONE;
}

bool UMythicSettlementRegistry::ReferencesEntityIdentity(const FMythicEntityId &EntityId) const {
    check(IsInGameThread());
    return EntityId.IsValid() && AdoptPublished().Owners.Contains(EntityId);
}

int32 UMythicSettlementRegistry::ClearOwners(TFunctionRef<bool(const FMythicEntityId &)> ShouldClear) {
    int32 Cleared = 0;
    ForEachShop([&](FMythicShopSlot &Shop) {
        if (!Shop.bPlayerOwned && Shop.OwnerEntityId.IsValid() && ShouldClear(Shop.OwnerEntityId)) {
            Shop.OwnerEntityId.Reset();
            Shop.VacatedTime.Reset();
            ++Cleared;
        }
    });
    if (Cleared) {
        MarkChanged();
    }
    return Cleared;
}

int32 UMythicSettlementRegistry::ClearUnrestorableShopOwners(const TSet<FMythicEntityId> &RestorableEntityIds) {
    return ClearOwners([&](const FMythicEntityId &Owner) { return !RestorableEntityIds.Contains(Owner); });
}

bool UMythicSettlementRegistry::ClearUnrestorableShopOwner(const FMythicEntityId &EntityId) {
    return EntityId.IsValid() && ClearOwners([&](const FMythicEntityId &Owner) { return Owner == EntityId; }) != 0;
}

void UMythicSettlementRegistry::TransferSettlement(
    int32 SettlementId,
    FMythicFactionId NewFaction,
    UMythicTerritoryGrid *TerritoryGrid,
    UMythicFactionDatabase *FactionDB,
    UMythicCausalFabric *CausalFabric) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSettlementRegistry_TransferSettlement);

    FMythicSettlementData *Data = Settlements.Find(SettlementId);
    if (!Data) {
        UE_LOG(LogMythSettlement, Warning, TEXT("TransferSettlement: settlement ID %d not found."), SettlementId);
        return;
    }

    const FMythicFactionId OldFaction = Data->GoverningFaction;
    if (OldFaction == NewFaction) {
        return;
    }

    Data->GoverningFaction = NewFaction;
    MarkChanged();

    if (TerritoryGrid) {
        for (const FMythicCellCoord &Cell : Data->RasterizedCells) {
            TerritoryGrid->SetCellInfluence(Cell, NewFaction, 1.0f);
        }
    }

    if (FactionDB) {
        const int32 CellDelta = Data->RasterizedCells.Num();

        FMythicFactionData *OldFactionData = FactionDB->GetFactionMutable(OldFaction);
        if (OldFactionData) {
            OldFactionData->ControlledCellCount = FMath::Max(0, OldFactionData->ControlledCellCount - CellDelta);
        }

        FMythicFactionData *NewFactionData = FactionDB->GetFactionMutable(NewFaction);
        if (NewFactionData) {
            NewFactionData->ControlledCellCount += CellDelta;
        }
    }

    if (CausalFabric && Data->RasterizedCells.Num() > 0) {
        FMythicWorldEvent Event;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_TERRITORY_SETTLEMENT_TRANSFER;
        Event.PrimaryFaction = NewFaction;
        Event.SecondaryFaction = OldFaction;
        Event.Cell = Data->RasterizedCells[0];
        Event.CategoryFlags = EMythicEventCategory::Territory;
        CausalFabric->Submit(Event, nullptr, nullptr, Data->bIsCapital ? CapitalWeight.Get(1.f) : 1.f);
    }

    UE_LOG(LogMythSettlement, Verbose, TEXT("Settlement %d transferred from faction %d to %d (%d cells)"),
           SettlementId, OldFaction.Index, NewFaction.Index, Data->RasterizedCells.Num());
}

void UMythicSettlementRegistry::TickConquest(UMythicTerritoryGrid *TerritoryGrid, UMythicFactionDatabase *FactionDB,
                                             UMythicCausalFabric *CausalFabric, float ConquestThreshold) {
    if (!TerritoryGrid) {
        return;
    }

    Conquests.Reset();
    Votes.SetNumZeroed(FMythicFactionId::InvalidIndex);
    for (int32 SettlementId : ActiveIds) {
        const auto &Data = Settlements.FindChecked(SettlementId);
        const int32 CellCount = Data.RasterizedCells.Num();
        if (!CellCount) {
            continue;
        }
        FMythicFactionId TopFaction;
        int32 TopCount = 0;
        for (const auto &Cell : Data.RasterizedCells) {
            const auto Faction = TerritoryGrid->GetSimulatedDominantFaction(Cell);
            if (!Faction.IsValid()) {
                continue;
            }
            const int32 Count = ++Votes[Faction.Index];
            if (Count > TopCount || (Count == TopCount && Faction.Index < TopFaction.Index)) {
                TopCount = Count;
                TopFaction = Faction;
            }
        }
        if (!TopCount) {
            continue;
        }
        FMemory::Memzero(Votes.GetData(), Votes.Num() * sizeof(int32));
        if (TopFaction.IsValid() && TopFaction != Data.GoverningFaction
            && static_cast<float>(TopCount) / static_cast<float>(CellCount) > ConquestThreshold) {
            Conquests.Emplace(SettlementId, TopFaction);
        }
    }

    for (const TPair<int32, FMythicFactionId> &C : Conquests) {
        TransferSettlement(C.Key, C.Value, TerritoryGrid, FactionDB, CausalFabric);
    }
}

void UMythicSettlementRegistry::SeedTerritoryFromSettlements(UMythicTerritoryGrid *TerritoryGrid, UMythicFactionDatabase *FactionDB) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSettlementRegistry_SeedTerritory);

    if (!TerritoryGrid || !FactionDB) {
        UE_LOG(LogMythSettlement, Error, TEXT("SeedTerritory: missing TerritoryGrid or FactionDB."));
        return;
    }

    TMap<FMythicFactionId, int32> FactionCellCounts;
    int32 TotalCellsSeeded = 0;

    for (const auto &Pair : Settlements) {
        const FMythicSettlementData &Data = Pair.Value;

        if (!Data.GoverningFaction.IsValid()) {
            continue;
        }

        for (const FMythicCellCoord &Cell : Data.RasterizedCells) {
            TerritoryGrid->SetCellInfluence(Cell, Data.GoverningFaction, 1.0f);
            FactionCellCounts.FindOrAdd(Data.GoverningFaction)++;
            ++TotalCellsSeeded;
        }
    }

    for (const auto &Pair : FactionCellCounts) {
        FMythicFactionData *FactionData = FactionDB->GetFactionMutable(Pair.Key);
        if (FactionData) {
            FactionData->ControlledCellCount = Pair.Value;
        }
    }

    UE_LOG(LogMythSettlement, Log, TEXT("Seeded %d settlements across %d factions (%d total cells)"),
           Settlements.Num(), FactionCellCounts.Num(), TotalCellsSeeded);
}

void UMythicSettlementRegistry::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    if (!Ar.IsSaving() && !Ar.IsLoading()) {
        Super::Serialize(Ar);
        return;
    }
    check(IsInGameThread());
    if (const UWorld *World = GetWorld(); !World || World->GetNetMode() == NM_Client) {
        Ar.SetError();
        return;
    }

    if (Ar.IsSaving() && !CaptureCheckpoint(Pending)) {
        Ar.SetError();
        return;
    }
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

bool UMythicSettlementRegistry::CaptureCheckpoint(FCheckpoint &Pending) {
    check(IsInGameThread());
    if (const UWorld *World = GetWorld(); !World || World->GetNetMode() == NM_Client) return false;
    Pending.ByCell.Reserve(Settlements.Num() + Detached.Num());
    for (const auto &Pair : Settlements) {
        auto &Row = Pending.ByCell.Add(KeyFor(Pair.Value));
        Row.GoverningFaction = Pair.Value.GoverningFaction;
        Row.Shops = Pair.Value.Shops;
    }
    for (const auto &Pair : Detached) Pending.ByCell.Add(Pair.Key, Pair.Value);
    return Pending.ByCell.Num() == Settlements.Num() + Detached.Num();
}

void UMythicSettlementRegistry::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.ByCell.Num();
    Ar << Version << Count;
    const auto InvalidCount = [&Ar](int32 Entries, int64 MinimumBytes) {
        return Ar.IsError() || Entries < 0 || (Ar.IsLoading() && Entries > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes);
    };
    if (Version != SaveVersion || InvalidCount(Count, sizeof(FMythicCellCoord) + sizeof(uint8) + sizeof(int32))) {
        Ar.SetError();
        return;
    }

    auto SerializeRow = [&](FSettlementKey &Key, FMythicFactionId &Faction, TArray<FMythicShopSlot> &Shops) {
        int32 ShopCount = Shops.Num();
        Ar << Key.Cell.X << Key.Cell.Y << Key.Template << Faction.Index << ShopCount;
        if (InvalidCount(ShopCount, sizeof(int32) + sizeof(uint8))) {
            Ar.SetError();
            return;
        }
        if (Ar.IsLoading()) {
            Shops.SetNum(ShopCount);
        }
        for (auto &Shop : Shops) {
            // Slot order belongs to the settlement template. A display name is payload, never identity.
            Ar << Shop.ShopName << Shop.RequiredRole << Shop.bPlayerOwned << Shop.OwningPlayerIndex << Shop.VacatedTime;
            bool bValidOwner = false;
            Shop.OwnerEntityId.NetSerialize(Ar, nullptr, bValidOwner);
            if (!bValidOwner || (Shop.OwnerEntityId.IsValid() && Shop.OwnerEntityId.GetDomain() != EMythicEntityDomain::LivingWorld)
                || (Shop.bPlayerOwned && Shop.OwnerEntityId.IsValid())
                || (Shop.VacatedTime.IsSet() && (Shop.bPlayerOwned || Shop.OwnerEntityId.IsValid()
                    || !FMath::IsFinite(Shop.VacatedTime.GetValue()) || Shop.VacatedTime.GetValue() < 0.0))) {
                Ar.SetError();
                return;
            }
        }
    };

    if (Ar.IsSaving()) {
        for (auto &Pair : Pending.ByCell) {
            auto Key = Pair.Key;
            SerializeRow(Key, Pair.Value.GoverningFaction, Pair.Value.Shops);
        }
        return;
    }

    auto &Restored = Pending.ByCell;
    Restored.Reserve(Count);
    for (int32 Index = 0; Index < Count; ++Index) {
        FSettlementKey Key;
        FDetachedSettlement Row;
        SerializeRow(Key, Row.GoverningFaction, Row.Shops);
        if (Ar.IsError() || Restored.Contains(Key)) {
            Ar.SetError();
            return;
        }
        Restored.Add(Key, MoveTemp(Row));
    }
}

void UMythicSettlementRegistry::InstallCheckpoint(FCheckpoint &&Pending) {
    // Actors may register on either side of restore. Publish only after validating the entire section.
    auto &Restored = Pending.ByCell;
    for (auto &Pair : Settlements) {
        auto &Data = Pair.Value;
        FDetachedSettlement Saved;
        if (Restored.RemoveAndCopyValue(KeyFor(Data), Saved)) {
            Data.GoverningFaction = Saved.GoverningFaction;
            Data.Shops = MoveTemp(Saved.Shops);
        } else if (const auto *Actor = GetSettlementActor(Pair.Key)) {
            Data.GoverningFaction = Actor->GetSettlementData().GoverningFaction;
            Data.Shops = Actor->GetSettlementData().Shops;
        }
    }
    Detached = MoveTemp(Restored);
    RebuildIndices();
}

void UMythicSettlementRegistry::RebuildIndices() {
    check(IsInGameThread());
    const auto *Living = GetTypedOuter<UMythicLivingWorldSubsystem>();
    const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr;
    Width = Grid ? Grid->GetWidth() : 0;
    Height = Grid ? Grid->GetHeight() : 0;
    CellToSettlement.Init(INDEX_NONE, Width * Height);
    Settlements.GetKeys(ActiveIds);
    ActiveIds.Sort();
    ReadTowns.Reset(NextSettlementId);
    ReadTowns.SetNum(NextSettlementId);
    for (int32 Id : ActiveIds) {
        auto &Data = ReadTowns[Id];
        Data = Settlements.FindChecked(Id);
        for (const auto &Cell : Data.RasterizedCells) {
            if (Grid && Grid->IsValidCoord(Cell) && SettlementAt(Cell) == INDEX_NONE) {
                CellToSettlement[Cell.Y * Width + Cell.X] = Id;
            }
        }
    }
    ++PublicRevision;
    MarkChanged();
}
