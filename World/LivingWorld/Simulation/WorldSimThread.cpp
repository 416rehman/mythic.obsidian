
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/MythicPlayerEconomyDelta.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/Trading/MythicTags_Trading.h"
#include "HAL/PlatformProcess.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_INT_COUNTER(MythicWorldSimDrains, TEXT("Mythic/WorldSim/BusyDrains"));
TRACE_DECLARE_INT_COUNTER(MythicPopulationCommands, TEXT("Mythic/WorldSim/PopulationCommands"));

FMythicWorldSimThread::FMythicWorldSimThread() {}

FMythicWorldSimThread::~FMythicWorldSimThread() {
    StopThread();
}

void FMythicWorldSimThread::Setup(
    UMythicCausalFabric *InFabric,
    UMythicFactionDatabase *InFactionDB,
    UMythicTerritoryGrid *InTerritoryGrid,
    UMythicSettlementRegistry *InSettlementRegistry,
    double InTickIntervalSeconds,
    UMythicSchemeEngine *InSchemeEngine,
    FMythicPlayerResourceDeltas *InPlayerResourceDeltas,
    FMythicWeatherSimulation *InWeather
    ) {
    Weather = InWeather;
    Fabric = InFabric;
    FactionDB = InFactionDB;
    TerritoryGrid = InTerritoryGrid;
    SettlementRegistry = InSettlementRegistry;
    TickIntervalSeconds = InTickIntervalSeconds;
    SchemeEngine = InSchemeEngine;
    PlayerResourceDeltas = InPlayerResourceDeltas;

    const auto *Clock = GetDefault<UMythicClockSettings>();
    DayLength = Clock->DayLengthSeconds;
    DiplomacyWindow = Clock->DiplomacyWindowSeconds;
    IdeologyWindow = Clock->IdeologyWindowSeconds;
    MaxFactions = FactionDB ? FactionDB->GetMaxFactions() : 0;
    const auto *Simulation = GetDefault<UMythicWorldSimulationSettings>();
    const auto *Laws = GetDefault<UMythicRelationsAndLawSettings>();
    MaxReserveInjectionPerAxisPerTick = Simulation->Trading.MaxReserveInjectionPerAxisPerTick;
    MaxPopulationCommandsPerTick = FMath::Max(1, Simulation->MaxPopulationCommandsPerTick);
    FamineFoodThreshold = Simulation->FamineFoodThreshold;
    EconomyTuning = Simulation->Economy;
    Demographics = Simulation->Demographics;
    Evolution = Simulation->Evolution;
    IdeologyConfig = Simulation->Ideology;
    Diplomacy = Laws->Diplomacy;
    ArmedRoles = Simulation->ArmedRoles;
    DeathTimes.Reserve(MaxPopulationCommandsPerTick);
    TradeLatches.SetNum(MaxFactions);
    DeficitThreshold = Simulation->Trading.DeficitReserveThreshold;
    RearmThreshold = Simulation->Trading.DeficitRearmThreshold;
    if (MaxFactions > 0) {
        EventScores.Reserve(MaxFactions * MaxFactions);
        Ideology.Reserve(MaxFactions);
        TradeVolume.SetNumZeroed(MaxFactions * MaxFactions);
    }
}

void FMythicWorldSimThread::StartThread(double FirstTick) {
    if (Thread) {
        UE_LOG(LogMythWorldSim, Warning, TEXT("World sim thread already running."));
        return;
    }

    NextTickTime = FirstTick;
    IssuedSteps = GetTickCount();
    Work.store(Idle, std::memory_order_relaxed);
    WakeEvent->Reset();
    bRunning.store(true, std::memory_order_relaxed);
    Thread = FRunnableThread::Create(
        this,
        TEXT("MythicWorldSimThread"),
        0,
        TPri_BelowNormal,
        FPlatformAffinity::GetPoolThreadMask()
        );

    if (!Thread) {
        bRunning.store(false, std::memory_order_release);
        UE_LOG(LogMythWorldSim, Error, TEXT("Failed to start the world simulation thread."));
        return;
    }
    UE_LOG(LogMythWorldSim, Log, TEXT("World sim thread started. Tick interval: %.2fs"), TickIntervalSeconds);
}

void FMythicWorldSimThread::StopThread() {
    if (!Thread) {
        return;
    }

    Stop();
    Thread->WaitForCompletion();
    delete Thread;
    Thread = nullptr;

    UE_LOG(LogMythWorldSim, Log, TEXT("World sim thread stopped after %llu ticks."), GetTickCount());
}

bool FMythicWorldSimThread::Init() {
    UE_LOG(LogMythWorldSim, Log, TEXT("World sim thread initializing..."));
    return true;
}

void FMythicWorldSimThread::WakeForRecords() {
    check(IsInGameThread());
    if (IsRunning() && Work.fetch_or(Records, std::memory_order_release) == Idle) {
        WakeEvent->Trigger();
    }
}

bool FMythicWorldSimThread::Wake(int32 Steps, TArray<FSanitation> Towns, const FGameplayTagContainer &Flags) {
    check(IsInGameThread());
    if (!IsRunning() || Steps <= 0) return false;
    if (!Towns.IsEmpty() || !Flags.IsEmpty()) {
        Samples.Enqueue(FSample{IssuedSteps, IssuedSteps + Steps, MoveTemp(Towns), Flags});
    }
    IssuedSteps += Steps;
    if (Work.fetch_add(static_cast<uint64>(Steps) * Tick, std::memory_order_release) == Idle) {
        WakeEvent->Trigger();
    }
    return true;
}

void FMythicWorldSimThread::FinishDispatchedWork() const {
    check(IsInGameThread());
    uint64 Pending = Work.load(std::memory_order_acquire);
    if (!Pending) return;

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_FinishDispatchedWork);
    TRACE_COUNTER_INCREMENT(MythicWorldSimDrains);
    do {
        Work.wait(Pending, std::memory_order_acquire);
        Pending = Work.load(std::memory_order_acquire);
    } while (Pending);
}

uint32 FMythicWorldSimThread::Run() {
    // Stop may arrive after the final dispatch but before this thread consumes its wake.
    while (bRunning.load(std::memory_order_acquire) || Work.load(std::memory_order_acquire) != Idle) {
        WakeEvent->Wait();

        // The producer signals only on idle to ready. Work arriving during a batch must keep us running.
        uint64 Expected;
        do {
            const uint64 Batch = Work.exchange(Processing, std::memory_order_acquire);
            // Record readers can drain many steps at once. Schedule a single proxy update for this batch.
            for (uint64 Left = Batch / Tick; Left; --Left) {
                SimTick(NextTickTime, Left == 1 ? EStep::Simulation : EStep::Intermediate);
                TickCount.fetch_add(1, std::memory_order_relaxed);
            }
            if ((Batch & Records) && Fabric) SimTick({}, EStep::RecordsOnly);
            Expected = Processing;
        } while (!Work.compare_exchange_strong(Expected, Idle, std::memory_order_release, std::memory_order_relaxed));
        Work.notify_one();
    }
    return 0;
}

void FMythicWorldSimThread::Stop() {
    bRunning.store(false, std::memory_order_release);
    WakeEvent->Trigger();
}

void FMythicWorldSimThread::Exit() {
    UE_LOG(LogMythWorldSim, Log, TEXT("World sim thread exiting."));
}

