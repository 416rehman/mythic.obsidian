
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
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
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
    if (!Census) return;
    const auto &Pop = UMythicPopulationSettings::Get();
    const auto &Patrol = Pop.Patrol;
    const float SpawnRadius = Patrol.TerritoryPatrolSpawnRadius;
    const float SpawnRadiusSq = FMath::Square(SpawnRadius);
    const int32 SpawnRadiusCells = FMath::CeilToInt(SpawnRadius);
    int32 SpawnBudget = Patrol.MaxPatrolSpawnsPerTick;
    if (SpawnBudget <= 0) return;

    MythicNpcSpawner::FSpawnPlan Draw;
    TArray<FMythicNpcSpawn> SoldierSpawnData;
    TArray<FMythicNpcSpawn> TravelerSpawnData;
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
                const int32 SoldierTarget = Patrol.Garrison(FactionData.MilitaryStrength, TC.Influence,
                    Biome, Grid->IsContestedBorder(CandidateCell));

                const auto Posted = Census->PatrolAt(CandidateCell, TC.DominantFaction);
                const auto Prepare = [&](EMythicNpcPurpose Purpose, FGameplayTag Role, int32 Count,
                                         TArray<FMythicNpcSpawn> &Rows) {
                    if (Count <= 0) return;
                    FMythicNpcSpawnRequest Request;
                    Request.Purpose = Purpose;
                    Request.SourceFaction = TC.DominantFaction;
                    Request.Cell = CandidateCell;
                    Request.Role = Role;
                    if (!MythicNpcSpawner::Resolve(*LWS, Request, Draw)) return;

                    for (int32 Index = 0; Index < Count; ++Index) {
                        FMythicNpcSpawn NpcRow;
                        if (!MythicNpcSpawner::PrepareSpawn(*LWS, Request, Draw, NpcRow)) break;
                        Rows.Add(MoveTemp(NpcRow));
                        --SpawnBudget;
                    }
                };

                Prepare(EMythicNpcPurpose::Patrol, Patrol.SoldierRoleTag,
                        FMath::Min(SoldierTarget - Posted.Soldiers, SpawnBudget), SoldierSpawnData);
                if (SpawnBudget > 0 && Posted.Passersby == 0
                    && IsTravelerCell(TC.DominantFaction.Index, CandidateCell, Patrol.TravelerSpawnChancePerCell)) {
                    Prepare(EMythicNpcPurpose::Passerby, Patrol.TravelerRoleTag, 1, TravelerSpawnData);
                }
            }
        }
    }

    if (SoldierSpawnData.IsEmpty() && TravelerSpawnData.IsEmpty()) {
        return;
    }
    Context.Defer().PushCommand<FMassDeferredCreateCommand>(
        [Soldiers = MoveTemp(SoldierSpawnData), Passersby = MoveTemp(TravelerSpawnData)](FMassEntityManager &Manager) {
            if (!Soldiers.IsEmpty()) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryPatrolSpawner_DeferredSoldiers);
                MythicNpcSpawner::CreateNpcs(Manager, Soldiers, EMythicNpcParts::Patrol);
            }
            if (!Passersby.IsEmpty()) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryPatrolSpawner_DeferredTravelers);
                MythicNpcSpawner::CreateNpcs(Manager, Passersby, EMythicNpcParts::Passerby);
            }
        });
}
