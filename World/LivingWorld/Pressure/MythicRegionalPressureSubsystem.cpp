
#include "World/LivingWorld/Pressure/MythicRegionalPressureSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/LivingWorld/Pressure/MythicTags_Pressure.h"
#include "World/Farming/MythicFarms.h"
#include "World/Farming/MythicTags_Farming.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/GameDirector/MythicPacingDirectorSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "Replication/MythicMassViewers.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Mythic.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/Influence/MythicTags_Influence.h"


void UMythicRegionalPressureSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client) {
        return;
    }
    if (const UMythicWorldSimulationSettings *Settings = GetDefault<UMythicWorldSimulationSettings>()) {
        Config = Settings->RegionalPressure;
        FarmingConfig = Settings->Farming;
        HarvestConfig = Settings->HarvestPressure;
        bHarvestPressureEnabled = Settings->bHarvestPressureEnabled;
    }
    CheckCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(&InWorld, GetDefault<UMythicClockSettings>()->RegionalPressureCadenceId,
        {}, FSimpleDelegate::CreateUObject(this, &ThisClass::HandleCheck));
}

void UMythicRegionalPressureSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), CheckCadenceHandle);
    Cells.Reset();
    HabituationByCell.Reset();
    PendingRaids.Reset();
    LastRaidTimeByCell.Reset();
    Super::Deinitialize();
}

bool UMythicRegionalPressureSubsystem::IsAuthority() const {
    const UWorld *World = GetWorld();
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

double UMythicRegionalPressureSubsystem::Now() const {
    const UWorld *World = GetWorld();
    return World ? UMythicClockSubsystem::Now(*World) : 0.0;
}

FMythicCellCoord UMythicRegionalPressureSubsystem::CellOf(const FVector &Location) const {
    const UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (LWS && LWS->IsSystemActive()) {
        if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
            return Grid->WorldToCell(Location);
        }
    }
    return FMythicRegionalPressureRules::QuantizeToCell(Location, Config.FallbackCellSizeCm);
}


void UMythicRegionalPressureSubsystem::AddPressure(const FVector &Location, const FGameplayTag &Channel, float Amount) {
    if (!IsAuthority() || !Channel.IsValid() || Amount <= 0.0f) {
        return;
    }
    FMythicPressureCellState &State = Cells.FindOrAdd(FMythicPressureKey(CellOf(Location), Channel));
    FMythicRegionalPressureRules::Accumulate(State, Amount, Now(), Config.DecayPerSecond);
}

float UMythicRegionalPressureSubsystem::QueryPressure(const FVector &Location, const FGameplayTag &Channel) {
    if (!Channel.IsValid()) {
        return 0.0f;
    }
    const FMythicPressureCellState *State = Cells.Find(FMythicPressureKey(CellOf(Location), Channel));
    if (!State) {
        return 0.0f;
    }
    return FMythicRegionalPressureRules::ValueAtTime(State->Value, State->LastUpdateTime, Now(), Config.DecayPerSecond);
}


void UMythicRegionalPressureSubsystem::NotifyHuntingKillNear(const FVector &Location) {
    if (!IsAuthority()) {
        return;
    }
    if (FMythicPressureCellState *Habituation = HabituationByCell.Find(CellOf(Location))) {
        Habituation->Value = 0.0f;
        Habituation->LastUpdateTime = Now();
    }
}


void UMythicRegionalPressureSubsystem::ServerRegisterHarvest(const FVector &Location, float Amount) {
    const float Push = Amount > 0.0f ? Amount : FMath::Max(0.0f, HarvestConfig.HarvestPressurePerGather);
    if (Push > 0.0f) {
        AddPressure(Location, TAG_Pressure_Harvest, Push);
    }
}

float UMythicRegionalPressureSubsystem::QueryHarvestYieldMultiplier(const FVector &Location) {
    if (!bHarvestPressureEnabled) {
        return 1.0f;
    }
    const float Pressure = QueryPressure(Location, TAG_Pressure_Harvest);
    return FMythicHarvestPressureRules::DepletionYieldMultiplier(Pressure, HarvestConfig);
}

float UMythicRegionalPressureSubsystem::ScaledHarvestRespawnDelay(const FVector &Location, float BaseDelay) {
    if (BaseDelay <= 0.0f) {
        return BaseDelay;
    }
    if (!bHarvestPressureEnabled) {
        return BaseDelay;
    }
    const float Pressure = QueryPressure(Location, TAG_Pressure_Harvest);
    return BaseDelay * FMythicHarvestPressureRules::RespawnDelayMultiplier(Pressure, HarvestConfig);
}

bool UMythicRegionalPressureSubsystem::IsHarvestRespawnGated(const FVector &Location) {
    if (!bHarvestPressureEnabled) {
        return false;
    }
    const float Pressure = QueryPressure(Location, TAG_Pressure_Harvest);
    return FMythicHarvestPressureRules::IsRespawnGated(Pressure, HarvestConfig.RespawnGateThreshold);
}

