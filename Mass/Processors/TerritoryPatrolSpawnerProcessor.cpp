
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

UMythicTerritoryPatrolSpawnerProcessor::UMythicTerritoryPatrolSpawnerProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());
}

void UMythicTerritoryPatrolSpawnerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
}

bool UMythicTerritoryPatrolSpawnerProcessor::IsTravelerCell(int32 FactionIndex, const FMythicCellCoord& Cell, float Chance) {
    constexpr int32 TravelerChanceSalt = 0x54726176;
    const uint32 Seed = FMythicNPCGenerator::GenerateNameHash(FactionIndex, Cell, TravelerChanceSalt);
    return static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f < Chance;
}

void UMythicTerritoryPatrolSpawnerProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryPatrolSpawner_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->TerritoryPatrolSpawnerCadenceId, LastRunTime)) {
        return;
    }

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
    if (!Grid || !FactionDB) {
        return;
    }
    const UMythicFactionDatabase::FReadScope Factions(*FactionDB);

    const auto PlayerCells = FMythicMassViewers::Read(*World).Cells(*Grid);
    if (PlayerCells.IsEmpty()) {
        return;
    }

    const UMythicPopulationCensusSubsystem *Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();

    const auto &Pop = UMythicPopulationSettings::Get();
    const auto &Patrol = Pop.Patrol;
    const float SpawnRadius = Patrol.TerritoryPatrolSpawnRadius;
    const float SpawnRadiusSq = FMath::Square(SpawnRadius);
    const int32 SpawnRadiusCells = FMath::CeilToInt(SpawnRadius);
    int32 SpawnBudget = Patrol.MaxPatrolSpawnsPerTick;
    if (SpawnBudget <= 0) return;

    MythicPedFactory::FRoleBatch Draw;
    TArray<FMythicHumanoidPedData> SoldierSpawnData;
    TArray<FMythicHumanoidPedData> TravelerSpawnData;
    SoldierSpawnData.Reserve(SpawnBudget);

    TSet<FMythicCellCoord> ConsideredCells;
    for (const FMythicCellCoord &PlayerCell : PlayerCells) {
        for (int32 DY = -SpawnRadiusCells; DY <= SpawnRadiusCells && SpawnBudget > 0; ++DY) {
            for (int32 DX = -SpawnRadiusCells; DX <= SpawnRadiusCells && SpawnBudget > 0; ++DX) {
                if ((DX * DX + DY * DY) > SpawnRadiusSq) {
                    continue;
                }

                const FMythicCellCoord CandidateCell(PlayerCell.X + DX, PlayerCell.Y + DY);
                if (!Grid->IsValidCoord(CandidateCell)) {
                    continue;
                }

                if (ConsideredCells.Contains(CandidateCell)) {
                    continue;
                }
                ConsideredCells.Add(CandidateCell);

                const FMythicTerritoryCell TC = Grid->GetCell(CandidateCell);

                if (!TC.DominantFaction.IsValid() || TC.bPlayerOwned) {
                    continue;
                }

                if (LWS->IsSettlementCell(CandidateCell)) {
                    continue;
                }
                const auto *Governor = Factions.Find(TC.DominantFaction);
                if (!Governor) {
                    continue;
                }
                const auto &FactionData = *Governor;
                if (!FactionData.bAlive || FactionData.Status != EMythicFactionStatus::Active) {
                    continue;
                }

                const EMythicBiome Biome = Grid->GetBiomeAtCell(CandidateCell);
                const float BiomeMod = BiomeGarrisonModifier(Biome);

                const int32 BaseSoldierTarget = ComputeTerritoryPatrolDensity(
                    FactionData.MilitaryStrength, TC.Influence,
                    Patrol.MaxSoldiersPerControlledCell, Pop.Spawner.MaxEntitiesPerCell);

                int32 SoldierTarget = FMath::CeilToInt(static_cast<float>(BaseSoldierTarget) * BiomeMod);
                SoldierTarget = FMath::Clamp(SoldierTarget, 0, FMath::Min(Patrol.MaxSoldiersPerControlledCell, Pop.Spawner.MaxEntitiesPerCell));

                SoldierTarget = ApplyContestedBorderBoost(
                    SoldierTarget, Grid->IsContestedBorder(CandidateCell), Patrol.ContestedBorderSoldierMultiplier,
                    Patrol.MaxSoldiersPerControlledCell, Pop.Spawner.MaxEntitiesPerCell);

                int32 CellCount = Census ? Census->GetNpcCountAtCell(CandidateCell) : 0;
                const auto Prepare = [&](EMythicPedPurpose Purpose, FGameplayTag Role, int32 Count,
                                         TArray<FMythicHumanoidPedData> &Rows) {
                    if (Count <= 0) return;
                    FMythicPedSpawnRequest Request;
                    Request.Purpose = Purpose;
                    Request.SourceFaction = TC.DominantFaction;
                    Request.Cell = CandidateCell;
                    Request.Role = Role;
                    if (!MythicPedFactory::Resolve(*LWS, Request, Draw)) return;

                    for (int32 Index = 0; Index < Count; ++Index) {
                        FMythicHumanoidPedData Ped;
                        if (!MythicPedFactory::PrepareSpawn(*LWS, Request, Draw, Ped)) break;
                        Rows.Add(MoveTemp(Ped));
                        ++CellCount;
                        --SpawnBudget;
                    }
                };

                Prepare(EMythicPedPurpose::Patrol, Patrol.SoldierRoleTag,
                        FMath::Min(SoldierTarget - CellCount, SpawnBudget), SoldierSpawnData);
                if (SpawnBudget > 0 && CellCount < Pop.Spawner.MaxEntitiesPerCell
                    && IsTravelerCell(TC.DominantFaction.Index, CandidateCell, Patrol.TravelerSpawnChancePerCell)) {
                    Prepare(EMythicPedPurpose::Passerby, Patrol.TravelerRoleTag, 1, TravelerSpawnData);
                }
            }
        }
    }

    if (SoldierSpawnData.IsEmpty() && TravelerSpawnData.IsEmpty()) {
        return;
    }
    Context.Defer().PushCommand<FMassDeferredCreateCommand>(
        [Soldiers = MoveTemp(SoldierSpawnData), Passersby = MoveTemp(TravelerSpawnData), LWS](FMassEntityManager &Manager) {
            const auto Spawn = [&Manager, LWS](EMythicNpcTemplate Template, TConstArrayView<FMythicHumanoidPedData> Rows) {
                const auto Spawned = MythicPedFactory::CreateEntities(Manager, Template, Rows.Num(),
                    [&](TConstArrayView<FMassEntityHandle> Entities) {
                        for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                            Rows[Index].Initialize(Manager, Entities[Index]);
                        }
                    });
                if (Spawned.IsEmpty()) {
                    for (const auto &Ped : Rows) LWS->TryRetireEntityIdentity(Ped.Identity.GetEntityId());
                }
            };
            if (!Soldiers.IsEmpty()) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryPatrolSpawner_DeferredSoldiers);
                Spawn(EMythicNpcTemplate::Patrol, Soldiers);
            }
            if (!Passersby.IsEmpty()) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryPatrolSpawner_DeferredTravelers);
                Spawn(EMythicNpcTemplate::Passerby, Passersby);
            }
        });
}

