#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Misc/MemStack.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicMassHumanoidView.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Debug/MythicPopulationProbeView.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "AI/Party/PartySubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassExecutionContext.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

TRACE_DECLARE_INT_COUNTER(MythicCreatureBodyLivestockDemand, TEXT("Mythic/Creatures/BodyLivestockDemand"));
TRACE_DECLARE_INT_COUNTER(MythicCreatureBodyLivestockReserve, TEXT("Mythic/Creatures/BodyLivestockReserve"));
TRACE_DECLARE_INT_COUNTER(MythicCreatureBodyLivestockActive, TEXT("Mythic/Creatures/BodyLivestockActive"));
TRACE_DECLARE_INT_COUNTER(MythicCreatureBodyWildActive, TEXT("Mythic/Creatures/BodyWildActive"));
TRACE_DECLARE_INT_COUNTER(MythicResidentBodyExchanges, TEXT("Mythic/LivingWorld/ResidentBodyExchanges"));

TRACE_DECLARE_INT_COUNTER(MythicAdmissionTime, TEXT("Mythic/Population/BodyWorkMicroseconds"));
TRACE_DECLARE_INT_COUNTER(MythicAdmissionDemand, TEXT("Mythic/Population/BodyRequests"));
TRACE_DECLARE_INT_COUNTER(MythicAdmissionExhausted, TEXT("Mythic/Population/BodyWorkOverruns"));

namespace {
using FAdmissionSetAllocator = TSetAllocator<TSparseArrayAllocator<TMemStackAllocator<>, TMemStackAllocator<>>, TMemStackAllocator<>>;
using FAdmissionAnchors = TSet<FVector, DefaultKeyFuncs<FVector>, FAdmissionSetAllocator>;

struct FSpawnRequest {
    FMassEntityHandle Entity;
    FMythicIdentityFragment Identity;
    UClass* Class = nullptr;
    bool bCreature = false;
    bool bDebugPed = false;
    bool bHasPendingBody = false;
    float LivestockRadius = 0.0f;
    FMythicAdmissionRank Rank;
    int32 UnfilledPlaces = 0;
};

struct FCreatureBodyCandidate {
    FMassEntityHandle Entity;
    TWeakObjectPtr<AMythicNPCCharacter> Actor;
    double ViewerDistanceSquared = 0.0;
    FVector LivestockAnchor = FVector::ZeroVector;
    bool bLivestock = false;
    int32 Viewer;
};

struct FResidentBodyCandidate {
    FMassEntityHandle Entity;
    AMythicNPCCharacter* Body;
    FMythicEntityId EntityId;
    double ViewerDistanceSquared;
    int32 Viewer;
};

EMythicBodyAdmissionStage AdmissionStage(EMythicSpawnPlacementResult Result) {
    switch (Result) {
        case EMythicSpawnPlacementResult::NavigationUnavailable: return EMythicBodyAdmissionStage::WaitingForNavigation;
        case EMythicSpawnPlacementResult::Occupied: return EMythicBodyAdmissionStage::Occupied;
        case EMythicSpawnPlacementResult::Protected: return EMythicBodyAdmissionStage::Protected;
        case EMythicSpawnPlacementResult::Water: return EMythicBodyAdmissionStage::Water;
        case EMythicSpawnPlacementResult::Observed: return EMythicBodyAdmissionStage::Observed;
        default: return EMythicBodyAdmissionStage::Preparing;
    }
}

FMythicPlacementParams MakePlacementParams(const UMythicIdentitySettings& Policy, const UClass* Class) {
    FMythicPlacementParams Params(Policy);
    Params.ScatterRadius = Policy.SpawnScatterRadius;
    Params.NavExtent = Policy.NavProjectionExtent;
    MythicPlacement::SetCapsuleDimensions(Class, Params);
    return Params;
}
}

UMythicActorSpawnProcessor::UMythicActorSpawnProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;

    SpawnRequests.RegisterWithProcessor(*this);
    DespawnRequests.RegisterWithProcessor(*this);
    ActiveBodies.RegisterWithProcessor(*this);
}

void UMythicActorSpawnProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
    SpawnRequests.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    SpawnRequests.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    SpawnRequests.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadWrite);
    SpawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    SpawnRequests.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    SpawnRequests.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    SpawnRequests.AddTagRequirement<FMythicActorSpawnRequestTag>(EMassFragmentPresence::All);
    DespawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    DespawnRequests.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    DespawnRequests.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    DespawnRequests.AddRequirement<FMythicBodyReleaseFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    DespawnRequests.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    DespawnRequests.AddTagRequirement<FMythicActorDespawnRequestTag>(EMassFragmentPresence::Any);
    DespawnRequests.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::Any);
    // A visible body still consumes a slot until its owner finishes releasing it.
    ActiveBodies.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::All);
    ActiveBodies.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    ActiveBodies.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    ActiveBodies.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UMythicActorSpawnProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_Execute);
    UWorld* World = GetWorld();
    UMythicLivingWorldSubsystem* LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        return;
    }

    const UMythicTerritoryGrid* Grid = LivingWorld->GetTerritoryGrid();
    const UMythicPersistentNPCRegistry* Registry = LivingWorld->GetPersistentNPCRegistry();
    if (!Grid || !Registry) {
        return;
    }

    const auto& PopulationPolicy = UMythicPopulationSettings::Get();

    const UMythicPartySubsystem* Party = World->GetSubsystem<UMythicPartySubsystem>();
    const auto& Observers = FMythicMassViewers::Read(*World);

    const double Now = UMythicClockSubsystem::Now(*World);
    auto* HumanoidInterest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