EMythicYieldQuality UMythicRegionalPressureSubsystem::DepleteHarvestQuality(const FVector &Location, EMythicYieldQuality RolledTier) {
    if (!bHarvestPressureEnabled) {
        return RolledTier;
    }
    const float Pressure = QueryPressure(Location, TAG_Pressure_Harvest);
    const int32 DropSteps = FMythicHarvestPressureRules::QualityTierDropSteps(Pressure, HarvestConfig.PressurePerQualityTierDrop);
    return FMythicYieldQuality::DepleteTier(RolledTier, DropSteps, EMythicYieldQuality::Common);
}

void UMythicRegionalPressureSubsystem::HandleCheck() {
    if (!IsAuthority()) {
        return;
    }
    const double CurrentTime = Now();

    struct FCluster {
        FVector Sum = FVector::ZeroVector;
        int32 Count = 0;
    };
    TMap<FMythicCellCoord, FCluster> FarmClusters;

    const auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (const auto* Farms = Living ? Living->GetFarms() : nullptr) {
        Farms->VisitRipe([&](const FVector& Place) {
            FCluster& Cluster = FarmClusters.FindOrAdd(CellOf(Place));
            Cluster.Sum += Place;
            ++Cluster.Count;
        });
    }
    // Raiders turn back when the crops they came for are gone.
    PendingRaids.RemoveAll([&FarmClusters](const FPendingFarmRaid& Raid) { return !FarmClusters.Contains(Raid.Cell); });

    ProcessDueRaids(CurrentTime);

    if (UMythicDirectorSettings::Get().bEnableFarmRaids) {
        for (const TPair<FMythicCellCoord, FCluster> &Pair : FarmClusters) {
            EvaluateFarmCell(Pair.Key, Pair.Value.Sum / FMath::Max(1, Pair.Value.Count), CurrentTime);
        }
    }

    for (auto It = Cells.CreateIterator(); It; ++It) {
        if (FMythicRegionalPressureRules::ValueAtTime(It->Value.Value, It->Value.LastUpdateTime, CurrentTime, Config.DecayPerSecond) <= 0.0f) {
            It.RemoveCurrent();
        }
    }
}


void UMythicRegionalPressureSubsystem::EvaluateFarmCell(const FMythicCellCoord &Cell, const FVector &Center, double CurrentTime) {
    const auto &RaidPolicy = UMythicDirectorSettings::Get().FarmRaids;
    for (const FPendingFarmRaid &Pending : PendingRaids) {
        if (Pending.Cell == Cell) {
            return;
        }
    }
    if (const double *Last = LastRaidTimeByCell.Find(Cell)) {
        if (CurrentTime - *Last < RaidPolicy.PerCellCooldownSeconds) {
            return;
        }
    }

    FMythicPressureCellState *State = Cells.Find(FMythicPressureKey(Cell, TAG_Pressure_Farm));
    if (!State) {
        return;
    }
    const float Value = FMythicRegionalPressureRules::Resolve(*State, CurrentTime, Config.DecayPerSecond);
    if (Value < RaidPolicy.FarmRaidThreshold || RaidPolicy.FarmRaidThreshold <= 0.0f) {
        return;
    }

    const float RawDeterrence = UMythicInfluenceSubsystem::Read(*GetWorld())->TotalOnMap(TAG_Influence_Deterrence, Center);
    FMythicPressureCellState &Habituation = HabituationByCell.FindOrAdd(Cell);
    const float Deposits = FMythicFarmingRules::HabituationAtTime(Habituation.Value, Habituation.LastUpdateTime, CurrentTime,
                                                                  FarmingConfig.HabituationDecayPerSecond);
    const float EffectiveDeterrence = FMythicFarmingRules::DeterrenceEffectiveness(RawDeterrence, Deposits,
                                                                                   FarmingConfig.HabituationEffectFactor);
    const float EffectiveThreshold = FMythicRegionalPressureRules::EffectiveRaidThreshold(
        RaidPolicy.FarmRaidThreshold, EffectiveDeterrence, RaidPolicy.DeterrenceThresholdFactor);

    if (Value < EffectiveThreshold) {
        Habituation.Value = Deposits + FarmingConfig.HabituationPerDeterredCheck;
        Habituation.LastUpdateTime = CurrentTime;
        return;
    }

    if (IsPacingRestPhase()) {
        return;
    }
    if (!FMythicMassViewers::Read(*GetWorld()).NearestPawn(Center, RaidPolicy.PlayerNearRadius)) {
        return;
    }
    if (!RaidPolicy.RaidAssignment.IsValid()) {
        if (!bWarnedMissingRaidContent) {
            bWarnedMissingRaidContent = true;
            UE_LOG(Myth, Warning,
                   TEXT("Set FarmRaids.RaidAssignment in Mythic Director to enable farm raids."));
        }
        return;
    }

    SubmitFarmChronicle(Center, false);
    FPendingFarmRaid Pending;
    Pending.Cell = Cell;
    Pending.Center = Center;
    Pending.DueTime = CurrentTime + FMath::Max(0.0f, RaidPolicy.TelegraphDelaySeconds);
    Pending.PressureAtTelegraph = Value;
    PendingRaids.Add(Pending);
    UE_LOG(Myth, Log, TEXT("RegionalPressure: FARM RAID telegraphed at cell (%d,%d) (pressure %.1f, fires in %.0fs)"),
           Cell.X, Cell.Y, Value, RaidPolicy.TelegraphDelaySeconds);
}

