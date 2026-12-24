#include "MythicCorpseHazardSubsystem.h"

#include "World/Death/MythicCorpses.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"

#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythCorpseHazard, Log, All);

struct UMythicCorpseHazardSubsystem::FExposureBatch {
    struct FEmitter {
        FVector Location;
        float Severity;
    };

    TArray<FEmitter> Emitters;
    TArray<FMythicCombatQueryHit> Hits;
    TSet<FMythicEntityId> Seen;
    TSet<TWeakObjectPtr<AActor>> SeenActors;

    bool First(const FMythicCombatQueryHit &Hit) {
        bool bSeen;
        if (Hit.EntityId.IsValid()) Seen.Add(Hit.EntityId, &bSeen);
        else if (Hit.Actor.IsValid()) SeenActors.Add(Hit.Actor, &bSeen);
        else return false;
        return !bSeen;
    }
};

void UMythicCorpseHazardSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Collection.InitializeDependency<UMythicClockSubsystem>();
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    Config = Settings->CorpseHazards;
    CadenceId = Settings->CorpseHazardCadenceId;
    const auto *Time = GetDefault<UMythicClockSettings>();
    const int32 Index = Time->FindCadence(CadenceId);
    if (!Time->Cadences.IsValidIndex(Index) || Time->Cadences[Index].IntervalSeconds <= 0.
        || !FMath::IsFinite(Config.DiseaseDurationIntervals) || Config.DiseaseDurationIntervals <= 0.f
        || !Settings->DiseaseStatus.IsValid()) {
        UE_LOG(LogMythCorpseHazard, Error, TEXT("World Simulation requires a disease status, cadence and duration."));
        return;
    }
    DiseaseDurationSeconds = static_cast<float>(Time->Cadences[Index].IntervalSeconds * Config.DiseaseDurationIntervals);
}

void UMythicCorpseHazardSubsystem::Watch() {
    if (HazardCadence || DiseaseDurationSeconds <= 0.f || Config.DiseaseRadius <= 0.f || Config.DiseaseSeverityPerStage <= 0.f) return;
    if (!Disease) {
        const auto *Game = GetWorld()->GetGameInstance();
        const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
        Disease = Registry ? Registry->FindStatus(GetDefault<UMythicWorldSimulationSettings>()->DiseaseStatus) : nullptr;
        if (!ensure(Disease && Disease->bWorldExposure)) Disease = nullptr;
    }
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Disease || !Clock) return;
    HazardCadence = Clock->RegisterCadence(CadenceId, TOptional<uint32>{}, FSimpleDelegate::CreateUObject(this, &ThisClass::TickHazards));
}

void UMythicCorpseHazardSubsystem::Rest() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), HazardCadence);
}

void UMythicCorpseHazardSubsystem::Deinitialize() {
    Rest();
    Super::Deinitialize();
}

void UMythicCorpseHazardSubsystem::TickHazards() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpseHazards);
    auto &World = *GetWorld();
    const auto *Bodies = UMythicCorpses::Find(&World);
    if (!Bodies || Bodies->GetRecords().IsEmpty()) {
        Rest();
        return;
    }
    if (!Exposure) Exposure = MakePimpl<FExposureBatch>();
    auto &Batch = *Exposure;
    Batch.Emitters.Reset();
    for (const auto &[Id, Record] : Bodies->GetRecords()) {
        const float Level = FMythicCorpseHazardRules::DiseaseSeverity(static_cast<int32>(Bodies->GetStage(Record)), Config);
        if (Level > 0.f) Batch.Emitters.Add({Record.GetLocation(), Level});
    }
    if (Batch.Emitters.IsEmpty()) return;

    // Overlapping fields refresh one status at the strongest severity.
    Batch.Emitters.Sort([](const auto &A, const auto &B) { return A.Severity > B.Severity; });
    Batch.Seen.Reset();
    Batch.SeenActors.Reset();
    FMythicCombatQueryFilter Filter;
    Filter.bRequireAbilityTarget = true;
    for (const auto &Emitter : Batch.Emitters) {
        FMythicCombatQueryResolver::QuerySphere(World, Emitter.Location, Config.DiseaseRadius, Filter, Batch.Hits);
        for (const auto &Hit : Batch.Hits) {
            if (Batch.First(Hit)) UMythicStatusRegistry::ApplyWorldExposure(World, Hit, Disease, Emitter.Severity, DiseaseDurationSeconds);
        }
    }
}

float UMythicCorpseHazardSubsystem::GetSanitationPenaltyForLocation(const FVector &SettlementLocation) const {
    if (Config.SanitationRadius <= 0.f || Config.SanitationPerFreshCorpse <= 0.f) {
        return 0.f;
    }
    const double RadiusSq = FMath::Square(static_cast<double>(Config.SanitationRadius));
    float Total = 0.0f;
    const auto *Bodies = UMythicCorpses::Find(GetWorld());
    if (!Bodies) return 0.f;
    for (const auto &[Id, Record] : Bodies->GetRecords()) {
        const double DistSq = FVector::DistSquared(Record.GetLocation(), SettlementLocation);
        if (DistSq >= RadiusSq) continue;
        Total += FMythicCorpseHazardRules::SanitationPenalty(static_cast<int32>(Bodies->GetStage(Record)),
            static_cast<float>(FMath::Sqrt(DistSq)), Config);
    }
    return Total;
}

void UMythicCorpseHazardSubsystem::CollectCarrion(const UMythicTerritoryGrid &Grid, TMap<FMythicCellCoord, float> &Out) const {
    Out.Reset();
    const double Radius = Grid.GetCellSize();
    const FVector Extent(Radius, Radius, 0.);
    const auto *Bodies = UMythicCorpses::Find(GetWorld());
    if (!Bodies) return;
    for (const auto &[Id, Record] : Bodies->GetRecords()) {
        const float Value = FMythicCorpseHazardRules::CarrionAttractiveness(static_cast<int32>(Bodies->GetStage(Record)), Config);
        if (Value <= 0.f) continue;

        // Territory records have no elevation. Distance to sea level must not hide a kill on a slope.
        const FVector At = Record.GetLocation();
        const auto First = Grid.WorldToCell(At - Extent);
        const auto Last = Grid.WorldToCell(At + Extent);
        for (int32 Y = First.Y; Y <= Last.Y; ++Y) {
            for (int32 X = First.X; X <= Last.X; ++X) {
                const FMythicCellCoord Cell(X, Y);
                if (FVector::DistSquaredXY(At, Grid.CellToWorld(Cell)) <= FMath::Square(Radius)) {
                    Out.FindOrAdd(Cell) += Value;
                }
            }
        }
    }
}
