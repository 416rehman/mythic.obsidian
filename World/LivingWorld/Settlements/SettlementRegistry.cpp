
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "Engine/GameInstance.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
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
    for (const FMythicCellCoord &Cell : StoredData.RasterizedCells) {
        if (!CellToSettlement.Contains(Cell)) {
            CellToSettlement.Add(Cell, AssignedId);
        }
    }

    FactionSettlements.FindOrAdd(StoredData.GoverningFaction).Add(AssignedId);
    if (!bRestored && !StoredData.Shops.IsEmpty()) {
        RefreshShopIndex();
    }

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
    CellToSettlement.Reset();
    FactionSettlements.Reset();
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
    return Settlements.Find(SettlementId);
}

FMythicSettlementData *UMythicSettlementRegistry::GetMutableSettlementData(int32 SettlementId) {
    return Settlements.Find(SettlementId);
}

const FMythicSettlementData *UMythicSettlementRegistry::GetSettlementAtCell(const FMythicCellCoord &Cell) const {
    const int32 *SettlementId = CellToSettlement.Find(Cell);
    if (SettlementId) {
        return Settlements.Find(*SettlementId);
    }
    return nullptr;
}

AMythicSettlement *UMythicSettlementRegistry::GetSettlementActor(int32 SettlementId) const {
    const TWeakObjectPtr<AMythicSettlement> *WeakPtr = SettlementActors.Find(SettlementId);
    if (WeakPtr && WeakPtr->IsValid()) {
        return WeakPtr->Get();
    }
    return nullptr;
}

void UMythicSettlementRegistry::GetSettlementsForFaction(FMythicFactionId Faction, TArray<int32> &OutSettlementIds) const {
    const TArray<int32> *FactionList = FactionSettlements.Find(Faction);
    if (FactionList) {
        OutSettlementIds = *FactionList;
    }
    else {
        OutSettlementIds.Reset();
    }
}

void UMythicSettlementRegistry::GetAllSettlementIds(TArray<int32> &OutIds) const {
    Settlements.GetKeys(OutIds);
}

void UMythicSettlementRegistry::RefreshShopIndex() {
    TSet<FMythicEntityId> &Owners = PublishedOwners.GetWriteBuffer();
    Owners.Reset();
    EarliestVacancy = TNumericLimits<double>::Max();
    ForEachShop([&](const FMythicShopSlot &Shop) {
        if (Shop.bPlayerOwned) {
            return;
        }
        if (Shop.OwnerEntityId.IsValid()) {
            Owners.Add(Shop.OwnerEntityId);
        } else if (Shop.VacatedTime.IsSet()) {
            EarliestVacancy = FMath::Min(EarliestVacancy, Shop.VacatedTime.GetValue());
        }
    });
    bHasNPCOwners = !Owners.IsEmpty();
    PublishedOwners.SwapWriteBuffers();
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
                bChanged = true;
            }
        }
    });
    if (bChanged) {
        RefreshShopIndex();
    }
}

void UMythicSettlementRegistry::TickShopSuccession(double CurrentWorldTime, double SuccessionDelay) {
    if (CurrentWorldTime < EarliestVacancy + SuccessionDelay) {
        return;
    }
    EarliestVacancy = TNumericLimits<double>::Max();
    ForEachShop([&](FMythicShopSlot &Shop) {
        if (Shop.bPlayerOwned || Shop.OwnerEntityId.IsValid() || !Shop.VacatedTime.IsSet()) {
            return;
        }
        if (CurrentWorldTime >= Shop.VacatedTime.GetValue() + SuccessionDelay) {
            Shop.VacatedTime.Reset();
        } else {
            EarliestVacancy = FMath::Min(EarliestVacancy, Shop.VacatedTime.GetValue());
        }
    });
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
                RefreshShopIndex();
                return Index;
            }
        }
    }
    return INDEX_NONE;
}