int32 UMythicTerritoryPatrolSpawnerProcessor::ComputeTerritoryPatrolDensity(
    float MilitaryStrength, float Influence, int32 MaxSoldiersPerControlledCell, int32 MaxEntitiesPerCell) {
    if (MaxSoldiersPerControlledCell <= 0) {
        return 0;
    }

    const float StrengthFactor = FMath::Clamp(MilitaryStrength, 0.0f, 1.0f);
    const float InfluenceFactor = FMath::Clamp(Influence, 0.0f, 1.0f);
    const float Scaled = static_cast<float>(MaxSoldiersPerControlledCell) * StrengthFactor * InfluenceFactor;

    int32 Target = FMath::CeilToInt(Scaled);

    Target = FMath::Min(Target, MaxSoldiersPerControlledCell);
    Target = FMath::Min(Target, MaxEntitiesPerCell);
    return FMath::Max(Target, 0);
}

float UMythicTerritoryPatrolSpawnerProcessor::BiomeGarrisonModifier(EMythicBiome Biome) {
    switch (Biome) {
    case EMythicBiome::Plains:
        return 1.0f;
    case EMythicBiome::Mountain:
        return 1.0f;
    case EMythicBiome::Forest:
        return 0.75f;
    case EMythicBiome::Wetland:
        return 0.75f;
    case EMythicBiome::Wasteland:
        return 0.5f;
    case EMythicBiome::Desert:
        return 0.5f;
    default:
        return 1.0f;
    }
}

int32 UMythicTerritoryPatrolSpawnerProcessor::ApplyContestedBorderBoost(
    int32 BaseSoldierTarget, bool bContested, float ContestedMultiplier,
    int32 MaxSoldiersPerControlledCell, int32 MaxEntitiesPerCell) {
    if (!bContested) {
        return BaseSoldierTarget;
    }

    const float Mult = FMath::Max(ContestedMultiplier, 1.0f);
    const int32 Boosted = FMath::CeilToInt(static_cast<float>(BaseSoldierTarget) * Mult);

    const int32 Ceiling = FMath::Min(MaxSoldiersPerControlledCell, MaxEntitiesPerCell);
    return FMath::Max(0, FMath::Min(Boosted, Ceiling));
}