#if WITH_GAMEPLAY_DEBUGGER
    const bool bHasWatches = FMythicLivingWorldDecisionHistory::HasWatches(*World);
    const auto FindWatch = [&](FMassEntityHandle Entity) -> TSharedPtr<FMythicLivingWorldDecisionHistory> {
        const auto* Identity = bHasWatches ? EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity) : nullptr;
        return Identity ? FMythicLivingWorldDecisionHistory::Find(*World, Identity->GetEntityId()) : nullptr;
    };
#endif
    const auto ReleaseBody = [&](FMassEntityHandle Entity, AMythicNPCCharacter* Actor) {
        // Until archiving and unequipping both succeed the Mass entity keeps its body and admission.
        if (!LivingWorld->ReleaseEmbodiedActor(Entity, Actor, EMythicBodyRelease::RememberPose)) return false;
        Context.Defer().RemoveTag<FMythicCognitiveTag>(Entity);
        if (FMythicSignificanceFragment* Significance =
                EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity)) {
#if WITH_GAMEPLAY_DEBUGGER
            FMythicWatchedDecision Decision(FindWatch(Entity), FMythicWatchedDecision::ESystem::Admission,
                *Significance, TEXT("Released body and cleared its admission"));
#endif
            if (Significance->Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Significance->Tier = EMythicSignificanceTier::Tier1_Reactive;
            }
            Significance->BodyAdmissionStage = EMythicBodyAdmissionStage::None;
            Significance->BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::None;
        }
        RetryAfter.Remove(Entity);
        return true;
    };

    struct FReleaseRequest {
        FMassEntityHandle Entity;
        bool bDead;
    };
    FMemMark AdmissionScratch(FMemStack::Get());
    TArray<FReleaseRequest, TMemStackAllocator<>> Despawns;
    DespawnRequests.ForEachEntityChunk(Context, [&Despawns](FMassExecutionContext& Chunk) {
        const bool bDead = Chunk.DoesArchetypeHaveTag<FMythicDeadTag>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            Despawns.Add({Chunk.GetEntity(Index), bDead});
        }
    });
    const auto* NpcViews = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    int32 RemainingPeople = PopulationPolicy.Spawner.MaxDespawnsPerTick;
    int32 RemainingCreatures = PopulationPolicy.Ecology.MaxCreatureSpawnsPerTick;
    for (const auto [Entity, bDead] : Despawns) {
        AMythicNPCCharacter* Actor = LivingWorld->FindEmbodiedActor(Entity);
        auto* Retirement = EntityManager.GetFragmentDataPtr<FMythicEncounterRetirementFragment>(Entity);
        auto* Release = EntityManager.GetFragmentDataPtr<FMythicBodyReleaseFragment>(Entity);
        const auto* Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        if (Actor && !World->bIsTearingDown && !(Retirement && bDead)) {
            if (bDead && Release && Release->NextObserverCheck > Now) continue;
            if (!bDead && Release && !Retirement) {
                const auto& Sig = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
                const bool bNear = PopulationPolicy.Significance.bProximityForcesEmbodiment &&
                    Observers.NearestSquared(Actor->GetActorLocation(), PopulationPolicy.BodyRetentionMarginCells * Grid->GetCellSize()) < TNumericLimits<double>::Max();
                const bool bDemand = bNear || !UMythicSignificanceProcessor::QualifiesForDemotion(
                    Sig.Score, PopulationPolicy.Significance.DemotionThreshold, PopulationPolicy.Significance.SignificanceHysteresisMargin)
                    || UMythicSignificanceProcessor::HasActiveBodyUse(Actor)
                    || (Party && Party->IsCompanionEntity(Entity));
                const auto Action = Release->Evaluate(Now, bDemand);
                if (Action == EMythicBodyReleaseCheck::Cancel) {
                    Context.Defer().RemoveFragment<FMythicBodyReleaseFragment>(Entity);
                    Context.Defer().RemoveTag<FMythicActorDespawnRequestTag>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
                    if (auto Watch = FindWatch(Entity)) Watch->Record(TEXT("Body release"), TEXT("Cancelled pending release: authoritative demand returned"));
#endif
                    continue;
                }
                if (Action == EMythicBodyReleaseCheck::Wait) continue;
            }
            if (Retirement && Retirement->NextObserverCheck > Now) {
                continue;
            }
            const UCapsuleComponent* Capsule = Actor->GetCapsuleComponent();
            if (Capsule && MythicPlacement::IsObserved(World, Actor->GetActorLocation(),
                    Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(), Actor)) {
                if (Retirement) {
                    Retirement->NextObserverCheck = Now + PopulationPolicy.BodyVisibilityCheckInterval;
                } else if (Release) {
                    Release->NextObserverCheck = Now + PopulationPolicy.BodyVisibilityCheckInterval;
                }
                continue;
            }
        }

        if (bDead) {
            if (NpcViews && NpcViews->Lingers(Entity)) continue;
            int32& Remaining = EntityManager.DoesEntityHaveElement<FMythicCreatureTag>(Entity) ? RemainingCreatures : RemainingPeople;
            if (Remaining <= 0 || PendingBodies.Contains(Entity) || (Party && Party->IsCompanionEntity(Entity))
                || LivingWorld->TryRetireEntityIdentity(Identity->GetEntityId()) != EMythicEntityRetirementResult::Tombstoned
                || !LivingWorld->ReleaseEmbodiedActor(Entity, Actor)) {
                continue;
            }
            if (auto* SocialGraph = LivingWorld->GetSocialGraph()) {
                TArray<FMassEntityHandle> Connections;
                SocialGraph->RemoveAllEdges(Entity, Connections);
            }
            RetryAfter.Remove(Entity);
            Context.Defer().DestroyEntity(Entity);
            --Remaining;
            continue;
        }

        if (Retirement) {
            const EMythicEntityRetirementResult Result = Identity ? LivingWorld->TryRetireEntityIdentity(Identity->GetEntityId())
                : EMythicEntityRetirementResult::RejectedInvalid;
            if (Result != EMythicEntityRetirementResult::RetainedByDurableReference) {
                if (Actor) {
                    Actor->Destroy();
                }
                LivingWorld->UnregisterEmbodiedActor(Entity);
                RetryAfter.Remove(Entity);
                Context.Defer().DestroyEntity(Entity);
                continue;
            }
            Context.Defer().RemoveTag<FMythicEncounterEntityTag>(Entity);
            Context.Defer().RemoveFragment<FMythicEncounterRetirementFragment>(Entity);
        }
        if (!ReleaseBody(Entity, Actor)) continue;
        Context.Defer().RemoveTag<FMythicActorDespawnRequestTag>(Entity);
        if (Release) Context.Defer().RemoveFragment<FMythicBodyReleaseFragment>(Entity);
    }

    const bool bReviewCapacity = Now >= NextCapacityReview || !Despawns.IsEmpty() || LastViewerCount != Observers.NumPlayers();
    if (bReviewCapacity) {
        NextCapacityReview = Now + PopulationPolicy.ResidentExchangeInterval;
        LastViewerCount = Observers.NumPlayers();
    }
    int32 WaitingForCapacity = 0;
    const auto* Decisions = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    TArray<FSpawnRequest, TMemStackAllocator<>> Requests;
    const bool bCheckOutstanding = !PendingBodies.IsEmpty() || !RetryAfter.IsEmpty();
    TSet<FMassEntityHandle, DefaultKeyFuncs<FMassEntityHandle>, FAdmissionSetAllocator> LiveRequests;
    FAdmissionAnchors LocalLivestockAnchors;
    FAdmissionAnchors PendingLivestockAnchors;
    int32 LivestockRequests = 0;
    bool bHasNearHumanoidRequest = false;
    SpawnRequests.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Fights = Chunk.GetFragmentView<FMythicNpcFightFragment>();
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Creatures = Chunk.GetFragmentView<FMythicCreatureFragment>();
        auto Significance = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
        const bool bCreature = Chunk.DoesArchetypeHaveTag<FMythicCreatureTag>();
        const bool bDebugPed = Chunk.DoesArchetypeHaveTag<FMythicDebugPedTag>();
        const bool bReleasing = Chunk.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            const FMythicIdentityFragment& Identity = Identities[Index];
            FMythicSignificanceFragment& Sig = Significance[Index];
            if (!bReviewCapacity && !bReleasing && Sig.BodyAdmissionBlocker == EMythicBodyAdmissionBlocker::BodyBudget
                && !PendingBodies.Contains(Entity)) {
                if (bCheckOutstanding) LiveRequests.Add(Entity);
                ++WaitingForCapacity;
                continue;
            }