void FMythicWorldSimThread::SimTick(TOptional<double> Due, EStep Step) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_SimTick);

    if (!FactionDB) {
        return;
    }

    if (Fabric) {
        Fabric->BeginSimulationTick(Due);
        const int32 Applied = ApplyPopulationCommands();
        if (Step == EStep::RecordsOnly) {
            Fabric->CommitWrites();
            if (Applied) {
                CommitPopulationChanges();
                OnWorldSimCommitted.Broadcast(false);
            }
            return;
        }
        if (Weather) {
            Weather->Tick(*Fabric);
        }
    }
    ReadSample();
    TickEconomy();
    TickPopulation();
    TickDiplomacy();
    TickTerritoryPropagation();
    TickIdeologyMetabolism();
    TickFactionEvolution();
    TickSchemeEngine();
    TickCrystallization();
    const bool bPendingFamine = TickHistoryAppend();

    if (SettlementRegistry) {
        const double CurrentSimTime = Fabric ? Fabric->GetSimulationTime() : 0.0;
        SettlementRegistry->TickShopSuccession(CurrentSimTime, Evolution.ShopSuccessionDelaySeconds);

        SettlementRegistry->TickConquest(TerritoryGrid, FactionDB, Fabric, Evolution.SettlementConquestThreshold);
        if (Fabric && (bPendingFamine || !TradeLatches.IsEmpty())) RecordSettlementShortages();
    }

    CommitAllSnapshots();
    if (Weather) Weather->Commit();

    if (Due) {
        NextTickTime = *Due + TickIntervalSeconds;
    }
    if (Step == EStep::Simulation) OnWorldSimCommitted.Broadcast(true);
}

bool FMythicWorldSimThread::FlushPopulationCommands() {
    if (!Fabric || !FactionDB) {
        return false;
    }
    Fabric->FlushIntake();
    int32 Count = ApplyPopulationCommands();
    if (!Count) {
        return false;
    }
    while (Count == MaxPopulationCommandsPerTick) {
        Count = ApplyPopulationCommands();
    }
    CommitPopulationChanges();
    return true;
}

void FMythicWorldSimThread::CommitPopulationChanges() {
    if (bTransferred && TerritoryGrid) {
        TerritoryGrid->CommitWrites();
        bTransferred = false;
    }
    FactionDB->CommitWrites();
    if (SettlementRegistry) {
        SettlementRegistry->CommitWrites();
    }
    Fabric->ReleasePopulationCommands();
}

int32 FMythicWorldSimThread::ApplyPopulationCommands() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_PopulationCommands);
    const int32 Registered = FactionDB->GetRegisteredCount();
    const int32 Count = Fabric->ConsumePopulationCommands(MaxPopulationCommandsPerTick, [&](TConstArrayView<FMythicPopulationCommand> Commands) {
        for (const auto &Command : Commands) {
            auto *Faction = Command.Faction.Index < Registered ? FactionDB->GetFactionMutableByIndex(Command.Faction.Index) : nullptr;
            switch (Command.Kind) {
            case FMythicPopulationCommand::EKind::Nomination: {
                if (!Faction) break;
                if (DeathTimes.Contains(Faction->LeaderEntityId)) LoseLeader(Command.Faction, *Faction);
                const bool bHadLeader = Faction->LeaderEntityId.IsValid();
                FactionDB->ReportLeaderCandidate(Command.Faction, Command.EntityId, Command.Score, &DeathTimes);
                if (!bHadLeader && Faction->LeaderEntityId.IsValid()) {
                    ReportLeader(TAG_LIVINGWORLD_EVENT_FACTION_LEADER_CHOSEN, Command.Faction, Faction->LeaderEntityId);
                }
                break;
            }
            case FMythicPopulationCommand::EKind::Transfer:
                if (SettlementRegistry && Faction) {
                    SettlementRegistry->TransferSettlement(Command.SettlementId, Command.Faction, TerritoryGrid, FactionDB, Fabric);
                    bTransferred = true;
                }
                break;
            case FMythicPopulationCommand::EKind::Residents:
                if (!Faction) break;
                Faction->Residents = FMath::Max(0, Faction->Residents + Command.Residents);
                if (Command.bFromCountry) {
                    Faction->Unsettled = FMath::Max(0., Faction->Unsettled - static_cast<double>(Command.Residents) * Demographics.PeoplePerResident);
                }
                if (Command.Residents < 0 && Command.EntityId.IsValid() && Faction->LeaderEntityId == Command.EntityId) LoseLeader(Command.Faction, *Faction);
                break;
            case FMythicPopulationCommand::EKind::Departure:
                Departures.Add(Command.EntityId, Command.Time);
                break;
            case FMythicPopulationCommand::EKind::Influence:
                if (!TerritoryGrid || !Faction || !Faction->bAlive) break;
                TerritoryGrid->PushInfluence(Command.Cell, Command.Reach, Command.Faction, Command.Score);
                bTransferred = true;
                break;
            case FMythicPopulationCommand::EKind::Favor:
                FactionDB->AddFavor(Command.Faction, Command.Other, Command.Score);
                break;
            case FMythicPopulationCommand::EKind::ShopClaim:
                if (SettlementRegistry) SettlementRegistry->ClaimShop(Command.SettlementId, Command.EntityId, Command.Role);
                break;
            case FMythicPopulationCommand::EKind::Death:
                DeathTimes.Add(Command.EntityId, Command.Time);
                Departures.Add(Command.EntityId, Command.Time);
                if (!Faction) break;
                if (Command.bResident) Faction->Residents = FMath::Max(0, Faction->Residents - 1);
                else Faction->Unsettled = FMath::Max(0., Faction->Unsettled - 1.);
                if (ArmedRoles.Contains(Command.Role)) {
                    Faction->Reserves.Arms = FMath::Min(Faction->Reserves.Arms,
                        FMath::Max(0.f, Faction->Reserves.Arms - Demographics.KillMilitaryArmsLoss));
                }
                break;
            }
        }
    });
    TRACE_COUNTER_ADD_IF_NOT_ZERO(MythicPopulationCommands, Count);
    if (!DeathTimes.IsEmpty()) {
        for (int32 Index = 0; Index < Registered; ++Index) {
            auto &Faction = *FactionDB->GetFactionMutableByIndex(Index);
            if (Faction.LeaderEntityId.IsValid() && DeathTimes.Contains(Faction.LeaderEntityId)) {
                LoseLeader({static_cast<uint8>(Index)}, Faction);
            }
            if (DeathTimes.Contains(Faction.Marked)) Faction.Marked.Reset();
        }
        DeathTimes.Reset();
    }
    if (!Departures.IsEmpty()) {
        if (SettlementRegistry) SettlementRegistry->VacateShops(Departures);
        Departures.Reset();
    }
    if (Count) FactionDB->CountPeople();
    return Count;
}

void FMythicWorldSimThread::LoseLeader(FMythicFactionId Id, FMythicFactionData &Faction) {
    ReportLeader(TAG_LIVINGWORLD_EVENT_FACTION_LEADER_LOST, Id, Faction.LeaderEntityId);
    Faction.ClearLeader();
}

void FMythicWorldSimThread::ReportLeader(const FGameplayTag &What, FMythicFactionId Id, const FMythicEntityId &Leader) {
    FMythicWorldEvent News;
    News.EventTag = What;
    News.PrimaryFaction = Id;
    News.VictimEntityId = Leader;
    News.CategoryFlags = EMythicEventCategory::Diplomacy;
    Fabric->Submit(News);
}