bool UMythicSettlementRegistry::ReferencesEntityIdentity(const FMythicEntityId &EntityId) const {
    check(IsInGameThread());
    return EntityId.IsValid() && PublishedOwners.SwapAndRead().Contains(EntityId);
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
        RefreshShopIndex();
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

    TArray<int32> *OldFactionList = FactionSettlements.Find(OldFaction);
    if (OldFactionList) {
        OldFactionList->Remove(SettlementId);
    }
    FactionSettlements.FindOrAdd(NewFaction).Add(SettlementId);

    Data->GoverningFaction = NewFaction;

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
        Event.Significance = Data->bIsCapital ? 1.0f : 0.7f;
        Event.CategoryFlags = EMythicEventCategory::Territory;
        CausalFabric->Submit(Event);
    }

    UE_LOG(LogMythSettlement, Verbose, TEXT("Settlement %d transferred from faction %d to %d (%d cells)"),
           SettlementId, OldFaction.Index, NewFaction.Index, Data->RasterizedCells.Num());
}

void UMythicSettlementRegistry::TickConquest(UMythicTerritoryGrid *TerritoryGrid, UMythicFactionDatabase *FactionDB,
                                             UMythicCausalFabric *CausalFabric, float ConquestThreshold) {
    if (!TerritoryGrid) {
        return;
    }

    TArray<TPair<int32, FMythicFactionId>> Conquests;
    for (const TPair<int32, FMythicSettlementData> &Pair : Settlements) {
        const FMythicSettlementData &Data = Pair.Value;
        const int32 CellCount = Data.RasterizedCells.Num();
        if (CellCount == 0) {
            continue;
        }

        TMap<FMythicFactionId, int32> FactionCellCounts;
        for (const FMythicCellCoord &Cell : Data.RasterizedCells) {
            const FMythicFactionId Dom = TerritoryGrid->GetSimulatedDominantFaction(Cell);
            if (Dom.IsValid()) {
                FactionCellCounts.FindOrAdd(Dom)++;
            }
        }

        FMythicFactionId TopFaction;
        int32 TopCount = 0;
        for (const TPair<FMythicFactionId, int32> &FC : FactionCellCounts) {
            if (FC.Value > TopCount) {
                TopCount = FC.Value;
                TopFaction = FC.Key;
            }
        }

        if (TopFaction.IsValid() && TopFaction != Data.GoverningFaction
            && static_cast<float>(TopCount) / static_cast<float>(CellCount) > ConquestThreshold) {
            Conquests.Add(TPair<int32, FMythicFactionId>(Pair.Key, TopFaction));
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
    if (!Ar.IsSaving() && !Ar.IsLoading()) {
        Super::Serialize(Ar);
        return;
    }
    check(IsInGameThread());
    if (const UWorld *World = GetWorld(); !World || World->GetNetMode() == NM_Client) {
        Ar.SetError();
        return;
    }

    constexpr int32 CurrentVersion = 3;
    int32 Version = CurrentVersion;
    int32 Count = Settlements.Num() + Detached.Num();
    Ar << Version << Count;
    const auto InvalidCount = [&Ar](int32 Entries, int64 MinimumBytes) {
        return Ar.IsError() || Entries < 0 || (Ar.IsLoading() && Entries > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes);
    };
    if (Version != CurrentVersion || InvalidCount(Count, sizeof(FMythicCellCoord) + sizeof(uint8) + sizeof(int32))) {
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
        for (auto &Pair : Settlements) {
            auto Key = KeyFor(Pair.Value);
            SerializeRow(Key, Pair.Value.GoverningFaction, Pair.Value.Shops);
        }
        for (auto &Pair : Detached) {
            auto Key = Pair.Key;
            SerializeRow(Key, Pair.Value.GoverningFaction, Pair.Value.Shops);
        }
        return;
    }

    TMap<FSettlementKey, FDetachedSettlement> Restored;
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

    // Actors may register on either side of restore. Publish only after validating the entire section.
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
    RefreshShopIndex();
}

void UMythicSettlementRegistry::RebuildIndices() {
    CellToSettlement.Reset();
    FactionSettlements.Reset();

    TArray<int32> OrderedIds;
    Settlements.GetKeys(OrderedIds);
    OrderedIds.Sort();

    for (const int32 SettlementId : OrderedIds) {
        const FMythicSettlementData &Data = Settlements[SettlementId];

        for (const FMythicCellCoord &Cell : Data.RasterizedCells) {
            if (!CellToSettlement.Contains(Cell)) {
                CellToSettlement.Add(Cell, SettlementId);
            }
        }

        FactionSettlements.FindOrAdd(Data.GoverningFaction).Add(SettlementId);
    }
}