#if WITH_GAMEPLAY_DEBUGGER
            FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.GetEntityId()) : nullptr,
                FMythicWatchedDecision::ESystem::Admission, Sig, TEXT("Checked pending spawn request"));
#endif
            Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::None;
            const bool bKnown = Registry->ContainsEntityIdentity(Identity.GetEntityId());
            // Combat must see the projected agent before proximity can claim its body.
            const auto *Fight = Fights.IsEmpty() ? nullptr : &Fights[Index];
            const bool bMassCombat = !Fight || (Fight->Reach > 0.f && !Fight->bAssessed)
                || Fight->bHostile || Fight->Opponent.IsValid() || Now < Fight->RememberUntil;
            if (!bKnown || LivingWorld->FindEmbodiedActor(Entity) || LivingWorld->HasHuskDemand(Entity) || bReleasing
                || bMassCombat) {
#if WITH_GAMEPLAY_DEBUGGER
                if (Decision.History) {
                    Decision.History->Record(TEXT("Body admission"), !bKnown
                        ? TEXT("Cancelled spawn: identity absent from registry") : LivingWorld->FindEmbodiedActor(Entity)
                        ? TEXT("Cancelled spawn: body already registered") : bReleasing
                        ? TEXT("Cancelled spawn: release pending") : TEXT("Mass owns the combat decision"));
                }
                Decision.Reason = nullptr;
#endif
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }

            UClass* Class = bCreature
                ? LivingWorld->FindCreatureEmbodimentClass(Creatures.IsValidIndex(Index) ? Creatures[Index].SpeciesId : 0)
                : LivingWorld->GetRoleBodyClass();
            if (!Class || (bDebugPed && !Identity.bHasSpawnOverride)) {
                Sig.BodyAdmissionStage = bCreature && !Class ? EMythicBodyAdmissionStage::NoSpeciesBody
                                                              : EMythicBodyAdmissionStage::InvalidBody;
                if (!Class) {
                    Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::NoBodyClass;
                }
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }

            const float LivestockRadius = !bDebugPed && Creatures.IsValidIndex(Index) ? Creatures[Index].LivestockRadius : 0.0f;
            const bool bLivestock = LivestockRadius > 0.0f && Identity.bHasSpawnOverride;
            FTransform Resting;
            const bool bHasResting = !bDebugPed && !bCreature && HumanoidInterest &&
                HumanoidInterest->GetRestingPlacement(Entity, Identity.GetEntityId(), Identity.Cell, Resting);
            const bool bUseAnchor = bLivestock || bDebugPed || (!bCreature && Identity.bHasSpawnOverride &&
                Grid->WorldToCell(Identity.SpawnOverridePos) == Identity.Cell);
            const FVector Home = bHasResting ? Resting.GetLocation() :
                (bUseAnchor ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell));
            int32 Viewer;
            const double Nearest = Observers.NearestSquared(Home, Grid->GetCellSize(), &Viewer);
            if (Nearest == TNumericLimits<double>::Max() && !(Party && Party->IsCompanionEntity(Entity))) {
                Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::None;
                Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::NoViewerInRange;
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }
            if (bCheckOutstanding) LiveRequests.Add(Entity);
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = nullptr; // The ranked admission pass publishes the result for this request.
#endif
            const bool bHasPendingBody = PendingBodies.Contains(Entity);
            bHasNearHumanoidRequest |= !bDebugPed && !bCreature && FMythicResidentAdmission::IsNear(Nearest, Grid->GetCellSize());
            if (bLivestock && Nearest < TNumericLimits<double>::Max()) {
                ++LivestockRequests;
                LocalLivestockAnchors.Add(Home);
                if (bHasPendingBody) {
                    PendingLivestockAnchors.Add(Home);
                }
            }
            const bool bEngaged = Decisions && Decisions->GetEngagements().Holds(Identity.GetEntityId());
            Requests.Add({Entity, Identity, Class, bCreature, bDebugPed, bHasPendingBody, LivestockRadius, {Nearest, Viewer, bEngaged}});
        }
    });

    for (auto It = PendingBodies.CreateIterator(); It; ++It) {
        if (!LiveRequests.Contains(It.Key())) {
            if (LivingWorld->ReleaseEmbodiedActor(It.Key(), It.Value().Actor.Get())) It.RemoveCurrent();
        }
    }
    for (auto It = RetryAfter.CreateIterator(); It; ++It) {
        if (!LiveRequests.Contains(It.Key())) {
            It.RemoveCurrent();
        }
    }

    TRACE_COUNTER_SET(MythicAdmissionDemand, Requests.Num() + WaitingForCapacity);
    if (Requests.IsEmpty()) {
        TRACE_COUNTER_SET(MythicAdmissionTime, 0);
        return;
    }
    const auto Limits = FMythicAdmissionLimits::Resolve(World->GetNetMode(), Observers);
    if (!Limits.Microseconds) return;
    Admission.Begin(Limits, Observers.All().Num());
    int32 ActiveHumanoids = 0;
    int32 ActiveDebugPeds = 0;
    int32 NearbyLivestockBodies = 0;
    FMythicCreatureBodyBudget CreatureBudget;
    TArray<FResidentBodyCandidate, TInlineAllocator<32>> ResidentCandidates;
    CreatureBudget.MaxBodies = Limits.Species;
    TArray<FCreatureBodyCandidate, TInlineAllocator<16>> CreatureCandidates;
    TMap<FVector, int32, FAdmissionSetAllocator> LivestockBodiesByAnchor;
    ActiveBodies.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const bool bCreature = Chunk.DoesArchetypeHaveTag<FMythicCreatureTag>();
        const bool bDebugPed = Chunk.DoesArchetypeHaveTag<FMythicDebugPedTag>();
        const bool bReleasing = Chunk.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>() || Chunk.DoesArchetypeHaveTag<FMythicDeadTag>();
        const auto Creatures = Chunk.GetFragmentView<FMythicCreatureFragment>();
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            AMythicNPCCharacter* Actor = LivingWorld->FindEmbodiedActor(Entity);
            if (!Actor) {
                continue;
            }
            if (bDebugPed) {
                ++ActiveDebugPeds;
                continue;
            }
            int32 Viewer;
            const double Distance = Observers.NearestSquared(Actor->GetActorLocation(), PopulationPolicy.BodyRetentionMarginCells * Grid->GetCellSize(), &Viewer);
            Admission.Occupy(Viewer, bCreature);
            if (!bCreature) {
                ++ActiveHumanoids;
                if (bHasNearHumanoidRequest && Identities.IsValidIndex(Index) && !bReleasing) {
                    const auto& Id = Identities[Index].GetEntityId();
                    const auto* Record = Registry->FindIdentityRecord(Id);
                    if (Record && Record->Provenance == EMythicEntityIdentityProvenance::SettlementPopulation
                        && Record->Retention == EMythicEntityIdentityRetention::None
                        && FMythicResidentAdmission::CanExchange(0., Distance, Grid->GetCellSize())) {
                        ResidentCandidates.Add({Entity, Actor, Id, Distance, Viewer});
                    }
                }
                continue;
            }

            const bool bLivestock = Creatures.IsValidIndex(Index) && Creatures[Index].IsDomestic();
            const bool bHasHome = bLivestock && Identities.IsValidIndex(Index) && Identities[Index].bHasSpawnOverride;
            const FVector Home = bHasHome ? Identities[Index].SpawnOverridePos : Actor->GetActorLocation();
            if (bLivestock) {
                ++CreatureBudget.LivestockBodies;
                if (bHasHome) {
                    ++LivestockBodiesByAnchor.FindOrAdd(Home);
                }
                if (bHasHome && Observers.NearestSquared(Home, Grid->GetCellSize()) < TNumericLimits<double>::Max()) {
                    ++NearbyLivestockBodies;
                    LocalLivestockAnchors.Add(Home);
                }
            } else {
                ++CreatureBudget.WildBodies;
            }
            if (LivestockRequests > 0 && (!bLivestock || bHasHome) && !bReleasing
                && !IsValid(Actor->GetEngagedTarget()) && !(Party && Party->IsCompanionEntity(Entity))) {
                CreatureCandidates.Add({Entity, Actor, Distance, Home, bLivestock, Viewer});
            }
        }
    });
    const int32 LivestockDemand = LivestockRequests + NearbyLivestockBodies;
    CreatureBudget.ReservedLivestock = FMythicCreatureBodyBudget::ComputeLivestockReserve(
        CreatureBudget.MaxBodies, LivestockDemand, LocalLivestockAnchors.Num());
    const int32 LivestockAnchorLimit = FMythicCreatureBodyBudget::ComputeLivestockAnchorLimit(
        CreatureBudget.ReservedLivestock, LocalLivestockAnchors.Num());
    int32 ExcessLivestockBodies = 0;
    for (const auto& Entry : LivestockBodiesByAnchor) {
        ExcessLivestockBodies += FMath::Max(0, Entry.Value - LivestockAnchorLimit);
    }
    const bool bPrioritizeLivestock = CreatureBudget.LivestockBodies < CreatureBudget.ReservedLivestock
        || LocalLivestockAnchors.Num() > 1;
    TArray<const FSpawnRequest*, TMemStackAllocator<>> Ranked;
    Ranked.Reserve(Requests.Num());
    for (auto& Request : Requests) {
        if (Request.bHasPendingBody) Admission.AddPending(Request.Rank.Viewer);
        if (bPrioritizeLivestock && Request.LivestockRadius > 0.f) {
            const int32 Occupied = LivestockBodiesByAnchor.FindRef(Request.Identity.SpawnOverridePos);
            Request.UnfilledPlaces = FMath::Max(0, LivestockAnchorLimit - Occupied);
        }
        Ranked.Add(&Request);
    }
    Ranked.Sort([](const FSpawnRequest& A, const FSpawnRequest& B) {
        if (A.Rank.bEngaged != B.Rank.bEngaged) return A.Rank.bEngaged;
        if (A.bHasPendingBody != B.bHasPendingBody) {
            return A.bHasPendingBody;
        }
        if (A.bDebugPed != B.bDebugPed) {
            return A.bDebugPed;
        }
        if (A.UnfilledPlaces != B.UnfilledPlaces) return A.UnfilledPlaces > B.UnfilledPlaces;
        if (A.Rank.DistanceSquared != B.Rank.DistanceSquared) return A.Rank < B.Rank;
        return A.Identity.GetEntityId().GetAuthorityGuid() < B.Identity.GetEntityId().GetAuthorityGuid();
    });
    CreatureCandidates.Sort([](const FCreatureBodyCandidate& A, const FCreatureBodyCandidate& B) {
        return A.ViewerDistanceSquared < B.ViewerDistanceSquared;
    });
    const auto ReclaimResidentSlot = [&](double IncomingDistanceSquared, int32 Viewer) {
        if (NextResidentExchange > Now || ResidentCandidates.IsEmpty() ||
            !FMythicResidentAdmission::IsNear(IncomingDistanceSquared, Grid->GetCellSize())) return false;
        NextResidentExchange = Now + PopulationPolicy.ResidentExchangeInterval;
        ResidentCandidates.Sort([](const FResidentBodyCandidate& A, const FResidentBodyCandidate& B) {
            if (A.ViewerDistanceSquared != B.ViewerDistanceSquared) return A.ViewerDistanceSquared > B.ViewerDistanceSquared;
            return A.EntityId.GetAuthorityGuid() < B.EntityId.GetAuthorityGuid();
        });
        const int32 Count = FMath::Min(PopulationPolicy.MaxResidentVisibilityChecks, ResidentCandidates.Num());
        for (int32 Index = 0; Index < Count; ++Index) {
            const auto& Candidate = ResidentCandidates[ResidentCandidateCursor++ % ResidentCandidates.Num()];
            const auto* Body = Candidate.Body;
            const auto* Capsule = Body->GetCapsuleComponent();
            if (!Capsule || !UMythicMassHumanoidInterestSubsystem::CanReleaseIdleBody(*Body) ||
                (Party && (Party->IsCompanionEntity(Candidate.Entity) || Party->ReferencesEntityIdentity(Candidate.EntityId))) ||
                LivingWorld->IsLeaderOrShopOwner(Candidate.EntityId) ||
                MythicPlacement::IsObserved(World, Body->GetActorLocation(), Capsule->GetScaledCapsuleRadius(),
                    Capsule->GetScaledCapsuleHalfHeight(), Body)) continue;

            if (Admission.LocalFull(Viewer, false) && Viewer != Candidate.Viewer) continue;
            if (!ReleaseBody(Candidate.Entity, Candidate.Body)) continue;
            Admission.Release(Candidate.Viewer, false);
            --ActiveHumanoids;
            ResidentCandidateCursor = 0;
            TRACE_COUNTER_INCREMENT(MythicResidentBodyExchanges);
#if WITH_GAMEPLAY_DEBUGGER
            if (auto Watch = FindWatch(Candidate.Entity)) Watch->Record(TEXT("Body admission"), TEXT("Released concealed idle resident for a nearer body"));
#endif
            return true;
        }
        return false;
    };

    const auto ReclaimCreatureSlot = [&](bool bReclaimLivestock, int32 Viewer) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_ReclaimConcealedCreatureSlot);
        for (int32 Index = CreatureCandidates.Num() - 1; Index >= 0; --Index) {
            const FCreatureBodyCandidate Candidate = CreatureCandidates[Index];
            if ((Admission.LocalFull(Viewer, true) && Viewer != Candidate.Viewer)
                || Candidate.bLivestock != bReclaimLivestock
                || (bReclaimLivestock && LivestockBodiesByAnchor.FindRef(Candidate.LivestockAnchor) <= LivestockAnchorLimit)) {
                continue;
            }
            CreatureCandidates.RemoveAt(Index, 1, EAllowShrinking::No);
            AMythicNPCCharacter* Actor = Candidate.Actor.Get();
            const UCapsuleComponent* Capsule = Actor ? Actor->GetCapsuleComponent() : nullptr;
            if (!Capsule || IsValid(Actor->GetEngagedTarget()) || MythicPlacement::IsObserved(World, Actor->GetActorLocation(),
                    Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(), Actor)) {
                continue;
            }
            if (!ReleaseBody(Candidate.Entity, Actor)) continue;
            Admission.Release(Candidate.Viewer, true);
#if WITH_GAMEPLAY_DEBUGGER
            if (auto Watch = FindWatch(Candidate.Entity)) {
                Watch->Record(TEXT("Body admission"), TEXT("Reclaimed a concealed creature body to admit livestock"));
            }
#endif
            if (bReclaimLivestock) {
                --CreatureBudget.LivestockBodies;
                --LivestockBodiesByAnchor.FindChecked(Candidate.LivestockAnchor);
                --ExcessLivestockBodies;
            } else {
                --CreatureBudget.WildBodies;
            }
            return true;
        }
        return false;
    };

    const auto &PlacementPolicy = UMythicIdentitySettings::Get();
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_BodyAdmission);
    Admission.StartWork();
    int32 ValidationsRemaining = FMath::Max(1, PopulationPolicy.MaxPlacementValidationsPerTick);
    const int32 NearReturning = HumanoidInterest ? HumanoidInterest->GetNearReturningCount() : 0;
    for (const FSpawnRequest* Entry : Ranked) {
        const FSpawnRequest& Request = *Entry;
        const int32 OwnerIndex = Request.Rank.Viewer;
        const FMassEntityHandle Entity = Request.Entity;
        const FMythicIdentityFragment& Identity = Request.Identity;
        FMythicSignificanceFragment& Significance = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
        FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.GetEntityId()) : nullptr,
            FMythicWatchedDecision::ESystem::Admission, Significance, TEXT("Evaluated ranked body request"));
