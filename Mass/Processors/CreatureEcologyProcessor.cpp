
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Creatures/CreatureAggressionTypes.h"
#include "Engine/World.h"

namespace {
uint32 MakeHerdKey(const FMythicCreatureFragment &Creature) {
    return (static_cast<uint32>(Creature.SpeciesId) << 16) | Creature.PackId;
}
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

float UMythicCreatureEcologyProcessor::InitialHunger(const FMythicEntityId &Entity) {
    const float Fraction = static_cast<float>(GetTypeHash(Entity) & 1023u) / 1023.0f;
    return FMath::Lerp(.43f, .73f, Fraction);
}

void UMythicCreatureEcologyProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureEcology_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    UGameInstance *GI = World->GetGameInstance();
    if (!GI) {
        return;
    }

    UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicLivingWorldSettings *Settings = LWS->GetSettings();
    if (!Settings) {
        return;
    }

    TimeSinceLastTick += Context.GetDeltaTimeSeconds();
    if (TimeSinceLastTick < Settings->CreatureEcologyIntervalSeconds) {
        return;
    }
    const float HungerGain = TimeSinceLastTick * HungerPerSecond;
    const float HerdThreatDecay = TimeSinceLastTick / FMath::Max(1.0f, Settings->HerdThreatRecoverySeconds);
    TimeSinceLastTick = 0.0f;

    const FMythicCreatureAggressionMatrix &AggressionMatrix = LWS->GetCreatureAggressionMatrix();
    const float PackRadiusSq = FMath::Square(Settings->PackPressureShareRadius);
    const float TerritorialBoost = Settings->TerritorialAggressionBoost;
    int32 ContagionBudget = Settings->MaxHerdContagionPerTick;

    TMap<FMythicCellCoord, TArray<uint8, TInlineAllocator<8>>> CellSpecies;
    if (!AggressionMatrix.IsEmpty()) {
        CreatureQuery.ForEachEntityChunk(Context, [&CellSpecies](FMassExecutionContext &ChunkContext) {
            const int32 NumEntities = ChunkContext.GetNumEntities();
            const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
            const auto CreatureView = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
            for (int32 i = 0; i < NumEntities; ++i) {
                CellSpecies.FindOrAdd(IdentityView[i].Cell).AddUnique(CreatureView[i].SpeciesId);
            }
        });
    }


    CreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        auto CreatureView = ChunkContext.GetMutableFragmentView<FMythicCreatureFragment>();

        for (int32 i = 0; i < NumEntities; ++i) {
            FMythicCreatureFragment &Creature = CreatureView[i];
            if (AggressionMatrix.Hunts(Creature.SpeciesId)) {
                if (Creature.Hunger < 0.0f) {
                    Creature.Hunger = InitialHunger(IdentityView[i].EntityId);
                }
                Creature.Hunger = FMath::Min(1.0f, Creature.Hunger + HungerGain);
            }
            const FMythicCellCoord &Cell = IdentityView[i].Cell;
            Creature.CurrentAggression = Creature.IsDomestic() ? 0.0f
                : ComputeTerritorialAggression(Creature.BaseAggression, IsNearDen(Creature, Cell), TerritorialBoost);
            Creature.EcologicalPressure = 0.0f;
            Creature.HerdThreat = FMath::Max(0.0f, Creature.HerdThreat - HerdThreatDecay);

            if (const auto *Here = CellSpecies.Find(Cell)) {
                for (const uint8 OtherSpecies : *Here) {
                    if (OtherSpecies == Creature.SpeciesId) {
                        continue;
                    }
                    const FMythicCreatureInteraction Interaction = AggressionMatrix.Get(Creature.SpeciesId, OtherSpecies);
                    Creature.EcologicalPressure = FMath::Max(Creature.EcologicalPressure, Interaction.Threat);
                    if (!Creature.IsDomestic()) {
                        Creature.CurrentAggression = FMath::Max(Creature.CurrentAggression, Interaction.Competition);
                    }
                }
            }
        }
    });


    if (ContagionBudget <= 0) {
        return;
    }
    struct FThreatByCell {
        FMythicCellCoord Cell;
        float Threat = 0.0f;
    };
    TMap<uint32, TArray<FThreatByCell, TInlineAllocator<4>>> HerdThreats;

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
            auto &Sources = HerdThreats.FindOrAdd(MakeHerdKey(Creature));
            if (FThreatByCell *Source = Sources.FindByPredicate([Cell](const FThreatByCell &Entry) { return Entry.Cell == Cell; })) {
                Source->Threat = FMath::Max(Source->Threat, Threat);
            } else {
                Sources.Add({Cell, Threat});
            }
        }
    });

    if (HerdThreats.IsEmpty()) {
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

            const auto *Sources = HerdThreats.Find(MakeHerdKey(Creature));
            if (!Sources) {
                continue;
            }

            const FMythicCellCoord &Cell = IdentityView[i].Cell;
            float HighestLocalThreat = 0.0f;
            for (const FThreatByCell &Source : *Sources) {
                const int32 DistanceSq = FMath::Square(Cell.X - Source.Cell.X) + FMath::Square(Cell.Y - Source.Cell.Y);
                if (static_cast<float>(DistanceSq) <= PackRadiusSq) {
                    HighestLocalThreat = FMath::Max(HighestLocalThreat, Source.Threat);
                }
            }

            constexpr float SharedFraction = 0.5f;
            const float SharedThreat = HighestLocalThreat * SharedFraction;
            if (SharedThreat > FMath::Max(Creature.EcologicalPressure, Creature.HerdThreat)) {
                Creature.HerdThreat = SharedThreat;
                --ContagionBudget;
            }
        }
    });
}
