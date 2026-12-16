
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Engine/World.h"

TRACE_DECLARE_INT_COUNTER(MythicResidentCellSteps, TEXT("Mythic/Population/ResidentScheduleSteps"));

UMythicScheduleTransitionProcessor::UMythicScheduleTransitionProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());

    ScheduleQuery.RegisterWithProcessor(*this);
}

void UMythicScheduleTransitionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ScheduleQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    ScheduleQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    ScheduleQuery.AddRequirement<FMythicPlacementFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    ScheduleQuery.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicTravelerFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

EMythicSchedulePhase UMythicScheduleTransitionProcessor::GetPhaseForHour(float GameHour, const FMythicNpcScheduleConfig &Schedule) {
    if (GameHour < Schedule.ScheduleDayStartHour) {
        return EMythicSchedulePhase::Rest;
    }
    if (GameHour < Schedule.ScheduleWorkStartHour) {
        return EMythicSchedulePhase::Travel;
    }
    if (GameHour < Schedule.ScheduleWorkEndHour) {
        return EMythicSchedulePhase::Work;
    }
    if (GameHour < Schedule.ScheduleSocialStartHour) {
        return EMythicSchedulePhase::Travel;
    }
    if (GameHour < Schedule.ScheduleSocialEndHour) {
        return EMythicSchedulePhase::Social;
    }
    if (GameHour < Schedule.ScheduleDayEndHour) {
        return EMythicSchedulePhase::Travel;
    }
    return EMythicSchedulePhase::Rest;
}

float UMythicScheduleTransitionProcessor::ComputeStaggeredHour(float GameHour, uint32 NameHash, float MaxStaggerHours) {
    if (MaxStaggerHours <= 0.0f) {
        return GameHour;
    }
    const float Offset = FRandomStream(NameHash).FRandRange(-MaxStaggerHours, MaxStaggerHours);
    float H = FMath::Fmod(GameHour + Offset, 24.0f);
    if (H < 0.0f) {
        H += 24.0f;
    }
    return H;
}

void UMythicScheduleTransitionProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicScheduleTransition_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const FMythicNpcScheduleConfig &ScheduleConfig = UMythicDecisionSettings::Get().Schedule;
    const UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    double Now = 0.0;
    if (!Clock || !ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->ScheduleTransitionCadenceId, LastRunTime, &Now)) {
        return;
    }
    const float GameHour = Clock->GetGameHour();
    const float StaggerHours = ScheduleConfig.ScheduleStaggerHours;

    auto* Registry = LWS->GetPersistentNPCRegistry();
    const auto* Grid = LWS->GetTerritoryGrid();
    const auto& Roles = LWS->GetRoleCatalog();
    auto* Placements = LWS->GetDesignerSpawnerRegistry();
    const auto* Party = World->GetSubsystem<UMythicPartySubsystem>();
    auto* Interest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    auto* Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();
    FMassMovementParameters Walk;
    Walk.DefaultDesiredSpeedVariance = ScheduleConfig.ResidentWalkSpeedVariance;
    ScheduleQuery.ForEachEntityChunk(Context, ScheduleLimiter, [&](FMassExecutionContext &ChunkContext) {
        auto Agents = ChunkContext.GetMutableFragmentView<FMythicNpcAgentFragment>();
        const auto Posts = ChunkContext.GetFragmentView<FMythicPlacementFragment>();
        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto ScheduleView = ChunkContext.GetMutableFragmentView<FMythicScheduleFragment>();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();
        auto IdentityView = ChunkContext.GetMutableFragmentView<FMythicIdentityFragment>();
        const bool bHoldCell = ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>()
            || (Agents.IsEmpty() && ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>());

        for (int32 i = 0; i < NumEntities; ++i) {
            auto& Identity = IdentityView[i];
            auto& Schedule = ScheduleView[i];
            const bool bPosted = !Posts.IsEmpty() && Posts[i].bStationary;
            const auto* Role = bPosted ? Roles.Find(Identity.GetRoleTag()) : nullptr;
            const bool bShift = Role && Role->DutyHours.bEnabled;
            const float StaggeredHour = bShift ? GameHour : ComputeStaggeredHour(GameHour, Identity.GetNameSeed(), StaggerHours);
            auto TargetPhase = bShift ? (Role->DutyHours.Contains(GameHour) ? EMythicSchedulePhase::Work : EMythicSchedulePhase::Rest)
                : GetPhaseForHour(StaggeredHour, ScheduleConfig);
            if (bPosted && TargetPhase == EMythicSchedulePhase::Work && Identity.Cell != Schedule.WorkCell) {
                TargetPhase = EMythicSchedulePhase::Travel;
            }
            const bool bPhaseChanged = Schedule.Phase != TargetPhase;
            Schedule.Phase = TargetPhase;
            if (bPosted && bPhaseChanged && Placements) Placements->NotifyDuty(Identity.GetEntityId());
            if (bHoldCell || bPosted || !Registry || !Grid || SignificanceView[i].Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            if (!bPhaseChanged && Schedule.TravelOrigin == Identity.Cell && Now < Schedule.TravelArrivalTime) {
                continue;
            }
            const auto* Resident = Registry->FindResident(Identity.GetEntityId());
            const auto Entity = ChunkContext.GetEntity(i);
            if (!Resident || LWS->FindEmbodiedActor(Entity)
                || (Party && Party->IsCompanionEntity(Entity))) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            const bool bWork = TargetPhase == EMythicSchedulePhase::Work || (TargetPhase == EMythicSchedulePhase::Travel && StaggeredHour < ScheduleConfig.ScheduleWorkStartHour);
            const bool bSocial = TargetPhase == EMythicSchedulePhase::Social || (TargetPhase == EMythicSchedulePhase::Travel
                && StaggeredHour >= ScheduleConfig.ScheduleWorkEndHour && StaggeredHour < ScheduleConfig.ScheduleSocialStartHour);
            const FMythicCellCoord Destination = bWork ? Resident->WorkCell : Resident->HomeCell;
            FMythicCellCoord Next;
            if ((!bSocial && Identity.Cell == Destination)
                || !LWS->FindResidentScheduleStep(Identity.Cell, *Resident, bWork, bSocial, Next)) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            if (!Agents.IsEmpty()) {
                Schedule.TravelArrivalTime = 0.;
                Agents[i].TravelTo(Grid->CellToWorld(Next));
                continue;
            }
            const auto* Kind = LWS->FindKind(Identity.GetKindTag());
            if (!Kind) continue;
            Walk.DefaultDesiredSpeed = Kind->Presentation.WalkSpeed;
            const float Speed = Walk.GenerateDesiredSpeed({}, Identity.GetNameSeed());
            if (Speed <= 0.f) continue;
            const float Distance = Grid->GetCellSize() * (Identity.Cell.X != Next.X && Identity.Cell.Y != Next.Y ? UE_SQRT_2 : 1.f);
            if (Schedule.CompleteTravelStep(Identity.Cell, Next, Now, Distance / Speed)) {
                Identity.Cell = Next;
                Identity.bHasSpawnOverride = false;
                SignificanceView[i].bDirty = true;
                if (Census) {
                    Census->NotifyEntityMoved(Entity, Next);
                }
                Registry->UpdateResidentCell(Identity.GetEntityId(), Next);
                if (Interest) {
                    Interest->Forget(Entity);
                }
                TRACE_COUNTER_INCREMENT(MythicResidentCellSteps);
            }
        }
    });
}