#endif
        const bool bLivestock = Request.LivestockRadius > 0.0f;
        const FVector& LivestockAnchor = Identity.SpawnOverridePos;
        FPendingBody* Pending = PendingBodies.Find(Entity);
        const auto ReleasePending = [&]() {
            if (!LivingWorld->ReleaseEmbodiedActor(Entity, Pending ? Pending->Actor.Get() : nullptr)) return;
            PendingBodies.Remove(Entity);
            Admission.RemovePending(OwnerIndex);
            if (bLivestock) {
                PendingLivestockAnchors.Remove(LivestockAnchor);
            }
        };
        if (bLivestock && LivestockBodiesByAnchor.FindRef(LivestockAnchor) >= LivestockAnchorLimit) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            if (Pending) {
                ReleasePending();
            }
            continue;
        }
        const bool bMayExchangeWild = bLivestock && (CreatureBudget.CanExchangeWildForLivestock()
            || (Admission.LocalFull(OwnerIndex, true) && CreatureBudget.WildBodies > 0
                && CreatureBudget.LivestockBodies < CreatureBudget.ReservedLivestock));
        const bool bMayExchangeLivestock = bLivestock && LocalLivestockAnchors.Num() > 1
            && CreatureBudget.WildBodies + CreatureBudget.LivestockBodies == CreatureBudget.MaxBodies
            && ExcessLivestockBodies > 0;
        const double* Deferred = RetryAfter.Find(Entity);
        if (Deferred && *Deferred > Now) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::RetryCooldown;
            continue;
        }

        AMythicNPCCharacter* Actor = Pending ? Pending->Actor.Get() : nullptr;
        if (Pending && (!Actor || Pending->Cell != Identity.Cell || Now - Pending->PreparedAt >= PopulationPolicy.BodyPreparationTimeout)) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = !Actor ? TEXT("Prepared actor expired") : Pending->Cell != Identity.Cell
                ? TEXT("Entity left its prepared cell") : TEXT("Body preparation timed out");
