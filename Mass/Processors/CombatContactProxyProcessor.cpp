#include "Mass/Processors/CombatContactProxyProcessor.h"

#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcBlocks.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include <atomic>

UMythicCombatContactProxyProcessor::UMythicCombatContactProxyProcessor()
    : EntityQuery(*this) {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone | EProcessorExecutionFlags::Client);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::UpdateWorldFromMass;
}

void UMythicCombatContactProxyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    EntityQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    EntityQuery.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddRequirement<FMythicSaddleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    EntityQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
}

void UMythicCombatContactProxyProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ContactProxyProcessor);

    UWorld *World = EntityManager.GetWorld();
    if (!World) {
        return;
    }

    UMythicCombatContactProxySubsystem *ProxySubsystem = World->GetSubsystem<UMythicCombatContactProxySubsystem>();
    const UMythicCombatSettings *CombatSettings = GetDefault<UMythicCombatSettings>();
    if (!ProxySubsystem || !CombatSettings) {
        return;
    }

    const FMythicContactProxySettings &ProxySettings = CombatSettings->ContactProxy;
    const FMythicCombatQuerySettings &QuerySettings = CombatSettings->CombatQuery;
    const FMythicMassViewers &Viewers = FMythicMassViewers::Read(*World);
    if (ProxySettings.ActivationDistanceCm <= 0.0f || Viewers.All().IsEmpty()) {
        ProxySubsystem->SyncCandidates({}, ProxySettings);
        return;
    }

    const float Range = FMath::Max(ProxySettings.ActivationDistanceCm, ProxySettings.DeactivationDistanceCm);
    if (World->IsNetMode(NM_Client)) {
        ProxySubsystem->PredictContacts(Viewers, ProxySettings, Range);
        return;
    }

    FMemMark Mark(FMemStack::Get());
    TArray<FMythicContactProxyCandidate, TMemStackAllocator<>> Candidates;
    Candidates.SetNumUninitialized(EntityQuery.GetNumMatchingEntities());
    std::atomic<int32> NumCandidates = 0;
    const float MaxRangeSq = FMath::Square(Range);
    const double Now = UMythicClockSubsystem::Now(*World);
    const UMythicActionEventSubsystem *ActionEvents = World->GetSubsystem<UMythicActionEventSubsystem>();
    FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcContacts"), EntityQuery, Context, [&](FMassExecutionContext &Chunk) {
        const TConstArrayView<FTransformFragment> Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const TConstArrayView<FMythicIdentityFragment> Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const TConstArrayView<FMythicCombatCapsuleFragment> Capsules = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        const TConstArrayView<FAgentRadiusFragment> Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const TConstArrayView<FMassVelocityFragment> Velocities = Chunk.GetFragmentView<FMassVelocityFragment>();
        const TConstArrayView<FMythicConditionFragment> Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
        const auto Agents = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
        const TConstArrayView<FMythicPsychodynamicFragment> Psychodynamics = Chunk.GetFragmentView<FMythicPsychodynamicFragment>();
        const auto Saddles = Chunk.GetFragmentView<FMythicSaddleFragment>();

        const bool bHasCapsules = !Capsules.IsEmpty();
        const bool bHasRadii = !Radii.IsEmpty();
        const bool bHasVelocities = !Velocities.IsEmpty();
        const bool bHasConditions = !Conditions.IsEmpty();
        const bool bHasPsychodynamics = !Psychodynamics.IsEmpty();

        for (int32 EntityIt = 0; EntityIt < Chunk.GetNumEntities(); ++EntityIt) {
            const FVector EntityLocation = Transforms[EntityIt].GetTransform().GetLocation();
            const double ViewerDistSq = Viewers.NearestSquared(EntityLocation, 0.0);
            if (ViewerDistSq > static_cast<double>(MaxRangeSq)) {
                continue;
            }

            // Under a player, the seat has its own collision.
            if (!Saddles.IsEmpty() && Saddles[EntityIt].Seat.IsValid()) continue;
            const FMythicIdentityFragment &Identity = Identities[EntityIt];
            if (!Identity.GetEntityId().IsValid() || Identity.GetEntityId().GetDomain() == EMythicEntityDomain::PlayerCharacter) {
                continue;
            }
            const FMassEntityHandle MassEntity = Chunk.GetEntity(EntityIt);
            const auto *LifeStoreEntry = ActionEvents
                ? ActionEvents->GetCombatLifeStates().FindEntry(Identity.GetEntityId())
                : nullptr;
            const FMythicEntityLifeState *LifeStoreState = LifeStoreEntry ? &LifeStoreEntry->State : nullptr;
            const auto *Bound = LifeStoreEntry ? LifeStoreEntry->BoundActor.Get() : nullptr;
            const bool bDeadFromStore = LifeStoreState && LifeStoreState->IsDead();
            const bool bDeadFromFrag = bHasConditions && Conditions[EntityIt].Values.Life.IsDead();
            const bool bDead = bDeadFromStore || bDeadFromFrag;
            if ((Bound && Bound->GetActorEnableCollision()) || bDead) {
                continue;
            }

            const bool bEngaged = (!Agents.IsEmpty() && Agents[EntityIt].bEngaged)
                || (bHasConditions && Conditions[EntityIt].Values.Life.InCombatUntil > Now)
                || (LifeStoreState && LifeStoreState->InCombatUntil > Now)
                || (bHasPsychodynamics && Psychodynamics[EntityIt].FightTargetEntity.IsSet());
            const float SpeedSquared = bHasVelocities
                ? static_cast<float>(Velocities[EntityIt].Value.SizeSquared())
                : 0.0f;

            const FMythicCombatCapsule Capsule = FMythicCombatCapsule::ResolveFromFragments(
                EntityLocation,
                bHasCapsules ? &Capsules[EntityIt] : nullptr,
                bHasRadii ? &Radii[EntityIt] : nullptr,
                QuerySettings);

            Candidates[NumCandidates++] = {MassEntity, Identity.GetEntityId(), Capsule.Center, Capsule.Radius, Capsule.HalfHeight,
                static_cast<float>(ViewerDistSq), bEngaged, SpeedSquared};
        }
    });

    ProxySubsystem->SyncCandidates(MakeArrayView(Candidates.GetData(), NumCandidates), ProxySettings);
}