void FMythicWorldSimThread::CommitAllSnapshots() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_CommitSnapshots);

    if (Fabric) {
        Fabric->CommitWrites();
    }
    if (FactionDB) {
        FactionDB->CommitWrites();
    }
    if (SettlementRegistry) {
        SettlementRegistry->CommitWrites();
    }
    if (Fabric) {
        Fabric->ReleasePopulationCommands();
    }
    if (TerritoryGrid) {
        TerritoryGrid->CommitWrites();
        bTransferred = false;
    }
}


void FMythicWorldSimThread::ReadSample() {
    WorldFlags.Reset();
    const auto *Batch = Samples.Peek();
    if (!Batch) return;
    const uint64 Step = GetTickCount();
    if (Step < Batch->First) return;
    WorldFlags = Batch->WorldFlags;
    if (PlayerResourceDeltas && SettlementRegistry) {
        for (const auto &Sample : Batch->Towns) {
            // A transfer or conquest can change the governor between two grants in the same frame.
            if (const auto *Town = SettlementRegistry->GetSimulatedSettlement(Sample.SettlementId)) {
                const auto *Governor = FactionDB->GetFactionMutable(Town->GoverningFaction);
                if (Governor && Governor->bAlive && Governor->bHasEconomy) {
                    PlayerResourceDeltas->Enqueue(Town->GoverningFaction, EMythicResourceType::Food, -Sample.Food * CountDays());
                }
            }
        }
    }
    if (Step + 1 == Batch->End) Samples.Dequeue();
}

bool FMythicWorldSimThread::ReportsShortage(float Reserve, bool &bLatched) const {
    const bool bWas = bLatched;
    bLatched = bWas ? Reserve <= FMath::Max(RearmThreshold, DeficitThreshold) : Reserve <= DeficitThreshold;
    return bLatched && !bWas;
}

void FMythicWorldSimThread::RecordSettlementShortages() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_SettlementShortages);
    // A shortage can clear before the ledger sees the next snapshot. Sample the final governor and
    // reserves of this step, using the first settlement for a faction as the event location.
    bool Visited[FMythicFactionId::InvalidIndex] = {};
    for (const int32 Id : SettlementRegistry->GetActiveIds()) {
        const auto *Town = SettlementRegistry->GetSimulatedSettlement(Id);
        if (!Town) continue;
        const auto Governor = Town->GoverningFaction;
        if (!Governor.IsValid() || Visited[Governor.Index]) continue;
        auto *Faction = FactionDB->GetFactionMutable(Governor);
        if (!Faction || !Faction->bAlive || !Faction->bHasEconomy) continue;

        const bool bPending = !Faction->bFamineActive && Faction->Reserves.Food < FamineFoodThreshold;
        // An unrasterized boundary has no local witnesses. Leave the shortage pending for the next real town.
        Visited[Governor.Index] = !bPending || !Town->RasterizedCells.IsEmpty();
        if (bPending && Visited[Governor.Index]) {
            FMythicWorldEvent Famine;
            Famine.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_FAMINE;
            Famine.PrimaryFaction = Governor;
            Famine.Cell = Town->CenterCell;
            Famine.CategoryFlags = EMythicEventCategory::Diplomacy;
            Fabric->Submit(Famine);
            Faction->bFamineActive = true;
        }
        if (!TradeLatches.IsValidIndex(Governor.Index)) continue;
        auto &Latch = TradeLatches[Governor.Index];
        const auto Report = [&](float Reserve, bool &bLatched, FGameplayTag Tag) {
            if (ReportsShortage(Reserve, bLatched)) {
                FMythicWorldEvent Event;
                Event.EventTag = Tag;
                Event.PrimaryFaction = Governor;
                Event.Cell = Town->CenterCell;
                Event.CategoryFlags = EMythicEventCategory::Trade;
                Fabric->Submit(Event);
            }
        };
        Report(Faction->Reserves.Food, Latch.bFood, TAG_TRADING_EVENT_DEFICIT_FOOD);
        Report(Faction->Reserves.Materials, Latch.bMaterials, TAG_TRADING_EVENT_DEFICIT_MATERIALS);
        Report(Faction->Reserves.Arms, Latch.bArms, TAG_TRADING_EVENT_DEFICIT_ARMS);
    }
}