#endif
            ReleasePending();
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::RetryCooldown;
            continue;
        }

        const bool bNearResident = FMythicResidentAdmission::IsNear(Request.Rank.DistanceSquared, Grid->GetCellSize());
        const bool bMayExchangeResident = !Request.bCreature && !Request.bDebugPed && !ResidentCandidates.IsEmpty()
            && ActiveHumanoids <= Limits.Modular && (ActiveHumanoids == Limits.Modular || Admission.LocalFull(OwnerIndex, false)) && bNearResident;
        const int32 Active = Request.bCreature ? CreatureBudget.WildBodies + CreatureBudget.LivestockBodies : ActiveHumanoids;
        const bool bAtPlayerLimit = Admission.Full(OwnerIndex, Request.bCreature, Active);
        const bool bOrdinaryBudgetFull = Request.bCreature
            ? (bAtPlayerLimit || !CreatureBudget.CanAdmit(bLivestock)) && !bMayExchangeWild && !bMayExchangeLivestock
            : (bAtPlayerLimit || !FMythicResidentAdmission::HasRefillSlot(ActiveHumanoids, Limits.Modular, NearReturning, bNearResident)) && !bMayExchangeResident;
        if (Request.bDebugPed ? ActiveDebugPeds >= MythicPedFactory::MaxEmbodiedDebugPeds : bOrdinaryBudgetFull) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }
        if (bMayExchangeResident && (NextResidentExchange > Now || (!Pending && !PendingBodies.IsEmpty()))) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }

        const bool bNeedsPreparation = !Actor;
        const auto AlreadyRendered = [&](const APlayerController& Viewer, const FVector& Center) {
            return !Request.bCreature && !Request.bDebugPed && HumanoidInterest
                && HumanoidInterest->IsRestingRepresentationConfirmed(Entity, Identity.GetEntityId(), Identity.Cell, Center, Viewer, Actor);
        };
        if (bNeedsPreparation) {
            if (ValidationsRemaining <= 0 || PendingBodies.Num() >= Limits.Pending || Admission.PendingFull(OwnerIndex)
                || (bLivestock && PendingLivestockAnchors.Contains(LivestockAnchor))) {
                Significance.BodyAdmissionBlocker = ValidationsRemaining <= 0 ? EMythicBodyAdmissionBlocker::PlacementBudget
                                                                               : EMythicBodyAdmissionBlocker::PreparationBudget;
                continue;
            }
            if (!Admission.CanWork(OwnerIndex)) {
                Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyWorkBudget;
                continue;
            }
            --ValidationsRemaining;
            if (Significance.BodyPlacementAttempts != MAX_uint8) {
                ++Significance.BodyPlacementAttempts;
            }
        }

        UClass* Class = Request.Class;
        FMythicPlacementParams Params = MakePlacementParams(PlacementPolicy, Class);
        Params.IdentitySeed = GetTypeHash(Identity.GetEntityId());
        if (bNeedsPreparation) {
            FTransform SpawnTransform;
            EMythicSpawnPlacementResult Placement = EMythicSpawnPlacementResult::NavigationUnavailable;
            bool bPlaced = false;
            const bool bHasRestingPlacement = !Request.bDebugPed && (Request.bCreature
                ? World->GetSubsystem<UMythicMassWildlifeSubsystem>()->GetRestingPlacement(Entity, Identity.Cell, SpawnTransform)
                : World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()->GetRestingPlacement(Entity, Identity.GetEntityId(), Identity.Cell, SpawnTransform));
            if (bHasRestingPlacement) {
                Params.bRequireOutdoorSpace = !bLivestock;
                Placement = MythicPlacement::CheckPreparedSpawn(World, Params, SpawnTransform.GetLocation(), nullptr,
                    [&](const APlayerController& Viewer) { return AlreadyRendered(Viewer, SpawnTransform.GetLocation()); });
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
                MythicPopulationProbe::RecordResidentPlacement(*World, Entity, Identity, Params, SpawnTransform.GetLocation(), nullptr, Placement);
#endif
                bPlaced = Placement == EMythicSpawnPlacementResult::Ready;
                if (!bPlaced && Placement != EMythicSpawnPlacementResult::Observed) {
                    if (Request.bCreature) {
                        World->GetSubsystem<UMythicMassWildlifeSubsystem>()->Forget(Entity);
                    } else {
                        World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()->Forget(Entity);
                    }
                }
            } else if (Request.bDebugPed) {
                Params = MythicPlacement::MakeFixedAnchorParams(Params, Identity.SpawnOverridePos);
                Params.bRequireConcealment = false;
                bPlaced = MythicPlacement::FindValidSpawn(World, Params, SpawnTransform, &Placement);
                if (bPlaced && FVector::DistSquared2D(Identity.SpawnOverridePos, SpawnTransform.GetLocation())
                        > FMath::Square(PlacementPolicy.FixedAnchorHorizontalTolerance)) {
                    bPlaced = false;
                    Placement = EMythicSpawnPlacementResult::NavigationUnavailable;
                }
            } else if (Identity.bHasSpawnOverride) {
                FMythicPlacementParams Site = Params;
                Site.CellCenterXY = Identity.SpawnOverridePos;
                Site.ScatterRadius = bLivestock ? Request.LivestockRadius : 0.0f;
                Site.NavExtent.Z = PlacementPolicy.GroundNavExtentZ;
                Site.RetryBudget = bLivestock ? Params.RetryBudget : 1;
                Site.bRequireOutdoorSpace = false;
                if (bLivestock) {
                    Site.NavExtent.X = PlacementPolicy.LivestockNavExtent;
                    Site.NavExtent.Y = PlacementPolicy.LivestockNavExtent;
                    Site.bAllowAlternateAnchor = false;
                    Site.bRequireReachability = true;
                }
                bPlaced = MythicPlacement::FindValidSpawn(World, Site, SpawnTransform, &Placement);
                if (bPlaced && bLivestock && FVector::DistSquared2D(Identity.SpawnOverridePos, SpawnTransform.GetLocation())
                        > FMath::Square(Request.LivestockRadius)) {
                    bPlaced = false;
                    Placement = EMythicSpawnPlacementResult::NavigationUnavailable;
                }
                Params.bRequireOutdoorSpace = !bPlaced;
            }
            if (!bPlaced && !bHasRestingPlacement && !bLivestock && !Request.bDebugPed) {
                Params.CellCenterXY = Grid->CellToWorld(Identity.Cell);
                Params.bFindOutdoorGround = true;
                Params.ScatterRadius = FMath::Min(PlacementPolicy.SpawnScatterRadius, PlacementPolicy.MaxScatterCells * Grid->GetCellSize());
                bPlaced = MythicPlacement::FindValidSpawn(World, Params, SpawnTransform, &Placement);
            }
            if (!bPlaced) {
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = TEXT("Spawn placement rejected the candidate locations");
#endif
                Significance.BodyAdmissionStage = AdmissionStage(Placement);
                Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
                RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
                continue;
            }

            TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_PrepareBody);
            Admission.Spend(OwnerIndex);
            Significance.LastBodyPlacementStage = EMythicBodyAdmissionStage::Preparing;
            Actor = LivingWorld->AcquireEmbodiedActor(Entity, Class, SpawnTransform.GetLocation(), SpawnTransform.Rotator());
            if (!Actor) {
                Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = TEXT("Body acquisition failed after placement");
#endif
                Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
                RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
                continue;
            }
            Pending = &PendingBodies.Add(Entity, {Actor, Identity.Cell, Now, Params.bRequireOutdoorSpace});
            Admission.AddPending(OwnerIndex);
