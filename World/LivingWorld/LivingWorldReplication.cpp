#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Misc/ScopeExit.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/LivingWorld/Factions/FactionColor.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "Engine/World.h"

AMythicLivingWorldReplicator::AMythicLivingWorldReplicator() {
    bReplicates = true;
    // Remote clients resolve this server-spawned actor through its dynamic NetGUID.
    bNetLoadOnClient = false;
    bAlwaysRelevant = true;
    // Open containers live here, each sent only to the players who opened it.
    bReplicateUsingRegisteredSubObjectList = true;
    PrimaryActorTick.bCanEverTick = false;
}

AMythicLivingWorldReplicator *AMythicLivingWorldReplicator::GetWorldProjection(const UObject *WorldContextObject) {
    return ForWorld(WorldContextObject ? WorldContextObject->GetWorld() : nullptr);
}

AMythicLivingWorldReplicator *AMythicLivingWorldReplicator::ForWorld(const UWorld *World) {
    const auto *State = World ? World->GetGameState<AMythicGameState>() : nullptr;
    auto *Projection = State && State->GetWorld() == World ? State->LivingProjection.Get() : nullptr;
    return Projection && Projection->GetWorld() == World ? Projection : nullptr;
}

void AMythicLivingWorldReplicator::BeginPlay() {
    Super::BeginPlay();
    UWorld *World = GetWorld();
    World->GameStateSetEvent.AddUObject(this, &ThisClass::SetGameState);
    SetGameState(World->GetGameState());
}

void AMythicLivingWorldReplicator::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    GetWorld()->GameStateSetEvent.RemoveAll(this);
    SetGameState(nullptr);
    Super::EndPlay(EndPlayReason);
}

void AMythicLivingWorldReplicator::SetGameState(AGameStateBase *NewState) {
    auto *Next = Cast<AMythicGameState>(NewState);
    if (Next && Next->GetWorld() != GetWorld()) {
        Next = nullptr;
    }
    AMythicGameState *Previous = BoundState.Get();
    if (Previous == Next) {
        return;
    }
    if (Previous && Previous->LivingProjection == this) {
        Previous->LivingProjection.Reset();
        Previous->OnLivingWorldProxiesChanged.Broadcast();
    }
    BoundState = Next;
    if (Next) {
        Next->LivingProjection = this;
        if (!HasAuthority()) {
            OnRep_Weather();
            // A player who joins sees open doors standing open, not opening.
            if (auto *Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>()) Parts->Restore(UsedSwitches);
        }
        Next->OnLivingWorldProxiesChanged.Broadcast();
    }
}

void AMythicLivingWorldReplicator::PublishWeather(const FMythicWeatherProjection &State) {
    check(HasAuthority());
    Weather = State;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicLivingWorldReplicator, Weather, this);
    ForceNetUpdate();
}

void AMythicLivingWorldReplicator::OnRep_Weather() {
    UWorld *World = GetWorld();
    if (World && ForWorld(World) == this) {
        if (auto *Environment = World->GetSubsystem<UMythicWeatherViewSubsystem>()) {
            Environment->ApplyWeather(Weather);
        }
    }
}

void AMythicLivingWorldReplicator::PublishSwitches(const TArray<FGuid> &Used) {
    check(HasAuthority());
    UsedSwitches = Used;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicLivingWorldReplicator, UsedSwitches, this);
    ForceNetUpdate();
}

void AMythicLivingWorldReplicator::OnRep_UsedSwitches() {
    auto *Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>();
    if (Parts && ForWorld(GetWorld()) == this) Parts->Follow(UsedSwitches);
}

void AMythicLivingWorldReplicator::PostNetReceive() {
    Super::PostNetReceive();
    PublishChanges();
}

