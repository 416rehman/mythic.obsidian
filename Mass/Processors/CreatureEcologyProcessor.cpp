
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Engine/World.h"

namespace {
uint32 MakeHerdKey(const FMythicCreatureFragment &Creature) {
    return (static_cast<uint32>(Creature.SpeciesId) << 16) | Creature.PackId;
}
}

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

UMythicCreatureEcologyProcessor::UMythicCreatureEcologyProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = false;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());

    CreatureQuery.RegisterWithProcessor(*this);
    HydratedCreatureQuery.RegisterWithProcessor(*this);
}

void UMythicCreatureEcologyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    CreatureQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    CreatureQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    CreatureQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadWrite);
    CreatureQuery.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);

    HydratedCreatureQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HydratedCreatureQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    HydratedCreatureQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadWrite);
    HydratedCreatureQuery.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
    HydratedCreatureQuery.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
}

float UMythicCreatureEcologyProcessor::ComputeTerritorialAggression(float BaseAggression, bool bNearDen, float TerritorialBoost) {
    return bNearDen ? FMath::Min(1.0f, BaseAggression + TerritorialBoost) : BaseAggression;
}

bool UMythicCreatureEcologyProcessor::IsNearDen(const FMythicCreatureFragment &Creature, const FMythicCellCoord &Cell) {
    return FMath::Abs(Cell.X - Creature.DenCell.X) + FMath::Abs(Cell.Y - Creature.DenCell.Y) <= Creature.TerritorialRadius;
}

void UMythicCreatureEcologyProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureEcology_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicLivingWorldSettings *Settings = LWS->GetSettings();
    if (!Settings) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    float Elapsed = 0.0f;
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->CreatureEcologyCadenceId, LastRunTime, nullptr, &Elapsed)) {
        return;
    }
    const float HerdThreatDecay = Elapsed / FMath::Max(1.0f, Settings->HerdThreatRecoverySeconds);

    const auto &Relations = LWS->GetKindRelations();
    const float PackRadiusSq = FMath::Square(Settings->PackPressureShareRadius);
    const float TerritorialBoost = Settings->TerritorialAggressionBoost;
    int32 ContagionBudget = Settings->MaxHerdContagionPerTick;

    Pressure.Reset();
    CreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        const auto Profiles = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
        for (int32 Index = 0; Index < ChunkContext.GetNumEntities(); ++Index) {
            Pressure.Add(Identities[Index].Cell, Relations.FromSource(Profiles[Index].SpeciesId), Relations);
        }
    });

    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureEcology_EvaluateParallel);
        CreatureQuery.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
            const int32 NumEntities = ChunkContext.GetNumEntities();
            const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
            auto CreatureView = ChunkContext.GetMutableFragmentView<FMythicCreatureFragment>();

            for (int32 i = 0; i < NumEntities; ++i) {
                FMythicCreatureFragment &Creature = CreatureView[i];
                const FMythicCellCoord &Cell = IdentityView[i].Cell;
                Creature.CurrentAggression = Creature.IsDomestic() ? 0.0f
                    : ComputeTerritorialAggression(Creature.BaseAggression, IsNearDen(Creature, Cell), TerritorialBoost);
                Creature.EcologicalPressure = 0.0f;
                Creature.HerdThreat = FMath::Max(0.0f, Creature.HerdThreat - HerdThreatDecay);

                const auto Kind = Relations.FromSource(Creature.SpeciesId);
                if (const auto *Here = Pressure.Find(Cell, Kind)) {
                    Creature.EcologicalPressure = Here->Threat;
                    if (!Creature.IsDomestic()) {
                        Creature.CurrentAggression = FMath::Max(Creature.CurrentAggression, Here->Competition);
                    }
                }
            }
        });
    }


    if (ContagionBudget <= 0) {
        return;
    }
    const float AlarmShare = GetDefault<UMythicDecisionSettings>()->GroupAlarmShare;
    GroupHeads.Reset();
    Threats.Reset();

    HydratedCreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto CreatureView = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();

        for (int32 i = 0; i < NumEntities; ++i) {
            const FMythicCreatureFragment &Creature = CreatureView[i];
            const float Threat = FMath::Max(Creature.EcologicalPressure, Creature.HerdThreat);
            if (Creature.PackId == 0 || Threat <= 0.0f) {
                continue;
            }

            const FMythicCellCoord Cell = IdentityView[i].Cell;
            int32 &Head = GroupHeads.FindOrAdd(MakeHerdKey(Creature), INDEX_NONE);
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
    HydratedCreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto CreatureView = ChunkContext.GetMutableFragmentView<FMythicCreatureFragment>();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();

        for (int32 i = 0; i < NumEntities && ContagionBudget > 0; ++i) {
            FMythicCreatureFragment &Creature = CreatureView[i];
            if (Creature.PackId == 0) {
                continue;
            }

            const int32 *Sources = GroupHeads.Find(MakeHerdKey(Creature));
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

            const auto Kind = Relations.FromSource(Creature.SpeciesId);
            const float SharedThreat = HighestLocalThreat * AlarmShare * Relations.Get(Kind, Kind).Affinity;
            if (SharedThreat > FMath::Max(Creature.EcologicalPressure, Creature.HerdThreat)) {
                Creature.HerdThreat = SharedThreat;
                --ContagionBudget;
            }
        }
    });
}