#if WITH_GAMEPLAY_DEBUGGER
            if (Decision.History) Decision.History->Record(TEXT("Body preparation"),
                FString::Printf(TEXT("Placed hidden actor %s for preparation"), *GetNameSafe(Actor)));
#endif
            if (bLivestock) {
                PendingLivestockAnchors.Add(LivestockAnchor);
            }
        }

        const EMythicNPCBodyStatus BodyStatus = Actor->GetPreparedBodyStatus();
        if (BodyStatus == EMythicNPCBodyStatus::Pending) {
            Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::Preparing;
            continue;
        }
        if (BodyStatus == EMythicNPCBodyStatus::Ready &&
            (bNeedsPreparation ? Admission.OutOfTime() : !Admission.CanWork(OwnerIndex))) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyWorkBudget;
            continue;
        }
        Params.bRequireOutdoorSpace = Pending->bRequireOutdoorSpace;
        Params.bRequireConcealment &= !Request.bDebugPed;
        if (const UCapsuleComponent* Capsule = Actor->GetCapsuleComponent()) {
            Params.CapsuleRadius = Capsule->GetScaledCapsuleRadius();
            Params.CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        }
        const EMythicSpawnPlacementResult Placement =
            MythicPlacement::CheckPreparedSpawn(World, Params, Actor->GetActorLocation(), Actor,
                [&](const APlayerController& Viewer) { return AlreadyRendered(Viewer, Actor->GetActorLocation()); });
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        MythicPopulationProbe::RecordResidentPlacement(*World, Entity, Identity, Params, Actor->GetActorLocation(), Actor, Placement);
#endif
        if (BodyStatus != EMythicNPCBodyStatus::Ready || Placement != EMythicSpawnPlacementResult::Ready) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = BodyStatus != EMythicNPCBodyStatus::Ready ? TEXT("Prepared body failed readiness check")
                : TEXT("Final placement recheck rejected the prepared body");