void FMythicWorldSimThread::TickEconomy() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Economy);

    const int32 FactionCount = FactionDB->GetRegisteredCount();
    const float RefCells = static_cast<float>(EconomyTuning.ReferenceCellCount);
    const float Epsilon = FMath::Max(UE_SMALL_NUMBER, EconomyTuning.SupplyFloor);
    const float Days = static_cast<float>(CountDays());

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive || !F->bHasEconomy) {
            continue;
        }

        if (PlayerResourceDeltas && i < FMythicFactionId::InvalidIndex) {
            FMythicFactionId Id;
            Id.Index = static_cast<uint8>(i);
            PlayerResourceDeltas->Apply(Id, F->Reserves, MaxReserveInjectionPerAxisPerTick, EconomyTuning.MaxReserve);
        }

        FMythicResourceStock NewSupply;
        if (F->bControlsTerritory && F->ControlledCellCount > 0) {
            // Fields and mines lie idle where nobody lives to work them.
            const float Homes = static_cast<float>(F->ControlledCellCount) * Demographics.PopulationPerCell;
            const float WorkedLand = F->ControlledCellCount / FMath::Max(RefCells, 1.0f) * FMath::Min(F->Population / FMath::Max(Homes, 1.f), 1.f);
            NewSupply.Food = F->BaseProduction.Food * WorkedLand;
            NewSupply.Materials = F->BaseProduction.Materials * WorkedLand;
            NewSupply.Arms = F->BaseProduction.Arms * WorkedLand;
            NewSupply.Wealth = F->BaseProduction.Wealth * WorkedLand;
        }

        if (F->bHasCivilianPopulation && F->Ideology.Authority > EconomyTuning.TaxAuthorityThreshold) {
            NewSupply.Wealth += static_cast<float>(F->Population) * EconomyTuning.TaxRate;
        }

        if (F->MilitaryStrength > EconomyTuning.ContractMilitaryThreshold &&
            F->Population < EconomyTuning.ContractPopulationCeiling) {
            NewSupply.Wealth += F->MilitaryStrength * EconomyTuning.TaxRate * EconomyTuning.ContractWealthMultiplier;
        }

        const bool bIsRaider = F->Ideology.Theft > EconomyTuning.RaidIdeologyThreshold ||
            (!F->bCanNegotiate && F->bHasEconomy);
        if (bIsRaider) {
            float NearbyTradeVolume = 0.0f;
            for (int32 j = 0; j < FactionCount; ++j) {
                if (j == i) {
                    continue;
                }
                NearbyTradeVolume += TradeVolume[i * MaxFactions + j];
            }
            const float RaidGain = NearbyTradeVolume * EconomyTuning.RaidFraction;
            NewSupply.Wealth += RaidGain * EconomyTuning.RaidWealthShare;
            NewSupply.Materials += RaidGain * EconomyTuning.RaidMaterialsShare;
        }

        // Smiths leave what the faction would have to buy back.
        const float SpareMaterials = FMath::Max(F->Reserves.Materials - EconomyTuning.TradeDeficitThreshold, 0.f);
        const float ArmsForged = FMath::Min(EconomyTuning.ArmsProductionRate,
            SpareMaterials / FMath::Max(EconomyTuning.MaterialsPerArm * Days, UE_SMALL_NUMBER));
        NewSupply.Arms += ArmsForged;
        F->Supply = NewSupply;

        FMythicResourceStock NewDemand;
        NewDemand.Food = static_cast<float>(F->Population) * EconomyTuning.FoodPerCapita;
        NewDemand.Materials = ArmsForged * EconomyTuning.MaterialsPerArm;
        NewDemand.Arms = F->MilitaryStrength * EconomyTuning.ArmsUpkeepRate;
        NewDemand.Wealth = F->MilitaryStrength * EconomyTuning.WealthUpkeepRate;
        F->Demand = NewDemand;

        for (int32 r = 0; r < ResourceTypeCount; ++r) {
            const EMythicResourceType Type = static_cast<EMythicResourceType>(r);
            const float Made = F->Supply.GetResource(Type), Used = F->Demand.GetResource(Type);
            float &Stored = F->Reserves.GetResourceMutable(Type);
            Stored += (Made - Used - Stored * EconomyTuning.UsedUpShare) * Days;
            F->Prices.GetResourceMutable(Type) = Used / FMath::Max(Made, Epsilon);
        }
        F->Reserves.ClampAll(0.f, EconomyTuning.MaxReserve);

        F->MilitaryStrength = FMath::Clamp(
            (F->Reserves.Arms * EconomyTuning.MilitaryArmsWeight + F->Reserves.Wealth * EconomyTuning.MilitaryWealthWeight)
                / FMath::Max(EconomyTuning.MaxReserve, 1.0f),
            0.0f, 1.0f
            );
    }

    const float Remembered = FMath::Pow(EconomyTuning.TradeVolumeDecay, Days);
    for (int32 k = 0; k < TradeVolume.Num(); ++k) {
        TradeVolume[k] *= Remembered;
    }
    const float Delivered = FMath::Min(EconomyTuning.TradeTransferFraction * Days, 1.f);

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *A = FactionDB->GetFactionMutableByIndex(i);
        if (!A || !A->bAlive || !A->bParticipatesInTrade) {
            continue;
        }

        FMythicFactionId IdA;
        IdA.Index = static_cast<uint8>(i);

        for (int32 j = i + 1; j < FactionCount; ++j) {
            FMythicFactionData *B = FactionDB->GetFactionMutableByIndex(j);
            if (!B || !B->bAlive || !B->bParticipatesInTrade) {
                continue;
            }

            FMythicFactionId IdB;
            IdB.Index = static_cast<uint8>(j);

            const EMythicFactionRelation Rel = FactionDB->GetWriteRelationship(IdA, IdB);
            if (Rel == EMythicFactionRelation::Hostile || Rel == EMythicFactionRelation::Unfriendly) {
                continue;
            }

            float RelMod = 1.0f;
            if (Rel == EMythicFactionRelation::Allied) { RelMod = EconomyTuning.AlliedTradePriceModifier; }
            else
                if (Rel == EMythicFactionRelation::Friendly) { RelMod = EconomyTuning.FriendlyTradePriceModifier; }

            const auto Trade = [&](FMythicFactionData &Seller, FMythicFactionData &Buyer, EMythicResourceType Type) {
                const float Surplus = Seller.Reserves.GetResource(Type) - EconomyTuning.TradeSurplusThreshold;
                const float Shortage = EconomyTuning.TradeDeficitThreshold - Buyer.Reserves.GetResource(Type);
                if (Surplus <= 0.f || Shortage <= 0.f) return;
                const float Price = Seller.Prices.GetResource(Type) * RelMod;
                float Units = FMath::Min(Surplus, Shortage) * Delivered;
                if (Price > 0.f) Units = FMath::Min(Units, Buyer.Reserves.Wealth / Price);
                Seller.Reserves.GetResourceMutable(Type) -= Units;
                Buyer.Reserves.GetResourceMutable(Type) += Units;
                Seller.Reserves.Wealth += Units * Price;
                Buyer.Reserves.Wealth -= Units * Price;
                TradeVolume[i * MaxFactions + j] += Units;
                TradeVolume[j * MaxFactions + i] += Units;
            };
            for (int32 r = 0; r < ResourceTypeCount; ++r) {
                const EMythicResourceType Type = static_cast<EMythicResourceType>(r);
                Trade(*A, *B, Type);
                Trade(*B, *A, Type);
            }
        }
    }
}


void FMythicWorldSimThread::TickPopulation() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Population);

    const int32 FactionCount = FactionDB->GetRegisteredCount();
    const double Days = CountDays();

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive) {
            continue;
        }

        // The towns count their own births, deaths and moves person by person at the same rates. This is everybody else.
        const double Died = F->Unsettled * Demographics.BaseDeathRate * Days;
        if (F->bHasCivilianPopulation) {
            const float Food = Demographics.FoodSecurity(F->Reserves.Food, F->Demand.Food);
            const double Born = CountFreeHomes(*F) * Demographics.BaseBirthRate * Food * Days;
            const double Starved = F->Unsettled * Demographics.HungerShare(Food) * Days;
            const double Leaving = F->Unsettled * Demographics.LeavingShare(Food) * Days;
            F->Unsettled = FMath::Max(0., F->Unsettled + Born - Died - Starved);
            if (auto *Refuge = Leaving > 0. ? FindRefuge(i) : nullptr) {
                const double Moved = FMath::Min3(Leaving, F->Unsettled, CountFreeHomes(*Refuge));
                F->Unsettled -= Moved;
                Refuge->Unsettled += Moved;
                FactionDB->CountPeople(*Refuge);
            }
        }
        else if (!F->bHasEconomy) {
            const double Settled = static_cast<double>(F->Residents) * Demographics.PeoplePerResident;
            F->Unsettled = ComputeCappedSpawnPopulation(F->Unsettled, F->ControlledCellCount * Demographics.SpawnRatePerCell * Days,
                static_cast<double>(F->ControlledCellCount) * Demographics.PopulationPerCell - Settled);
        }
        else {
            const double Recruits = FMath::Max(F->Reserves.Wealth, 0.f) * Demographics.RecruitmentPerWealth * Days;
            F->Unsettled = FMath::Max(0., F->Unsettled + Recruits - Died);
        }
        FactionDB->CountPeople(*F);

        if (F->Population > 0) {
            F->bHasBeenPopulated = true;
        }

        if (F->bHasBeenPopulated && F->Population <= 0 && F->ControlledCellCount <= 0) {
            FMythicFactionId DeadId;
            DeadId.Index = static_cast<uint8>(i);

            const float EscapeCapacity = F->Reserves.Wealth + F->Reserves.Arms;
            const int32 Survivors = FMath::Min(Evolution.MaxResistanceSurvivors, static_cast<int32>(EscapeCapacity * Evolution.SurvivorsPerReserve));

            if (Survivors >= Evolution.ResistancePopulationThreshold && F->Status == EMythicFactionStatus::Active) {
                FMythicFactionId ResistanceId = FactionDB->CreateFactionFromConquest(DeadId, Survivors, Evolution.ResistanceMilitaryStrength);
                if (ResistanceId.IsValid()) {
                    UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' destroyed, but %d survivors formed a Resistance! (New ID: %d)"),
                           *F->DisplayName.ToString(), Survivors, ResistanceId.Index);

                    if (Fabric) {
                        FMythicWorldEvent ResEvent;
                        ResEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_RESISTANCE;
                        ResEvent.PrimaryFaction = ResistanceId;
                        ResEvent.SecondaryFaction = DeadId;
                        ResEvent.CategoryFlags = EMythicEventCategory::Diplomacy | EMythicEventCategory::Combat;
                        Fabric->Submit(ResEvent);
                    }
                }
            }

            FactionDB->AnnihilateFaction(DeadId);

            if (Fabric) {
                FMythicWorldEvent AnnEvent;
                AnnEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_ANNIHILATION;
                AnnEvent.PrimaryFaction = DeadId;
                AnnEvent.CategoryFlags = EMythicEventCategory::Diplomacy | EMythicEventCategory::Death;
                Fabric->Submit(AnnEvent);
            }

            UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' annihilated (pop=0, cells=0)"), *F->DisplayName.ToString());
        }

        if (FactionDB && F->Status == EMythicFactionStatus::Resistance &&
            F->ControlledCellCount >= Evolution.RestorationCellThreshold) {
            FMythicFactionId RestoredId;
            RestoredId.Index = static_cast<uint8>(i);
            FactionDB->RestoreResistanceToFaction(RestoredId);

            if (Fabric) {
                FMythicWorldEvent RestEvent;
                RestEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION;
                RestEvent.PrimaryFaction = RestoredId;
                RestEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                Fabric->Submit(RestEvent);
            }
        }
    }
}


