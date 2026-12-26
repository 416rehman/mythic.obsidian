
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "Replication/MythicMassViewers.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace {
    const FMythicSpawnPoint *PickPointForCell(const FMythicSettlementData &Settlement, const FMythicCellCoord &Cell,
                                              EMythicSpawnPointPurpose Desired, uint32 NameHash) {
        if (Settlement.SpawnPoints.Num() == 0) {
            return nullptr;
        }

        for (int32 Pass = 0; Pass < 2; ++Pass) {
            const EMythicSpawnPointPurpose Want = (Pass == 0) ? Desired : EMythicSpawnPointPurpose::Any;
            int32 MatchCount = 0;
            for (const FMythicSpawnPoint &P : Settlement.SpawnPoints) {
                if (P.Cell == Cell && P.Purpose == Want) {
                    ++MatchCount;
                }
            }
            if (MatchCount == 0) {
                continue;
            }
            const int32 Target = static_cast<int32>(NameHash % static_cast<uint32>(MatchCount));
            int32 Seen = 0;
            for (const FMythicSpawnPoint &P : Settlement.SpawnPoints) {
                if (P.Cell == Cell && P.Purpose == Want) {
                    if (Seen == Target) {
                        return &P;
                    }
                    ++Seen;
                }
            }
        }
        return nullptr;
    }
}

UMythicPopulationSpawnerProcessor::UMythicPopulationSpawnerProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExistingNPCQuery.RegisterWithProcessor(*this);
}

void UMythicPopulationSpawnerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ExistingNPCQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    ExistingNPCQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    ExistingNPCQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    ExistingNPCQuery.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly);
    ExistingNPCQuery.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::None);
    ExistingNPCQuery.AddRequirement<FMythicTravelerFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

void UMythicPopulationSpawnerProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulationSpawner_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicPartySubsystem *PartySubsystem = World->GetSubsystem<UMythicPartySubsystem>();

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->PopulationSpawnerCadenceId, LastRunTime)) {
        return;
    }

    UE_LOG(LogMythLivingWorld, Verbose, TEXT("PopulationSpawner: tick fired (interval %.1fs)"),
           ClockSettings->CadenceInterval(ClockSettings->PopulationSpawnerCadenceId));

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicSettlementRegistry *Registry = LWS->GetSettlementRegistry();

    if (!Grid || !Registry) {
        return;
    }

    UMythicPersistentNPCRegistry *PersistentRegistry = LWS->GetPersistentNPCRegistry();
    if (!PersistentRegistry) {
        return;
    }

    const auto& Roles = LWS->GetRoleCatalog();
    ActiveIdentities.Reset();
    ExistingNPCQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext &Chunk) {
        for (const FMythicIdentityFragment &Identity : Chunk.GetFragmentView<FMythicIdentityFragment>()) {
            ActiveIdentities.Add(Identity.GetEntityId());
        }
    });

    const UMythicSettlementRegistry::FReadScope Towns(*Registry);
    const auto SettlementIds = Registry->GetActiveIds();
    const auto &Pop = UMythicPopulationSettings::Get();
    int32 ProjectionBudget = FMath::Max(1, Pop.Spawner.MaxSpawnsPerTick);
    TArray<FMythicNpcSpawn> Projections;
    Projections.Reserve(ProjectionBudget);

    const int32 SettlementCount = SettlementIds.Num();
    const int32 StartOffset = SettlementCount > 0 ? NextSettlementOffset % SettlementCount : 0;
    for (int32 Offset = 0; Offset < SettlementCount && ProjectionBudget > 0; ++Offset) {
        const int32 SettlementIndex = (StartOffset + Offset) % SettlementCount;
        const auto &Settlement = *Registry->GetSettlementData(SettlementIds[SettlementIndex]);
        for (const FMythicCellCoord &Cell : Settlement.RasterizedCells) {
            for (const FMythicEntityId &Id : PersistentRegistry->FindResidentsAtHome(Cell)) {
                if (ProjectionBudget <= 0) {
                    break;
                }
                if (ActiveIdentities.Contains(Id)) {
                    continue;
                }
                const FMythicResidentRecord *Resident = PersistentRegistry->FindResident(Id);
                const FMythicPersistentEntityIdentityRecord *Record = PersistentRegistry->FindIdentityRecord(Id);
                const auto* Role = Resident ? Roles.Find(Resident->RoleTag) : nullptr;
                if (!Role || !Record || Record->IsPlaced()) {
                    continue;
                }

                FMythicNpcSpawn &Spawn = Projections.AddDefaulted_GetRef();
                const FMythicCellCoord CurrentCell = Grid->IsValidCoord(Resident->LastCell) ? Resident->LastCell : Cell;
                Spawn.Identity = MythicNpcSpawner::ProjectResident(*Record, *Resident, CurrentCell, Roles.Kind);
                Spawn.Schedule.HomeCell = Resident->HomeCell;
                Spawn.Schedule.WorkCell = Resident->WorkCell;
                if (const FMythicSpawnPoint *Point = PickPointForCell(
                        Settlement, Spawn.Identity.Cell, Role->Anchor, Record->NameSeed)) {
                    Spawn.Identity.SpawnOverridePos = Point->WorldLocation;
                    Spawn.Identity.bHasSpawnOverride = true;
                }
                ActiveIdentities.Add(Id);
                --ProjectionBudget;
            }
        }
    }
    NextSettlementOffset = StartOffset + 1;

    if (!Projections.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredCreateCommand>(
            [Projections = MoveTemp(Projections)](FMassEntityManager &Manager) {
                MythicNpcSpawner::CreateNpcs(Manager, Projections);
            });
    }

    const auto &Observers = FMythicMassViewers::Read(*World);
    int32 RemovalBudget = Pop.Spawner.MaxDespawnsPerTick;
    ExistingNPCQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        if (Chunk.DoesArchetypeHaveElement<FMythicNpcAgentFragment>()) return;
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Significance = Chunk.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 Index = 0; Index < Identities.Num() && RemovalBudget > 0; ++Index) {
            const FMythicIdentityFragment &Identity = Identities[Index];
            const FMythicEntityId &Id = Identity.GetEntityId();
            if (PersistentRegistry->FindResident(Id) || Significance[Index].Tier != EMythicSignificanceTier::Tier0_Ambient) {
                continue;
            }
            const FVector Position = Grid->CellToWorld(Identity.Cell);
            if (Observers.WithinRange(Position, Pop.MaxPreparationDistance + Grid->GetCellSize())) {
                continue;
            }
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            if (PartySubsystem && PartySubsystem->IsCompanionEntity(Entity)) {
                continue;
            }
            if (!UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(LWS->TryRetireEntityIdentity(Id))) {
                continue;
            }
            Context.Defer().DestroyEntity(Entity);
            --RemovalBudget;
        }
    });
}
