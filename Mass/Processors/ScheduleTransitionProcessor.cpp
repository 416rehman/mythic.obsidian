
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassHumanoidView.h"
#include "AI/Party/PartySubsystem.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "Engine/World.h"

TRACE_DECLARE_INT_COUNTER(MythicResidentCellSteps, TEXT("Mythic/Population/ResidentScheduleSteps"));

namespace {
constexpr float ScheduleIntervalSeconds = .125f;
}

UMythicScheduleTransitionProcessor::UMythicScheduleTransitionProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());

    ScheduleQuery.RegisterWithProcessor(*this);
}

void UMythicScheduleTransitionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ScheduleQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    ScheduleQuery.AddRequirement<FMythicTravelerFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

EMythicSchedulePhase UMythicScheduleTransitionProcessor::GetPhaseForHour(float GameHour, const UMythicLivingWorldSettings *Settings) {
    if (!Settings) {
        return EMythicSchedulePhase::Rest;
    }
    if (GameHour < Settings->ScheduleDayStartHour) {
        return EMythicSchedulePhase::Rest;
    }
    if (GameHour < Settings->ScheduleWorkStartHour) {
        return EMythicSchedulePhase::Travel;
    }
    if (GameHour < Settings->ScheduleWorkEndHour) {
        return EMythicSchedulePhase::Work;
    }
    if (GameHour < Settings->ScheduleSocialStartHour) {
        return EMythicSchedulePhase::Travel;
    }
    if (GameHour < Settings->ScheduleSocialEndHour) {
        return EMythicSchedulePhase::Social;
    }
    if (GameHour < Settings->ScheduleDayEndHour) {
        return EMythicSchedulePhase::Travel;
    }
    return EMythicSchedulePhase::Rest;
}

float UMythicScheduleTransitionProcessor::ComputeStaggeredHour(float GameHour, uint32 NameHash, float MaxStaggerHours) {
    if (MaxStaggerHours <= 0.0f) {
        return GameHour;
    }
    const float Frac = static_cast<float>(NameHash % 100003u) / 100003.0f;
    const float Offset = (Frac * 2.0f - 1.0f) * MaxStaggerHours;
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
    if (TimeSinceLastTick < ScheduleIntervalSeconds) {
        return;
    }
    TimeSinceLastTick = 0.0f;

    float GameHour;
    const UMythicEnvironmentSubsystem *Env = GI->GetSubsystem<UMythicEnvironmentSubsystem>();
    if (Env && Env->GetEnvironmentController() != nullptr) {
        const FTimespan Timespan = Env->GetEnvironmentController()->GetTimespan();
        GameHour = Timespan.GetHours() + Timespan.GetMinutes() / 60.0f;
    }
    else {
        const float DayLengthSeconds = Settings->DayLengthSeconds;
        if (DayLengthSeconds <= 0.0f) {
            return;
        }
        const double GameTime = World->GetTimeSeconds();
        const float DayProgress = FMath::Fmod(static_cast<float>(GameTime), DayLengthSeconds) / DayLengthSeconds;
        GameHour = DayProgress * 24.0f;
    }

    const float StaggerHours = Settings->ScheduleStaggerHours;

    auto* Registry = LWS->GetPersistentNPCRegistry();
    const auto* Grid = LWS->GetTerritoryGrid();
    const auto* Party = World->GetSubsystem<UMythicPartySubsystem>();
    auto* Interest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    const double Now = World->GetTimeSeconds();
    FMassMovementParameters Walk;
    Walk.DefaultDesiredSpeed = Settings->ResidentWalkSpeed;
    Walk.DefaultDesiredSpeedVariance = Settings->ResidentWalkSpeedVariance;
    ScheduleQuery.ForEachEntityChunk(Context, ScheduleLimiter, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto ScheduleView = ChunkContext.GetMutableFragmentView<FMythicScheduleFragment>();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();
        auto IdentityView = ChunkContext.GetMutableFragmentView<FMythicIdentityFragment>();
        const bool bBodyTransition = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>()
            || ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();

        for (int32 i = 0; i < NumEntities; ++i) {
            const float StaggeredHour = ComputeStaggeredHour(GameHour, IdentityView[i].NameSeed, StaggerHours);
            const EMythicSchedulePhase TargetPhase = GetPhaseForHour(StaggeredHour, Settings);
            FMythicScheduleFragment &Schedule = ScheduleView[i];
            const bool bPhaseChanged = Schedule.Phase != TargetPhase;
            Schedule.Phase = TargetPhase;
            if (bBodyTransition || !Registry || !Grid || SignificanceView[i].Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            auto& Identity = IdentityView[i];
            if (!bPhaseChanged && Schedule.TravelOrigin == Identity.Cell && Now < Schedule.TravelArrivalTime) {
                continue;
            }
            const auto* Resident = Registry->FindResident(Identity.EntityId);
            const auto Entity = ChunkContext.GetEntity(i);
            if (!Resident || Registry->IsPermaDead(Identity.EntityId) || LWS->FindEmbodiedActor(Entity)
                || (Party && Party->IsCompanionEntity(Entity))) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            const bool bWork = TargetPhase == EMythicSchedulePhase::Work || (TargetPhase == EMythicSchedulePhase::Travel && StaggeredHour < Settings->ScheduleWorkStartHour);
            const bool bSocial = TargetPhase == EMythicSchedulePhase::Social || (TargetPhase == EMythicSchedulePhase::Travel
                && StaggeredHour >= Settings->ScheduleWorkEndHour && StaggeredHour < Settings->ScheduleSocialStartHour);
            const FMythicCellCoord Destination = bWork ? Resident->WorkCell : Resident->HomeCell;
            FMythicCellCoord Next;
            if ((!bSocial && Identity.Cell == Destination)
                || !LWS->FindResidentScheduleStep(Identity.Cell, *Resident, bWork, bSocial, Next)) {
                Schedule.TravelArrivalTime = 0.;
                continue;
            }
            const float Speed = Walk.GenerateDesiredSpeed(FMassMovementStyleRef(), static_cast<int32>(Identity.NameSeed));
            const float Distance = Grid->GetCellSize() * (Identity.Cell.X != Next.X && Identity.Cell.Y != Next.Y ? UE_SQRT_2 : 1.f);
            if (Schedule.CompleteTravelStep(Identity.Cell, Next, Now, Distance / FMath::Max(1.f, Speed))) {
                Identity.Cell = Next;
                Identity.bHasSpawnOverride = false;
                SignificanceView[i].bDirty = true;
                Registry->UpdateResidentCell(Identity.EntityId, Next);
                if (Interest) {
                    Interest->Forget(Entity);
                }
                TRACE_COUNTER_INCREMENT(MythicResidentCellSteps);
            }
        }
    });
}