FMythicFactionData *FMythicWorldSimThread::FindRefuge(int32 FromIndex) const {
    FMythicFactionData *Best = nullptr;
    float BestFood = 0.f;
    FMythicFactionId From;
    From.Index = static_cast<uint8>(FromIndex);
    for (int32 Index = 0; Index < FactionDB->GetRegisteredCount(); ++Index) {
        auto *Host = FactionDB->GetFactionMutableByIndex(Index);
        if (Index == FromIndex || !Host->bAlive || !Host->bHasCivilianPopulation || CountFreeHomes(*Host) <= 0.) continue;
        FMythicFactionId HostId;
        HostId.Index = static_cast<uint8>(Index);
        const auto Relation = FactionDB->GetWriteRelationship(From, HostId);
        if (Relation == EMythicFactionRelation::Unfriendly || Relation == EMythicFactionRelation::Hostile) continue;
        const float Food = Demographics.FoodSecurity(Host->Reserves.Food, Host->Demand.Food);
        if (Food < Demographics.MigrationFoodThreshold || Food <= BestFood) continue;
        BestFood = Food;
        Best = Host;
    }
    return Best;
}

EMythicFactionRelation FMythicWorldSimThread::MapDiplomacyScoreToRelation(
    float Score, EMythicFactionRelation Current,
    float AllyThreshold, float FriendlyThreshold, float UnfriendlyThreshold, float HostileThreshold, float Hyst) {
    if (Score > AllyThreshold + (Current == EMythicFactionRelation::Allied ? 0.0f : Hyst)) {
        return EMythicFactionRelation::Allied;
    }
    if (Score > FriendlyThreshold + (Current == EMythicFactionRelation::Friendly ? 0.0f : Hyst)) {
        return EMythicFactionRelation::Friendly;
    }
    if (Score < HostileThreshold - (Current == EMythicFactionRelation::Hostile ? 0.0f : Hyst)) {
        return EMythicFactionRelation::Hostile;
    }
    if (Score < UnfriendlyThreshold - (Current == EMythicFactionRelation::Unfriendly ? 0.0f : Hyst)) {
        return EMythicFactionRelation::Unfriendly;
    }
    return EMythicFactionRelation::Neutral;
}

float FMythicWorldSimThread::DiplomacyShiftSignificance(EMythicFactionRelation NewRelation, const FMythicDiplomacyConfig &Rules) {
    switch (NewRelation) {
    case EMythicFactionRelation::Allied:
    case EMythicFactionRelation::Hostile: return Rules.AllianceOrWarNews;
    case EMythicFactionRelation::Friendly:
    case EMythicFactionRelation::Unfriendly: return Rules.MildShiftNews;
    default: return Rules.NeutralNews;
    }
}

float FMythicWorldSimThread::DriftTowardClamped(float Current, float Target, float Rate) {
    return FMath::Clamp(Current + (Target - Current) * Rate, -1.0f, 1.0f);
}

bool FMythicWorldSimThread::ShouldFactionSchism(float InternalDivergence, float IdeologyThreshold, bool bGeographicallyFragmented,
                                                int32 SplitPopulation, int32 MinSchismPopulation) {
    const bool bDestabilized = InternalDivergence > IdeologyThreshold || bGeographicallyFragmented;
    return bDestabilized && SplitPopulation >= FMath::Max(1, MinSchismPopulation);
}

bool FMythicWorldSimThread::CanSplinterRegister(int32 RegisteredCount, int32 MaxFactions) {
    return RegisteredCount >= 0 && MaxFactions > 0 && RegisteredCount < MaxFactions;
}

void FMythicWorldSimThread::TickDiplomacy() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Diplomacy);

    const int32 FactionCount = FactionDB->GetRegisteredCount();
    FactionDB->FadeFavor(static_cast<float>(FMath::Exp2(-TickIntervalSeconds / FMath::Max(Diplomacy.FavorHalfLifeSeconds, 1.f))));

    EventScores.Reset();
    EventScores.AddZeroed(FactionCount * FactionCount);
    if (Fabric) {
        const double CurrentTime = Fabric->GetSimulationTime();
        Fabric->VisitEventsByCategory(
            EMythicEventCategory::Combat | EMythicEventCategory::Trade | EMythicEventCategory::Diplomacy,
            CurrentTime - DiplomacyWindow, CurrentTime, Diplomacy.DiplomacyEventScanCap,
            [&](const FMythicWorldEvent &Event) {
                // Favours and insults have their own memory.
                if (Event.EventTag == TAG_LIVINGWORLD_EVENT_DIPLOMACY_FAVOR || Event.EventTag == TAG_LIVINGWORLD_EVENT_DIPLOMACY_INSULT) return true;
                const int32 First = FMath::Min(Event.PrimaryFaction.Index, Event.SecondaryFaction.Index);
                const int32 Second = FMath::Max(Event.PrimaryFaction.Index, Event.SecondaryFaction.Index);
                if (First < Second && Second < FactionCount) {
                    EventScores[First * FactionCount + Second] += (Event.CategoryFlags & EMythicEventCategory::Combat)
                        ? -Event.Significance : Event.Significance * Diplomacy.PeacefulEventWeight;
                }
                return true;
            });
    }

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *A = FactionDB->GetFactionMutableByIndex(i);
        if (!A || !A->bAlive || !A->bCanNegotiate) {
            continue;
        }

        FMythicFactionId IdA;
        IdA.Index = static_cast<uint8>(i);

        for (int32 j = i + 1; j < FactionCount; ++j) {
            FMythicFactionData *B = FactionDB->GetFactionMutableByIndex(j);
            if (!B || !B->bAlive || !B->bCanNegotiate) {
                continue;
            }

            FMythicFactionId IdB;
            IdB.Index = static_cast<uint8>(j);

            float IdeologyDist = 0.0f;
            for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                const EMythicMoralAxis AxisEnum = static_cast<EMythicMoralAxis>(Axis);
                const float Delta = A->Ideology.GetAxis(AxisEnum) - B->Ideology.GetAxis(AxisEnum);
                IdeologyDist += Delta * Delta;
            }
            IdeologyDist = FMath::Sqrt(IdeologyDist);

            const float TradeAB = TradeVolume[i * MaxFactions + j];
            const float TradeBA = TradeVolume[j * MaxFactions + i];
            const float EconDep = (TradeAB + TradeBA) * 0.5f;

            const float EventScore = EventScores[i * FactionCount + j];
            const float Score = -(IdeologyDist * Diplomacy.IdeologyWeight)
                + (EconDep * Diplomacy.DependencyWeight)
                + (EventScore * Diplomacy.EventWeight)
                + (FactionDB->GetWriteFavor(IdA, IdB) * Diplomacy.FavorWeight);

            const EMythicFactionRelation CurrentRel = FactionDB->GetWriteRelationship(IdA, IdB);
            const EMythicFactionRelation NewRel = MapDiplomacyScoreToRelation(
                Score, CurrentRel,
                Diplomacy.AllyThreshold, Diplomacy.FriendlyThreshold,
                Diplomacy.UnfriendlyThreshold, Diplomacy.HostileThreshold,
                Diplomacy.HysteresisMargin);

            if (NewRel != CurrentRel) {
                FactionDB->SetRelationship(IdA, IdB, NewRel);

                if (Fabric) {
                    FMythicWorldEvent DiploEvent;
                    DiploEvent.EventTag = TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT;
                    DiploEvent.PrimaryFaction = IdA;
                    DiploEvent.SecondaryFaction = IdB;
                    DiploEvent.Significance = DiplomacyShiftSignificance(NewRel, Diplomacy);
                    DiploEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                    Fabric->Submit(DiploEvent);
                }
            }
        }
    }
}

