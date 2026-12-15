
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/TravelerSpawnerProcessor.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Party/PartySubsystem.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Engine/World.h"

UMythicTravelerRouteProcessor::UMythicTravelerRouteProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteAfter.Add(UMythicScheduleTransitionProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UMythicTravelerSpawnerProcessor::StaticClass()->GetFName());

    TravelerQuery.RegisterWithProcessor(*this);
}

void UMythicTravelerRouteProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    TravelerQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    TravelerQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    TravelerQuery.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    TravelerQuery.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadWrite);
    TravelerQuery.AddRequirement<FMythicTravelerFragment>(EMassFragmentAccess::ReadWrite);
    TravelerQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    TravelerQuery.AddTagRequirement<FMythicTravelerTag>(EMassFragmentPresence::All);
}

void UMythicTravelerRouteProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTravelerRoute_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicPersistentNPCRegistry *PersistentRegistry =
        LWS->GetPersistentNPCRegistry();
    if (!Grid || !PersistentRegistry) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const float TravelerSpeed = UMythicPopulationSettings::Get().Traveler.TravelerSpeedCmPerSec;
    const double MinStepInterval = static_cast<double>(
        Grid->GetCellSize() / FMath::Max(1.0f, TravelerSpeed));
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->TravelerRouteCadenceId, LastRunTime, nullptr, nullptr, MinStepInterval)) {
        return;
    }

    const auto* Party = World->GetSubsystem<UMythicPartySubsystem>();
    auto* Interest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    auto* Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();
    TravelerQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        auto Agents = ChunkContext.GetMutableFragmentView<FMythicNpcAgentFragment>();
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetMutableFragmentView<FMythicIdentityFragment>();
        const auto ScheduleView = ChunkContext.GetMutableFragmentView<FMythicScheduleFragment>();
        const auto TravelerView = ChunkContext.GetMutableFragmentView<FMythicTravelerFragment>();
        const auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();
        if (ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>()) return;
        const bool bPending = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>();
        if (bPending && Agents.IsEmpty()) return;

        for (int32 i = 0; i < NumEntities; ++i) {
            FMythicIdentityFragment &Identity = IdentityView[i];
            FMythicScheduleFragment &Schedule = ScheduleView[i];
            FMythicTravelerFragment &Traveler = TravelerView[i];

            const FMassEntityHandle Entity = ChunkContext.GetEntity(i);

            if (Party && Party->IsCompanionEntity(Entity)) {
                continue;
            }
            const bool bEmbodied = LWS->FindEmbodiedActor(Entity) != nullptr;
            if (Identity.Cell == Traveler.DestinationCell) {
                if (bPending) continue;
                if (bEmbodied) {
                    Schedule.Phase = EMythicSchedulePhase::Idle;
                    Schedule.WorkCell = Identity.Cell;
                    continue;
                }
                const EMythicEntityRetirementResult Retirement =
                    LWS->TryRetireEntityIdentity(Identity.GetEntityId());
                if (Retirement
                    == EMythicEntityRetirementResult::RetainedByDurableReference) {
                    if (!PersistentRegistry->FindResident(Identity.GetEntityId())) {
                        FMythicResidentRecord Resident;
                        Resident.Faction = Identity.GetFaction();
                        Resident.RoleTag = Identity.GetRoleTag();
                        Resident.LastCell = Resident.HomeCell = Resident.WorkCell = Identity.Cell;
                        Resident.Name = FMythicNPCGenerator::ResolveName(
                            PersistentRegistry, Identity.GetEntityId(), Identity.GetNameSeed(), Identity.GetFaction());
                        Resident.VisualArchetype = Identity.GetVisualArchetype();
                        Resident.DemographicFlags = Identity.GetDemographicFlags();
                        if (!PersistentRegistry->AddResident(Identity.GetEntityId(), Resident)) continue;
                    }
                    Schedule.Phase = EMythicSchedulePhase::Idle;
                    Schedule.HomeCell = Identity.Cell;
                    Schedule.WorkCell = Identity.Cell;
                    SignificanceView[i].bDirty = true;
                    Context.Defer().RemoveTag<FMythicTravelerTag>(Entity);
                    Context.Defer().RemoveFragment<FMythicTravelerFragment>(Entity);
                    continue;
                }
                if (!UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(
                        Retirement)) {
                    continue;
                }
                if (Interest) {
                    Interest->Forget(Entity);
                }
                LWS->UnregisterEmbodiedActor(Entity);
                Context.Defer().DestroyEntity(Entity);
                continue;
            }

            const FMythicCellCoord NextCell =
                UMythicTravelerSpawnerProcessor::StepToward(Identity.Cell, Traveler.DestinationCell);

            Schedule.Phase = EMythicSchedulePhase::Work;
            Schedule.WorkCell = NextCell;

            if (!bEmbodied && !Agents.IsEmpty()) {
                Agents[i].TravelTo(Grid->CellToWorld(NextCell));
            } else if (!bEmbodied) {
                Identity.Cell = NextCell;
                Identity.bHasSpawnOverride = false;
                SignificanceView[i].bDirty = true;
                if (Census) {
                    Census->NotifyEntityMoved(Entity, NextCell);
                }
                if (Interest) {
                    Interest->Forget(Entity);
                }
            }
        }
    });
}