#endif
            Significance.BodyAdmissionStage = Placement == EMythicSpawnPlacementResult::Ready ?
                EMythicBodyAdmissionStage::InvalidBody : AdmissionStage(Placement);
            Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
            ReleasePending();
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            continue;
        }
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_ActivateBody);
        if (bMayExchangeResident && !ReclaimResidentSlot(Observers.NearestSquared(Actor->GetActorLocation(), 0.f), OwnerIndex)) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }
        if (!bNeedsPreparation) {
            Admission.Spend(OwnerIndex);
        }
        if ((bMayExchangeWild || bMayExchangeLivestock)
            && !(bMayExchangeLivestock && ReclaimCreatureSlot(true, OwnerIndex)) && !(bMayExchangeWild && ReclaimCreatureSlot(false, OwnerIndex))) {
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }
        if (!LivingWorld->ActivateEmbodiedActor(Entity, Actor)) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = TEXT("Prepared body failed activation");
#endif
            Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
            Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
            ReleasePending();
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            continue;
        }

        if (Request.bCreature) {
            World->GetSubsystem<UMythicMassWildlifeSubsystem>()->Forget(Entity);
        }
#if WITH_GAMEPLAY_DEBUGGER
        Decision.Reason = TEXT("Prepared body passed final placement and activated");
#endif
        Significance.Tier = EMythicSignificanceTier::Tier2_Cognitive;
        Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::Active;
        Significance.LastBodyPlacementStage = EMythicBodyAdmissionStage::Active;
        Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
        Context.Defer().AddTag<FMythicCognitiveTag>(Entity);
        PendingBodies.Remove(Entity);
        Admission.RemovePending(OwnerIndex);
        if (!Request.bDebugPed) Admission.Occupy(OwnerIndex, Request.bCreature);
        RetryAfter.Remove(Entity);
        if (Request.bDebugPed) {
            ++ActiveDebugPeds;
        } else if (!Request.bCreature) {
            ++ActiveHumanoids;
        } else if (bLivestock) {
            ++CreatureBudget.LivestockBodies;
            ++LivestockBodiesByAnchor.FindOrAdd(LivestockAnchor);
            PendingLivestockAnchors.Remove(LivestockAnchor);
        } else {
            ++CreatureBudget.WildBodies;
        }
    }
    TRACE_COUNTER_SET(MythicCreatureBodyLivestockDemand, LivestockDemand);
    TRACE_COUNTER_SET(MythicAdmissionTime, Admission.ElapsedMicroseconds());
    if (Admission.OutOfTime()) TRACE_COUNTER_INCREMENT(MythicAdmissionExhausted);
    TRACE_COUNTER_SET(MythicCreatureBodyLivestockReserve, CreatureBudget.ReservedLivestock);
    TRACE_COUNTER_SET(MythicCreatureBodyLivestockActive, CreatureBudget.LivestockBodies);
    TRACE_COUNTER_SET(MythicCreatureBodyWildActive, CreatureBudget.WildBodies);
}