void FMythicWorldSimThread::TickTerritoryPropagation() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Territory);

    if (TerritoryGrid) {
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Territory_Propagate);
            TerritoryGrid->PropagateInfluence();
        }

        if (FactionDB) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Territory_SyncCounts);
            const TConstArrayView<int32> CellCounts = TerritoryGrid->GetWriteCellCountsView();
            const int32 FactionCount = FactionDB->GetRegisteredCount();
            for (int32 i = 0; i < FactionCount && i < CellCounts.Num(); ++i) {
                if (FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i)) {
                    F->ControlledCellCount = CellCounts[i];
                    F->bHasHeldTerritory |= CellCounts[i] > 0;
                }
            }
        }
    }
}


void FMythicWorldSimThread::TickIdeologyMetabolism() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Ideology);

    if (!Fabric) {
        return;
    }

    const int32 FactionCount = FactionDB->GetRegisteredCount();
    const double CurrentTime = Fabric->GetSimulationTime();
    Ideology.Reset();
    Ideology.AddDefaulted(FactionCount);
    Fabric->VisitEventsByCategory(MAX_uint16, CurrentTime - IdeologyWindow, CurrentTime, IdeologyConfig.IdeologyEventScanCap,
        [&](const FMythicWorldEvent &Event) {
            if (Event.Significance < IdeologyConfig.DriftMinSignificance || !Event.MoralVector.HasDirection()) {
                return true;
            }
            if (Ideology.IsValidIndex(Event.PrimaryFaction.Index)) {
                Ideology[Event.PrimaryFaction.Index].Add(Event, Event.Significance);
            }
            if (Event.SecondaryFaction != Event.PrimaryFaction && Ideology.IsValidIndex(Event.SecondaryFaction.Index)) {
                Ideology[Event.SecondaryFaction.Index].Add(Event, Event.Significance);
            }
            return true;
        });

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive || !F->bCanNegotiate) {
            continue;
        }

        const FIdeologyTotals &Totals = Ideology[i];
        if (Totals.Count > 0) {
            const float InvCount = 1.0f / static_cast<float>(Totals.Count);
            for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                const EMythicMoralAxis AxisEnum = static_cast<EMythicMoralAxis>(Axis);
                const float EventMean = Totals.Sum[Axis] * InvCount;
                const float CurrentValue = F->Ideology.GetAxis(AxisEnum);
                F->Ideology.GetAxisMutable(AxisEnum) = DriftTowardClamped(CurrentValue, EventMean, IdeologyConfig.IdeologyDriftRate);
            }

            F->bIdeologyDirty = true;
        }

        if (!F->bControlsTerritory && F->ControlledCellCount > 0) {
            for (int32 j = 0; j < FactionCount; ++j) {
                if (j == i) {
                    continue;
                }
                FMythicFactionData *Other = FactionDB->GetFactionMutableByIndex(j);
                if (!Other || !Other->bAlive || !Other->bControlsTerritory) {
                    continue;
                }

                const float TradeBetween = TradeVolume[i * MaxFactions + j] + TradeVolume[j * MaxFactions + i];
                if (TradeBetween <= 0.0f) {
                    continue;
                }

                for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                    const EMythicMoralAxis AxisEnum = static_cast<EMythicMoralAxis>(Axis);
                    const float SourceValue = F->Ideology.GetAxis(AxisEnum);
                    const float TargetValue = Other->Ideology.GetAxis(AxisEnum);
                    Other->Ideology.GetAxisMutable(AxisEnum) = DriftTowardClamped(TargetValue, SourceValue, IdeologyConfig.IdeologyBleedRate);
                }
            }
        }
    }
}


