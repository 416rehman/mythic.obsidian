
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "Replication/MythicMassViewers.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"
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
    ExistingNPCQuery.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
    ExistingNPCQuery.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::None);
    ExistingNPCQuery.AddTagRequirement<FMythicTravelerTag>(EMassFragmentPresence::None);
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
    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();

    if (!Grid || !Registry || !FactionDB) {
        return;
    }

    UMythicPersistentNPCRegistry *PersistentRegistry = LWS->GetPersistentNPCRegistry();
    if (!PersistentRegistry) {
        return;
    }

    const auto& Roles = LWS->GetRoleCatalog();
    MythicPedFactory::FRoleBatch Draw;
    ActiveIdentities.Reset();
    ExistingNPCQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext &Chunk) {
        for (const FMythicIdentityFragment &Identity : Chunk.GetFragmentView<FMythicIdentityFragment>()) {
            ActiveIdentities.Add(Identity.EntityId);
        }
    });

    const UMythicSettlementRegistry::FReadScope Towns(*Registry);
    const auto SettlementIds = Registry->GetActiveIds();
    const UMythicFactionDatabase::FReadScope Factions(*FactionDB);

    // A non-territorial host has no controlled cells. Count its active camp footprint once per publication.
    const auto Host = FactionDB->FindFactionId(Roles.EnemyFaction);
    int32 CampCells = 0;
    if (Host.IsValid()) {
        for (const int32 Id : SettlementIds) {
            const auto* Camp = Registry->GetSettlementData(Id);
            if (Camp && Camp->bIsHostileCamp) CampCells += Camp->RasterizedCells.Num();
        }
    }
    const auto &Pop = UMythicPopulationSettings::Get();
    const int32 PopulationPerCell = UMythicWorldSimulationSettings::Get().Demographics.PopulationPerCell;
    int32 RosterBudget = FMath::Max(1, Pop.Spawner.MaxSpawnsPerTick);
    int32 ProjectionBudget = RosterBudget;
    TArray<FMythicHumanoidPedData> Projections;
    Projections.Reserve(ProjectionBudget);

    const int32 SettlementCount = SettlementIds.Num();
    const int32 StartOffset = SettlementCount > 0 ? NextSettlementOffset % SettlementCount : 0;
    for (int32 Offset = 0; Offset < SettlementCount && (RosterBudget > 0 || ProjectionBudget > 0); ++Offset) {
        const int32 SettlementIndex = (StartOffset + Offset) % SettlementCount;
        const auto &Settlement = *Registry->GetSettlementData(SettlementIds[SettlementIndex]);
        const auto* Governor = Factions.Find(Settlement.bIsHostileCamp ? Host : Settlement.GoverningFaction);
        if (!Governor || !Governor->bAlive || Settlement.RasterizedCells.IsEmpty()) {
            continue;
        }
        const auto &Faction = *Governor;
        const int32 Cells = Settlement.RasterizedCells.Num();
        const int32 Capacity = (Settlement.bIsHostileCamp ? CampCells : Faction.ControlledCellCount) * PopulationPerCell;
        const int32 TargetDensity = ComputeTargetDensity(
            Settlement.MaxPopulationDensity, Pop.Spawner.MaxEntitiesPerCell, Faction.Population, Capacity);
        const int32 TargetPopulation = FMath::Min(TargetDensity * Cells, Pop.Spawner.MaxSettlementResidents);
        for (int32 CellIndex = 0; CellIndex < Cells && (RosterBudget > 0 || ProjectionBudget > 0); ++CellIndex) {
            const FMythicCellCoord Cell = Settlement.RasterizedCells[CellIndex];
            if (!Grid->IsValidCoord(Cell)) {
                continue;
            }

            // Spread the capped roster across the settlement instead of filling the first cells to capacity.
            const int32 Target = ((CellIndex + 1) * TargetPopulation / Cells) - (CellIndex * TargetPopulation / Cells);
            const int32 Missing = Target - PersistentRegistry->FindResidentsAtHome(Cell).Num();
            const int32 ToCreate = FMath::Clamp(Missing, 0, RosterBudget);
            FMythicPedSpawnRequest Request;
            Request.Purpose = Settlement.bIsHostileCamp ? EMythicPedPurpose::HostileCamp : EMythicPedPurpose::Resident;
            Request.Faction = Faction.FactionTag;
            Request.Cell = Cell;
            Request.SettlementEconomy = Settlement.Economy;
            const bool bCanFill = ToCreate && MythicPedFactory::Resolve(*LWS, Request, Draw);
            for (int32 Index = 0; bCanFill && Index < ToCreate; ++Index) {
                --RosterBudget;
                FMythicHumanoidPedData Ped;
                if (!MythicPedFactory::PrepareSpawn(*LWS, Request, Draw, Ped)) continue;
                const auto& Identity = Ped.Identity;
                const uint32 Seed = Identity.NameSeed;
                FMythicResidentRecord Resident;
                Resident.Faction = Identity.Faction;
                Resident.RoleTag = Identity.RoleTag;
                Resident.HomeCell = Cell;
                Resident.LastCell = Cell;
                const FMythicCellCoord NearbyWork(
                    Cell.X + static_cast<int32>((Seed >> 4) % 3) - 1,
                    Cell.Y + static_cast<int32>((Seed >> 8) % 3) - 1);
                Resident.WorkCell = Settlement.RasterizedCells.Contains(NearbyWork) ? NearbyWork : Cell;
                Resident.Name = FMythicNPCGenerator::ReconstructNameFromHash(Seed, Resident.Faction.Index).ToString();
                Resident.VisualArchetype = Identity.VisualArchetype;
                Resident.DemographicFlags = Identity.DemographicFlags;
                if (!LWS->RegisterResident(Identity.EntityId, MoveTemp(Resident))) {
                    LWS->TryRetireEntityIdentity(Identity.EntityId);
                }
            }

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
                if (!Role || !Record) {
                    continue;
                }

                FMythicHumanoidPedData &Spawn = Projections.AddDefaulted_GetRef();
                Spawn.Identity.EntityId = Id;
                Spawn.Identity.NameSeed = Record->NameSeed;
                Spawn.Identity.Cell = Grid->IsValidCoord(Resident->LastCell) ? Resident->LastCell : Cell;
                Spawn.Identity.Faction = Resident->Faction;
                Roles.Assign(Spawn.Identity, Resident->RoleTag);
                Spawn.Identity.VisualArchetype = Resident->VisualArchetype;
                Spawn.Identity.DemographicFlags = Resident->DemographicFlags;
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
                MythicPedFactory::CreateHumanoidEntities(Manager, Projections);
            });
    }

    const auto &Observers = FMythicMassViewers::Read(*World);
    int32 RemovalBudget = Pop.Spawner.MaxDespawnsPerTick;
    ExistingNPCQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Significance = Chunk.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 Index = 0; Index < Identities.Num() && RemovalBudget > 0; ++Index) {
            const FMythicIdentityFragment &Identity = Identities[Index];
            const FMythicEntityId &Id = Identity.EntityId;
            if (PersistentRegistry->FindResident(Id) || Significance[Index].Tier != EMythicSignificanceTier::Tier0_Ambient) {
                continue;
            }
            const FVector Position = Grid->CellToWorld(Identity.Cell);
            if (Observers.NearestSquared(Position, Grid->GetCellSize()) < TNumericLimits<double>::Max()) {
                continue;
            }
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            if (LWS->FindEmbodiedActor(Entity) || (PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))) {
                continue;
            }
            if (!UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(LWS->TryRetireEntityIdentity(Id))) {
                continue;
            }
            if (UMythicSocialGraph *SocialGraph = LWS->GetSocialGraph()) {
                TArray<FMassEntityHandle> Connections;
                SocialGraph->RemoveAllEdges(Entity, Connections);
            }
            Context.Defer().DestroyEntity(Entity);
            --RemovalBudget;
        }
    });
}

int32 UMythicPopulationSpawnerProcessor::ComputeTargetDensity(
    int32 SettlementMaxDensity,
    int32 SystemMaxPerCell,
    int32 FactionPopulation,
    int32 FactionCapacity) {
    const int32 EffectiveMax = FMath::Min(SettlementMaxDensity, SystemMaxPerCell);

    if (FactionCapacity <= 0) {
        return 0;
    }

    const float FillRatio = FMath::Clamp(static_cast<float>(FactionPopulation) / static_cast<float>(FactionCapacity), 0.0f, 1.0f);
    return FMath::CeilToInt(EffectiveMax * FillRatio);
}