void AMythicLivingWorldReplicator::PublishChanges() {
    // Fast arrays finish their swaps before PostNetReceive. Index the final order and wake UI once per batch.
    const bool bFactionsChanged = FactionKey != FactionProxies.ArrayReplicationKey;
    const bool bTerritoryChanged = TerritoryKey != TerritoryProxies.ArrayReplicationKey;
    if (!bFactionsChanged && !bTerritoryChanged && SettlementKey == SettlementProxies.ArrayReplicationKey
        && EncounterKey == EncounterProxies.ArrayReplicationKey) {
        return;
    }
    FactionKey = FactionProxies.ArrayReplicationKey;
    TerritoryKey = TerritoryProxies.ArrayReplicationKey;
    SettlementKey = SettlementProxies.ArrayReplicationKey;
    EncounterKey = EncounterProxies.ArrayReplicationKey;
    if (bFactionsChanged) {
        FactionTagIndex.Reset();
        if (!HasAuthority()) {
            FactionProxyIndex.Reset();
        }
        for (int32 Index = 0; Index < FactionProxies.Items.Num(); ++Index) {
            const auto &Item = FactionProxies.Items[Index];
            if (!HasAuthority()) {
                FactionProxyIndex.Add(Item.FactionId, Index);
            }
            if (Item.FactionTag.IsValid()) {
                FactionTagIndex.Add(Item.FactionTag, Index);
            }
        }
    }
    if (bTerritoryChanged && !HasAuthority()) {
        // Cell coordinates never change in place. Only a removal can move existing rows.
        if (TerritoryProxies.bRemovedCells) {
            TerritoryProxyIndex.Reset();
            TerritoryProxies.bRemovedCells = false;
        }
        for (int32 Index = TerritoryProxyIndex.Num(); Index < TerritoryProxies.Items.Num(); ++Index) {
            TerritoryProxyIndex.Add(TerritoryProxies.Items[Index].Cell, Index);
        }
    }
    if (auto *State = BoundState.Get(); State && ForWorld(GetWorld()) == this) {
        State->OnLivingWorldProxiesChanged.Broadcast();
    }
}

const FMythicFactionProxyItem *AMythicLivingWorldReplicator::GetFactionProxy(FMythicFactionId FactionId) const {
    const int32 *Index = FactionProxyIndex.Find(FactionId);
    return Index ? &FactionProxies.Items[*Index] : nullptr;
}

const FMythicFactionProxyItem *AMythicLivingWorldReplicator::FindFactionByTag(FGameplayTag Tag) const {
    const int32 *Index = FactionTagIndex.Find(Tag);
    return Index ? &FactionProxies.Items[*Index] : nullptr;
}

bool AMythicLivingWorldReplicator::GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const {
    if (const int32 *Index = TerritoryProxyIndex.Find(Cell)) {
        OutProxy = TerritoryProxies.Items[*Index];
        return true;
    }
    return false;
}

bool AMythicLivingWorldReplicator::K2_GetFactionProxy(FMythicFactionId FactionId, FMythicFactionProxyItem &OutProxy) const {
    if (const FMythicFactionProxyItem *Proxy = GetFactionProxy(FactionId)) {
        OutProxy = *Proxy;
        return true;
    }
    return false;
}

TArray<FMythicFactionProxyItem> AMythicLivingWorldReplicator::K2_GetAllFactionProxies() const {
    return GetAllFactionProxies();
}

bool AMythicLivingWorldReplicator::K2_GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const {
    return GetTerritoryProxy(Cell, OutProxy);
}

TArray<FMythicEncounterProxyItem> AMythicLivingWorldReplicator::K2_GetAllEncounterProxies() const {
    return GetAllEncounterProxies();
}

void AMythicLivingWorldReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Push;
    Push.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, FactionProxies, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, TerritoryProxies, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, EncounterProxies, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, SettlementProxies, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, Weather, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicLivingWorldReplicator, UsedSwitches, Push);
}

bool AMythicLivingWorldReplicator::TerritoryProxyNeedsUpdate(const FMythicTerritoryProxyItem &Existing, FMythicFactionId NewFaction, uint8 NewContestedLevel) {
    return Existing.ControllingFaction.Index != NewFaction.Index || Existing.ContestedLevel != NewContestedLevel;
}