void FMythicWorldSimThread::TickFactionEvolution() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_FactionEvolution);

    const int32 FactionCount = FactionDB->GetRegisteredCount();

    AnnihilatedIndices.Reset();
    Ideology.Reset();
    Ideology.AddDefaulted(FactionCount);
    if (Fabric) {
        const double Now = Fabric->GetSimulationTime();
        Fabric->VisitEventsByCategory(MAX_uint16, Now - DiplomacyWindow, Now, IdeologyConfig.IdeologyEventScanCap,
            [&](const FMythicWorldEvent &Event) {
                // The record is newest first. A schism ends the evidence window for both factions.
                if (Event.EventTag == TAG_LIVINGWORLD_EVENT_FACTION_SCHISM) {
                    for (const FMythicFactionId Id : {Event.PrimaryFaction, Event.SecondaryFaction}) {
                        if (Id.Index < FactionCount) {
                            if (auto *Faction = FactionDB->GetFactionMutableByIndex(Id.Index)) {
                                Faction->LastSchismEventId = FMath::Max(Faction->LastSchismEventId, Event.EventId);
                            }
                        }
                    }
                }
                // Both are filed under the faction they were done to, and say nothing about what its own people believe.
                if (Event.EventTag.MatchesTag(TAG_WORLD_EVENT_DEATH_PERMANENT)
                    || Event.EventTag.MatchesTag(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED)) return true;
                const int32 Index = Event.PrimaryFaction.Index;
                if (Ideology.IsValidIndex(Index) && Event.MoralVector.HasDirection()) {
                    const auto *Faction = FactionDB->GetFactionMutableByIndex(Index);
                    if (Faction && Event.EventId > Faction->LastSchismEventId) {
                        Ideology[Index].Add(Event, 1.0f);
                    }
                }
                return true;
            });
    }

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive) {
            if (F && !F->bAlive && F->LastAlivePopulation > 0) {
                AnnihilatedIndices.Add(i);
            }
            continue;
        }

        FMythicFactionId FId;
        FId.Index = static_cast<uint8>(i);

        if (!F->bControlsTerritory &&
            F->ControlledCellCount >= Evolution.TerritorialCellThreshold &&
            F->Population >= Evolution.MinTerritorialPopulation &&
            F->bCanNegotiate) {
            F->bControlsTerritory = true;
            F->bHasCivilianPopulation = true;
            F->bParticipatesInTrade = true;

            if (Fabric) {
                FMythicWorldEvent EvolutionEvent;
                EvolutionEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_EVOLUTION;
                EvolutionEvent.PrimaryFaction = FId;
                EvolutionEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                Fabric->Submit(EvolutionEvent);
            }

            UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' evolved: gained territorial control (cells=%d, pop=%d)"),
                   *F->DisplayName.ToString(), F->ControlledCellCount, F->Population);
        }

        if (F->bControlsTerritory && F->bHasHeldTerritory &&
            F->ControlledCellCount <= Evolution.DevolveCellThreshold &&
            F->MilitaryStrength < Evolution.DevolveMilitaryStrength) {
            F->bControlsTerritory = false;

            if (Fabric) {
                FMythicWorldEvent DevolutionEvent;
                DevolutionEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_DEVOLUTION;
                DevolutionEvent.PrimaryFaction = FId;
                DevolutionEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                Fabric->Submit(DevolutionEvent);
            }

            UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' devolved: lost territorial control (cells=%d, military=%.2f)"),
                   *F->DisplayName.ToString(), F->ControlledCellCount, F->MilitaryStrength);
        }


        if (!CanSplinterRegister(FactionDB->GetRegisteredCount(), FactionDB->GetMaxFactions())
            || F->Unsettled < FMath::Max(1, Evolution.MinSchismPopulation)) {
            continue;
        }
        TArray<FMythicCellCoord> DetachedRegion;
        if (TerritoryGrid) {
            // A town holds the land around it for its rulers, however far away they are.
            const auto Towns = SettlementRegistry ? SettlementRegistry->FindGovernedTowns(FId) : TArray<FMythicCellCoord>();
            TerritoryGrid->FindDetachedRegion(FId, F->ControlledCellCount, Evolution.MinSchismSize / 2, Towns, DetachedRegion);
        }
        // Land that breaks away takes the people who live on it.
        const double SplitShare = DetachedRegion.IsEmpty() ? Evolution.SchismPopulationShare
            : static_cast<double>(DetachedRegion.Num()) / FMath::Max(DetachedRegion.Num(), F->ControlledCellCount);
        const int32 SplitPop = FMath::RoundToInt32(F->Unsettled * SplitShare);

        float InternalDivergence = 0.0f;
        const FIdeologyTotals &Evidence = Ideology[i];
        if (Evidence.Count >= Evolution.MinSchismDeeds) {
            const float InvCount = 1.0f / static_cast<float>(Evidence.Count);
            for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                const float Delta = Evidence.Sum[Axis] * InvCount - F->Ideology.GetAxis(static_cast<EMythicMoralAxis>(Axis));
                InternalDivergence += Delta * Delta;
            }
            InternalDivergence = FMath::Sqrt(InternalDivergence);
        }

        if (ShouldFactionSchism(InternalDivergence, Evolution.SchismIdeologyThreshold, !DetachedRegion.IsEmpty(),
                                SplitPop, Evolution.MinSchismPopulation)) {
            FMythicFactionData NewFaction;

            const int32 NewIndex = FactionDB->GetRegisteredCount();
            NewFaction.DisplayName = FText::FromString(
                FString::Printf(TEXT("%s Separatists"), *F->DisplayName.ToString())
                );

            NewFaction.FactionTag = FGameplayTag();

            NewFaction.Ideology = F->Ideology;
            FRandomStream MutationStream(HashCombineFast(GetTypeHash(FId.Index), HashCombineFast(GetTypeHash(NewIndex), F->LastSchismEventId)));
            for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                const EMythicMoralAxis AxisEnum = static_cast<EMythicMoralAxis>(Axis);
                const float Mutation = MutationStream.FRandRange(
                    -Evolution.SchismIdeologyMutation,
                    Evolution.SchismIdeologyMutation
                    );
                NewFaction.Ideology.GetAxisMutable(AxisEnum) = FMath::Clamp(
                    F->Ideology.GetAxis(AxisEnum) + Mutation, -1.0f, 1.0f
                    );
            }

            NewFaction.Population = SplitPop;
            NewFaction.Conquest = F->Conquest;
            NewFaction.Parent = FId;
            NewFaction.bControlsTerritory = false;
            NewFaction.bHasEconomy = F->bHasEconomy;
            NewFaction.bHasCivilianPopulation = F->bHasCivilianPopulation;
            NewFaction.bParticipatesInTrade = F->bParticipatesInTrade;
            NewFaction.bCanNegotiate = F->bCanNegotiate;
            const float PopRatio = static_cast<float>(SplitPop) / F->Population;
            NewFaction.Reserves = F->Reserves;
            NewFaction.Reserves *= PopRatio;

            NewFaction.DisapproveThreshold = F->DisapproveThreshold;
            NewFaction.CondemnThreshold = F->CondemnThreshold;
            NewFaction.HostileThreshold = F->HostileThreshold;

            FMythicFactionId NewId = FactionDB->RegisterFaction(NewFaction);

            if (NewId.IsValid()) {
                FMythicFactionData* Child = FactionDB->GetFactionMutable(NewId);
                const int32 SplitCells = TerritoryGrid ? TerritoryGrid->TransferRegion(FId, NewId, DetachedRegion) : 0;
                const float ProductionShare = F->ControlledCellCount > 0 ? static_cast<float>(SplitCells) / F->ControlledCellCount : PopRatio;
                Child->BaseProduction = F->BaseProduction;
                Child->BaseProduction *= ProductionShare;
                F->BaseProduction *= 1.f - ProductionShare;
                Child->ControlledCellCount = SplitCells;
                Child->bHasHeldTerritory = SplitCells > 0;
                Child->bControlsTerritory = F->bControlsTerritory && SplitCells > 0;
                F->ControlledCellCount -= SplitCells;
                F->Unsettled -= SplitPop;
                FactionDB->CountPeople(*F);
                F->Reserves *= 1.f - PopRatio;
                FactionDB->SetRelationship(FId, NewId, EMythicFactionRelation::Hostile);

                for (int32 k = 0; k < FactionCount; ++k) {
                    if (k == i) {
                        continue;
                    }
                    FMythicFactionId OtherId;
                    OtherId.Index = static_cast<uint8>(k);
                    const EMythicFactionRelation ParentRel = FactionDB->GetWriteRelationship(FId, OtherId);

                    EMythicFactionRelation InheritedRel = EMythicFactionRelation::Neutral;
                    switch (ParentRel) {
                    case EMythicFactionRelation::Allied:
                        InheritedRel = EMythicFactionRelation::Friendly;
                        break;
                    case EMythicFactionRelation::Friendly:
                        InheritedRel = EMythicFactionRelation::Neutral;
                        break;
                    case EMythicFactionRelation::Neutral:
                        InheritedRel = EMythicFactionRelation::Neutral;
                        break;
                    case EMythicFactionRelation::Unfriendly:
                        InheritedRel = EMythicFactionRelation::Unfriendly;
                        break;
                    case EMythicFactionRelation::Hostile:
                        InheritedRel = EMythicFactionRelation::Hostile;
                        break;
                    }
                    FactionDB->SetRelationship(NewId, OtherId, InheritedRel);
                }

                if (Fabric) {
                    FMythicWorldEvent SchismEvent;
                    SchismEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_SCHISM;
                    SchismEvent.PrimaryFaction = FId;
                    SchismEvent.SecondaryFaction = NewId;
                    SchismEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                    const uint32 EventId = Fabric->Submit(SchismEvent);
                    Child->LastSchismEventId = F->LastSchismEventId = EventId;
                }

                UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' schism → new faction '%s' (pop=%d, cells=%d)"),
                       *F->DisplayName.ToString(), *NewFaction.DisplayName.ToString(), SplitPop, SplitCells);
            }
        }
    }

    for (int32 DeadIdx : AnnihilatedIndices) {
        FMythicFactionData *Dead = FactionDB->GetFactionMutableByIndex(DeadIdx);
        if (!Dead || Dead->LastAlivePopulation <= 0) {
            continue;
        }

        FMythicFactionId DeadId;
        DeadId.Index = static_cast<uint8>(DeadIdx);

        int32 BestAbsorber = -1;
        int32 BestTier = 0;
        int32 BestPop = -1;

        for (int32 j = 0; j < FactionCount; ++j) {
            FMythicFactionData *Candidate = FactionDB->GetFactionMutableByIndex(j);
            if (!Candidate || !Candidate->bAlive || !Candidate->bHasCivilianPopulation) {
                continue;
            }

            FMythicFactionId CandId;
            CandId.Index = static_cast<uint8>(j);
            const EMythicFactionRelation Rel = FactionDB->GetWriteRelationship(DeadId, CandId);
            const int32 Tier = (Rel == EMythicFactionRelation::Allied)
                ? 2
                : (Rel == EMythicFactionRelation::Friendly)
                ? 1
                : 0;
            if (Tier == 0) {
                continue;
            }

            if (Tier > BestTier || (Tier == BestTier && Candidate->Population > BestPop)) {
                BestAbsorber = j;
                BestTier = Tier;
                BestPop = Candidate->Population;
            }
        }

        if (BestAbsorber >= 0) {
            FMythicFactionData *Absorber = FactionDB->GetFactionMutableByIndex(BestAbsorber);
            const int32 Refugees = static_cast<int32>(
                static_cast<float>(Dead->LastAlivePopulation) * Evolution.AbsorptionFraction
            );
            Absorber->Unsettled += Refugees;
            FactionDB->CountPeople(*Absorber);

            if (Fabric) {
                FMythicFactionId AbsorberId;
                AbsorberId.Index = static_cast<uint8>(BestAbsorber);
                FMythicWorldEvent AbsorbEvent;
                AbsorbEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_ABSORPTION;
                AbsorbEvent.PrimaryFaction = AbsorberId;
                AbsorbEvent.SecondaryFaction = DeadId;
                AbsorbEvent.CategoryFlags = EMythicEventCategory::Diplomacy;
                Fabric->Submit(AbsorbEvent);
            }

            UE_LOG(LogMythWorldSim, Log, TEXT("Faction '%s' absorbed %d refugees from '%s'"),
                   *Absorber->DisplayName.ToString(), Refugees, *Dead->DisplayName.ToString());
        }

        Dead->LastAlivePopulation = 0;
    }
}