void UMythicRegionalPressureSubsystem::ProcessDueRaids(double CurrentTime) {
    const auto &RaidPolicy = UMythicDirectorSettings::Get().FarmRaids;
    for (int32 i = PendingRaids.Num() - 1; i >= 0; --i) {
        const FPendingFarmRaid Pending = PendingRaids[i];
        if (Pending.DueTime > CurrentTime) {
            continue;
        }
        if (IsPacingRestPhase()) {
            continue;
        }
        if (FMythicMassViewers::Read(*GetWorld()).NearestPawn(Pending.Center, RaidPolicy.PlayerNearRadius)) {
            LastRaidTimeByCell.Add(Pending.Cell, CurrentTime);
            if (DispatchFarmRaid(Pending)) {
                SubmitFarmChronicle(Pending.Center, true);
            }
        }
        else {
            UE_LOG(Myth, Log, TEXT("RegionalPressure: pending farm raid dissolved (party left the fields)"));
        }
        PendingRaids.RemoveAt(i);
    }
}

bool UMythicRegionalPressureSubsystem::DispatchFarmRaid(const FPendingFarmRaid &Raid) {
    const auto &RaidPolicy = UMythicDirectorSettings::Get().FarmRaids;
    UWorld *World = GetWorld();
    auto* Director = World->GetSubsystem<UMythicEncounterDirector>();
    if (!Director || !RaidPolicy.RaidAssignment.IsValid()) {
        return false;
    }
    APawn *TargetPawn = FMythicMassViewers::Read(*GetWorld()).NearestPawn(Raid.Center, RaidPolicy.PlayerNearRadius);
    if (!TargetPawn) {
        return false;
    }

    const int32 PackCount = FMythicRegionalPressureRules::RaidPackCount(Raid.PressureAtTelegraph, RaidPolicy.FarmRaidThreshold,
                                                                        RaidPolicy.RaidBaseCount, RaidPolicy.RaidMaxCount);
    const int32 Spawned = Director->RequestEncounter({RaidPolicy.RaidAssignment, Raid.Center, RaidPolicy.MinSpawnDistance,
        RaidPolicy.MaxSpawnDistance, TargetPawn, PackCount}).Count;
    if (Spawned == 0) {
        return false;
    }

    const auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Farms = Living ? Living->GetFarms() : nullptr;
    const int32 Trampled = Farms ? Farms->Trample(RaidPolicy.StageRegressionPerRaid,
        [&](const FVector& Place) { return CellOf(Place) == Raid.Cell; }) : 0;

    if (FMythicPressureCellState *State = Cells.Find(FMythicPressureKey(Raid.Cell, TAG_Pressure_Farm))) {
        State->Value = 0.0f;
        State->LastUpdateTime = Now();
    }

    UE_LOG(Myth, Log, TEXT("RegionalPressure: farm raid — %d/%d raider(s) on the fields at %s, %d plot(s) trampled (stage regression only)"),
           Spawned, PackCount, *Raid.Center.ToCompactString(), Trampled);
    return true;
}

void UMythicRegionalPressureSubsystem::SubmitFarmChronicle(const FVector &NearLocation, bool bDispatched) const {
    const UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }
    FMythicCellCoord Cell;
    if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
        Cell = Grid->WorldToCell(NearLocation);
    }
    FMythicWorldEvent Event;
    Event.EventTag = bDispatched ? TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED : TAG_LIVINGWORLD_EVENT_SCHEME_DISCOVERED;
    Event.Cell = Cell;
    Event.Significance = bDispatched ? 0.7f : 0.55f;
    Event.CategoryFlags = EMythicEventCategory::Scheme;
    LWS->SubmitWorldEvent(Event);
}


bool UMythicRegionalPressureSubsystem::IsPacingRestPhase() const {
    if (const UWorld *World = GetWorld()) {
        if (const UMythicPacingDirectorSubsystem *Pacing = World->GetSubsystem<UMythicPacingDirectorSubsystem>()) {
            return Pacing->GetPhase() == EMythicDirectorPhase::Rest;
        }
    }
    return false;
}
