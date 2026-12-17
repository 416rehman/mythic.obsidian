
#include "Mass/Processors/MythicNpcEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Engine/World.h"

void FMythicNpcCellPressure::Reset() {
    Heads.Reset();
    Entries.Reset();
}

void FMythicNpcCellPressure::Add(const FMythicCellCoord &Cell, FMythicKindId Kind, const FMythicKindRelations &Relations) {
    if (!Kind.IsValid()) return;
    int32 &Head = Heads.FindOrAdd(Cell, INDEX_NONE);
    for (int32 Index = Head; Index != INDEX_NONE; Index = Entries[Index].Next) {
        if (Entries[Index].Kind == Kind) return;
    }
    // Every member of a kind in one cell faces the same rivals. Score each directed pair once.
    FEntry Incoming{Kind, Head};
    for (int32 Index = Head; Index != INDEX_NONE; Index = Entries[Index].Next) {
        FEntry &Other = Entries[Index];
        const auto Toward = Relations.Get(Kind, Other.Kind);
        const auto From = Relations.Get(Other.Kind, Kind);
        Incoming.Threat = FMath::Max(Incoming.Threat, Toward.Threat);
        Incoming.Competition = FMath::Max(Incoming.Competition, Toward.Competition);
        Other.Threat = FMath::Max(Other.Threat, From.Threat);
        Other.Competition = FMath::Max(Other.Competition, From.Competition);
    }
    Head = Entries.Add(Incoming);
}

const FMythicNpcCellPressure::FEntry *FMythicNpcCellPressure::Find(const FMythicCellCoord &Cell, FMythicKindId Kind) const {
    const int32 *Head = Heads.Find(Cell);
    if (!Head) return nullptr;
    for (int32 Index = *Head; Index != INDEX_NONE; Index = Entries[Index].Next) {
        if (Entries[Index].Kind == Kind) return &Entries[Index];
    }
    return nullptr;
}

UMythicNpcEcologyProcessor::UMythicNpcEcologyProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = false;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());

    HabitatQuery.RegisterWithProcessor(*this);
    HydratedHabitatQuery.RegisterWithProcessor(*this);
}

void UMythicNpcEcologyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    HabitatQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HabitatQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    HabitatQuery.AddRequirement<FMythicHabitatFragment>(EMassFragmentAccess::ReadWrite);

    HydratedHabitatQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HydratedHabitatQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    HydratedHabitatQuery.AddRequirement<FMythicHabitatFragment>(EMassFragmentAccess::ReadWrite);
    HydratedHabitatQuery.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
}

float UMythicNpcEcologyProcessor::ComputeTerritorialAggression(float BaseAggression, bool bNearDen, float TerritorialBoost) {
    return bNearDen ? FMath::Min(1.0f, BaseAggression + TerritorialBoost) : BaseAggression;
}

bool UMythicNpcEcologyProcessor::IsNearDen(const FMythicHabitatFragment &Habitat, const FMythicCellCoord &Cell) {
    return FMath::Abs(Cell.X - Habitat.DenCell.X) + FMath::Abs(Cell.Y - Habitat.DenCell.Y) <= Habitat.TerritorialRadius;
}

void UMythicNpcEcologyProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcEcology_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    float Elapsed = 0.0f;
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->NpcEcologyCadenceId, LastRunTime, nullptr, &Elapsed)) {
        return;
    }
    const FMythicNpcEcologyConfig &Ecology = UMythicPopulationSettings::Get().Ecology;
    const float HerdThreatDecay = Elapsed / FMath::Max(1.0f, Ecology.HerdThreatRecoverySeconds);

    const auto &Relations = LWS->GetKindRelations();
    const float PackRadiusSq = FMath::Square(Ecology.PackPressureShareRadius);
    const float TerritorialBoost = Ecology.TerritorialAggressionBoost;

    Pressure.Reset();
    HabitatQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        const auto Profiles = ChunkContext.GetFragmentView<FMythicHabitatFragment>();
        for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index) {
            Pressure.Add(Identities[Index].Cell, Profiles[Index].KindId, Relations);
        }
    });

    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcEcology_EvaluateParallel);
        HabitatQuery.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
            const int32 NumEntities = ChunkContext.GetNumEntities();
            const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
            auto Habitats = ChunkContext.GetMutableFragmentView<FMythicHabitatFragment>();

            for (int32 i = 0; i < NumEntities; ++i) {
                FMythicHabitatFragment &Habitat = Habitats[i];
                const FMythicCellCoord &Cell = IdentityView[i].Cell;
                Habitat.CurrentAggression = Habitat.IsDomestic() ? 0.0f
                    : ComputeTerritorialAggression(Habitat.BaseAggression, IsNearDen(Habitat, Cell), TerritorialBoost);
                Habitat.EcologicalPressure = 0.0f;
                Habitat.HerdThreat = FMath::Max(0.0f, Habitat.HerdThreat - HerdThreatDecay);

                const auto Kind = Habitat.KindId;
                if (const auto *Here = Pressure.Find(Cell, Kind)) {
                    Habitat.EcologicalPressure = Here->Threat;
                    if (!Habitat.IsDomestic()) {
                        Habitat.CurrentAggression = FMath::Max(Habitat.CurrentAggression, Here->Competition);
                    }
                }
            }
        });
    }

    const float AlarmShare = UMythicDecisionSettings::Get().GroupAlarmShare;
    if (AlarmShare <= 0.f) return;
    GroupHeads.Reset();
    Threats.Reset();

    HydratedHabitatQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto Habitats = ChunkContext.GetFragmentView<FMythicHabitatFragment>();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();

        for (int32 i = 0; i < NumEntities; ++i) {
            const FMythicHabitatFragment &Habitat = Habitats[i];
            const float Threat = Habitat.EncounterPressure();
            if (Habitat.PackId == 0 || Threat <= 0.0f) {
                continue;
            }

            const FMythicCellCoord Cell = IdentityView[i].Cell;
            int32 &Head = GroupHeads.FindOrAdd(Habitat.PackId, INDEX_NONE);
            int32 Source = Head;
            while (Source != INDEX_NONE && Threats[Source].Cell != Cell) Source = Threats[Source].Next;
            if (Source == INDEX_NONE) {
                Head = Threats.Add({Cell, Threat, Head});
            } else {
                Threats[Source].Threat = FMath::Max(Threats[Source].Threat, Threat);
            }
        }
    });

    if (Threats.IsEmpty()) {
        return;
    }
    HydratedHabitatQuery.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto Habitats = ChunkContext.GetMutableFragmentView<FMythicHabitatFragment>();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();

        for (int32 i = 0; i < NumEntities; ++i) {
            FMythicHabitatFragment &Habitat = Habitats[i];
            if (Habitat.PackId == 0) {
                continue;
            }

            const int32 *Sources = GroupHeads.Find(Habitat.PackId);
            if (!Sources) {
                continue;
            }

            const FMythicCellCoord &Cell = IdentityView[i].Cell;
            float HighestLocalThreat = 0.0f;
            for (int32 Index = *Sources; Index != INDEX_NONE; Index = Threats[Index].Next) {
                const FThreatByCell &Source = Threats[Index];
                const int32 DistanceSq = FMath::Square(Cell.X - Source.Cell.X) + FMath::Square(Cell.Y - Source.Cell.Y);
                if (static_cast<float>(DistanceSq) <= PackRadiusSq) {
                    HighestLocalThreat = FMath::Max(HighestLocalThreat, Source.Threat);
                }
            }

            const auto Kind = Habitat.KindId;
            const float SharedThreat = HighestLocalThreat * AlarmShare * Relations.Get(Kind, Kind).Affinity;
            if (SharedThreat > Habitat.EncounterPressure()) {
                Habitat.HerdThreat = SharedThreat;
            }
        }
    });
}