void FMythicWorldSimThread::TickSchemeEngine() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Schemes);

    if (SchemeEngine) {
        SchemeEngine->TickSchemes(static_cast<float>(CountDays()), WorldFlags);
    }
}

void FMythicWorldSimThread::TickCrystallization() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Crystallization);


    if (!FactionDB || !Fabric) {
        return;
    }

    const int32 FactionCount = FactionDB->GetRegisteredCount();


    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive) {
            continue;
        }

        FMythicFactionId FId;
        FId.Index = static_cast<uint8>(i);


        int32 VisitedCount = 0;
        int32 CombatCount = 0;
        int32 EconomyCount = 0;
        int32 DiplomacyCount = 0;
        Fabric->VisitEventsByFaction(FId, IdeologyConfig.CultureEventScan, [&](const FMythicWorldEvent &Event) {
            ++VisitedCount;
            if ((Event.CategoryFlags & EMythicEventCategory::Combat) != 0) {
                ++CombatCount;
            }
            if ((Event.CategoryFlags & EMythicEventCategory::Trade) != 0) {
                ++EconomyCount;
            }
            if ((Event.CategoryFlags & EMythicEventCategory::Diplomacy) != 0) {
                ++DiplomacyCount;
            }
            return true;
        });

        if (VisitedCount >= IdeologyConfig.CultureMinEvents) {
            const float TotalEvents = static_cast<float>(VisitedCount);
            const float CulturalThreshold = IdeologyConfig.CultureShare;
            const float CulturalDriftRate = IdeologyConfig.CultureDrift;

            if (static_cast<float>(CombatCount) / TotalEvents > CulturalThreshold) {
                const float CurrentViolence = F->Ideology.GetAxis(EMythicMoralAxis::Violence);
                F->Ideology.GetAxisMutable(EMythicMoralAxis::Violence) =
                    FMath::Clamp(CurrentViolence + CulturalDriftRate, -1.0f, 1.0f);
                F->bIdeologyDirty = true;

                UE_LOG(LogMythWorldSim, Verbose, TEXT("Crystallization: Faction '%s' warrior culture drift (combat=%d/%d)"),
                       *F->DisplayName.ToString(), CombatCount, VisitedCount);
            }

            if (static_cast<float>(EconomyCount) / TotalEvents > CulturalThreshold) {
                const float CurrentTheft = F->Ideology.GetAxis(EMythicMoralAxis::Theft);
                F->Ideology.GetAxisMutable(EMythicMoralAxis::Theft) =
                    FMath::Clamp(CurrentTheft - CulturalDriftRate, -1.0f, 1.0f);
                F->bIdeologyDirty = true;

                UE_LOG(LogMythWorldSim, Verbose, TEXT("Crystallization: Faction '%s' merchant culture drift (economy=%d/%d)"),
                       *F->DisplayName.ToString(), EconomyCount, VisitedCount);
            }

            if (static_cast<float>(DiplomacyCount) / TotalEvents > CulturalThreshold) {
                const float CurrentAuthority = F->Ideology.GetAxis(EMythicMoralAxis::Authority);
                F->Ideology.GetAxisMutable(EMythicMoralAxis::Authority) =
                    FMath::Clamp(CurrentAuthority + CulturalDriftRate, -1.0f, 1.0f);
                F->bIdeologyDirty = true;
            }
        }


        if (F->LeaderEntityId.IsValid() && F->LeaderSignificanceScore <= 0.0f) {
            F->ClearLeader();
        }
    }
}

bool FMythicWorldSimThread::TickHistoryAppend() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_HistoryAppend);
    if (!Fabric || !FactionDB) return false;

    bool bPendingFamine = false;
    const int32 FactionCount = FactionDB->GetRegisteredCount();

    for (int32 i = 0; i < FactionCount; ++i) {
        FMythicFactionData *F = FactionDB->GetFactionMutableByIndex(i);
        if (!F || !F->bAlive) {
            continue;
        }

        FMythicFactionId FId;
        FId.Index = static_cast<uint8>(i);

        // It takes more than one meal to end a famine.
        const float Enough = F->bFamineActive ? FMath::Max(RearmThreshold, FamineFoodThreshold) : FamineFoodThreshold;
        if (F->bHasEconomy && F->Reserves.Food < Enough) {
            bPendingFamine |= !F->bFamineActive;
        } else {
            if (F->bFamineActive) {
                FMythicWorldEvent Relief;
                Relief.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_FED;
                Relief.PrimaryFaction = FId;
                Relief.CategoryFlags = EMythicEventCategory::Diplomacy;
                Fabric->Submit(Relief);
            }
            F->bFamineActive = false;
        }

        const bool bWeakNow = F->MilitaryStrength < Evolution.WeaknessMilitaryStrength && F->Population > Evolution.WeaknessMinPopulation;
        if (bWeakNow && !F->bWeaknessActive) {
            F->bWeaknessActive = true;
            FMythicWorldEvent WeaknessEvent;
            WeaknessEvent.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_WEAKNESS;
            WeaknessEvent.PrimaryFaction = FId;
            WeaknessEvent.CategoryFlags = EMythicEventCategory::Diplomacy | EMythicEventCategory::Combat;
            Fabric->Submit(WeaknessEvent);
        }
        else if (!bWeakNow) {
            F->bWeaknessActive = false;
        }
    }
    return bPendingFamine;
}