void AMythicLivingWorldReplicator::SyncProxies(UMythicLivingWorldSubsystem *Subsystem) {
    if (!HasAuthority() || !Subsystem || Subsystem->GetWorld() != GetWorld()) {
        return;
    }
    ON_SCOPE_EXIT { PublishChanges(); };

    if (const auto *FactionDB = Subsystem->GetFactionDatabase()) {
        const UMythicFactionDatabase::FReadScope Read(*FactionDB);
        const float MaxReserve = FMath::Max(UMythicWorldSimulationSettings::Get().Economy.MaxReserve, 1.0f);
        const auto IsVisible = [](const FMythicFactionData &Data) {
            return Data.bAlive && Data.Status != EMythicFactionStatus::Dormant
                && Data.Status != EMythicFactionStatus::Annihilated;
        };
        auto &Items = FactionProxies.Items;
        // A restore can shrink the published set. Retire those rows as well as inactive factions.
        for (int32 Index = Items.Num() - 1; Index >= 0; --Index) {
            const auto *Row = Read.Find(Items[Index].FactionId);
            if (Row && IsVisible(*Row)) {
                continue;
            }
            FactionProxyIndex.Remove(Items[Index].FactionId);
            Items.RemoveAtSwap(Index, 1, EAllowShrinking::No);
            if (Items.IsValidIndex(Index)) {
                FactionProxyIndex[Items[Index].FactionId] = Index;
            }
            FactionProxies.MarkArrayDirty();
        }

        for (int32 Index = 0; Index < Read.Rows.Num(); ++Index) {
            const auto &Data = Read.Rows[Index];
            if (!IsVisible(Data)) {
                continue;
            }
            FMythicFactionId Id;
            Id.Index = static_cast<uint8>(Index);
            const int32 *Existing = FactionProxyIndex.Find(Id);
            const bool bNew = !Existing;
            const int32 Slot = bNew ? Items.AddDefaulted() : *Existing;
            auto &Item = Items[Slot];
            if (bNew) {
                Item.FactionId = Id;
                FactionProxyIndex.Add(Id, Slot);
            }
            const auto Quantize = [](float Value) {
                return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Value, 0.f, 1.f) * MAX_uint8));
            };
            const uint8 Wealth = Quantize(Data.Reserves.Wealth / MaxReserve);
            const uint8 Military = Quantize(Data.MilitaryStrength);
            const FColor Color = MythicFactionColor::GetFactionColor(Data, Id.Index);
            if (bNew || Item.Status != Data.Status || Item.Population != Data.Population
                || Item.ControlledCellCount != Data.ControlledCellCount || Item.WealthLevel != Wealth
                || Item.MilitaryStrength != Military || Item.FactionTag != Data.FactionTag || Item.Color != Color
                || !Item.DisplayName.IdenticalTo(Data.DisplayName)) {
                Item.FactionTag = Data.FactionTag;
                Item.DisplayName = Data.DisplayName;
                Item.Color = Color;
                Item.Status = Data.Status;
                Item.Population = Data.Population;
                Item.ControlledCellCount = Data.ControlledCellCount;
                Item.WealthLevel = Wealth;
                Item.MilitaryStrength = Military;
                FactionProxies.MarkItemDirty(Item);
            }
        }
    }

    UMythicTerritoryGrid *Grid = Subsystem->GetTerritoryGrid();
    if (Grid) {
        Grid->VisitChangedCells([this](const FMythicCellCoord &Cell, const FMythicTerritoryCell &State) {
            const FMythicFactionId ControllingFaction = State.DominantFaction;
            constexpr uint8 NewContested = 0;

            if (int32 *ProxyIdxPtr = TerritoryProxyIndex.Find(Cell)) {
                FMythicTerritoryProxyItem &Proxy = TerritoryProxies.Items[*ProxyIdxPtr];
                if (TerritoryProxyNeedsUpdate(Proxy, ControllingFaction, NewContested)) {
                    Proxy.ControllingFaction = ControllingFaction;
                    Proxy.ContestedLevel = NewContested;
                    TerritoryProxies.MarkItemDirty(Proxy);
                }
            }
            else {
                FMythicTerritoryProxyItem NewProxy;
                NewProxy.Cell = Cell;
                NewProxy.ControllingFaction = ControllingFaction;
                NewProxy.ContestedLevel = NewContested;
                const int32 NewIdx = TerritoryProxies.Items.Add(NewProxy);
                TerritoryProxyIndex.Add(Cell, NewIdx);
                TerritoryProxies.MarkItemDirty(TerritoryProxies.Items[NewIdx]);
            }
        });
    }

    if (UMythicEncounterDirector *EncounterDir = GetWorld() ? GetWorld()->GetSubsystem<UMythicEncounterDirector>() : nullptr) {
        const TArray<FMythicActiveEncounter> &Active = EncounterDir->GetActiveEncounters();
        bool bEncountersChanged = false;

        for (int32 i = EncounterProxies.Items.Num() - 1; i >= 0; --i) {
            const uint32 ProxyId = EncounterProxies.Items[i].EncounterId;
            if (!Active.ContainsByPredicate([ProxyId](const FMythicActiveEncounter &E) { return E.EncounterId == ProxyId; })) {
                EncounterProxies.Items.RemoveAt(i);
                bEncountersChanged = true;
            }
        }

        for (const FMythicActiveEncounter &Enc : Active) {
            // A private order must not reveal a concealed arrival to every player.
            if (Enc.Dispatch.IsValid()) continue;
            FMythicEncounterProxyItem *Proxy = EncounterProxies.Items.FindByPredicate(
                [&Enc](const FMythicEncounterProxyItem &P) { return P.EncounterId == Enc.EncounterId; });
            if (!Proxy) {
                FMythicEncounterProxyItem NewProxy;
                NewProxy.EncounterId = Enc.EncounterId;
                NewProxy.TemplateTag = Enc.TemplateTag;
                NewProxy.State = Enc.State;
                NewProxy.Cell = Enc.Cell;
                NewProxy.OriginFaction = Enc.OriginFaction;
                const int32 NewIdx = EncounterProxies.Items.Add(NewProxy);
                EncounterProxies.MarkItemDirty(EncounterProxies.Items[NewIdx]);
                bEncountersChanged = true;
            }
            else if (Proxy->State != Enc.State) {
                Proxy->State = Enc.State;
                EncounterProxies.MarkItemDirty(*Proxy);
                bEncountersChanged = true;
            }
        }

        if (bEncountersChanged) {
            EncounterProxies.MarkArrayDirty();
        }
    }

    const auto *Towns = Subsystem->GetSettlementRegistry();
    if (!Towns) {
        return;
    }
    const UMythicSettlementRegistry::FReadScope Read(*Towns);
    if (SettlementRevision == Read.Revision) {
        return;
    }
    SettlementRevision = Read.Revision;
    const auto Ids = Towns->GetActiveIds();
    auto &Items = SettlementProxies.Items;
    int32 Index = 0;
    for (int32 Id : Ids) {
        while (Items.IsValidIndex(Index) && Items[Index].SettlementId < Id) {
            Items.RemoveAt(Index, 1, EAllowShrinking::No);
            SettlementProxies.MarkArrayDirty();
        }
        const auto &Data = *Towns->GetSettlementData(Id);
        const bool bAdded = !Items.IsValidIndex(Index) || Items[Index].SettlementId != Id;
        if (bAdded) {
            Items.InsertDefaulted(Index);
        }
        auto &Proxy = Items[Index++];
        if (bAdded || Proxy.GoverningFaction != Data.GoverningFaction || Proxy.CenterCell != Data.CenterCell
            || Proxy.bIsCapital != Data.bIsCapital || !Proxy.DisplayName.IdenticalTo(Data.DisplayName)) {
            Proxy.SettlementId = Id;
            Proxy.CenterCell = Data.CenterCell;
            Proxy.GoverningFaction = Data.GoverningFaction;
            Proxy.bIsCapital = Data.bIsCapital;
            Proxy.DisplayName = Data.DisplayName;
            SettlementProxies.MarkItemDirty(Proxy);
        }
    }
    if (Items.Num() > Index) {
        Items.SetNum(Index, EAllowShrinking::No);
        SettlementProxies.MarkArrayDirty();
    }
}
