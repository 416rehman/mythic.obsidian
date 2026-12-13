#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"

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
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassExecutionContext.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/LivingWorld/LivingWorldSettings.h"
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

namespace {
constexpr int32 MaxPendingBodies = 8;
constexpr double BodyPreparationTimeout = 5.0;
constexpr double BodyVisibilityCheckInterval = 1.0;
constexpr double ResidentExchangeInterval = .25;
constexpr int32 MaxResidentVisibilityChecks = 2;

struct FSpawnRequest {
    FMassEntityHandle Entity;
    FMythicIdentityFragment Identity;
    UClass* Class = nullptr;
    bool bCreature = false;
    bool bDebugPed = false;
    bool bHasPendingBody = false;
    float LivestockRadius = 0.0f;
    double ViewerDistanceSquared = TNumericLimits<double>::Max();
};

struct FSpawnObserver {
    FVector Location;
    float PreparationDistance;
};

struct FCreatureBodyCandidate {
    FMassEntityHandle Entity;
    TWeakObjectPtr<AMythicNPCCharacter> Actor;
    double ViewerDistanceSquared = 0.0;
    FVector LivestockAnchor = FVector::ZeroVector;
    bool bLivestock = false;
};

struct FResidentBodyCandidate {
    FMassEntityHandle Entity;
    AMythicNPCCharacter* Body;
    FMythicEntityId EntityId;
    double ViewerDistanceSquared;
};

double GetNearestViewerDistanceSquared(const FVector& Location, TConstArrayView<FSpawnObserver> Observers, float ExtraRange) {
    double Nearest = TNumericLimits<double>::Max();
    for (const FSpawnObserver& Observer : Observers) {
        const double Distance = FVector::DistSquared2D(Observer.Location, Location);
        if (Distance <= FMath::Square(Observer.PreparationDistance + ExtraRange)) {
            Nearest = FMath::Min(Nearest, Distance);
        }
    }
    return Nearest;
}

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
    SpawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    SpawnRequests.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    SpawnRequests.AddTagRequirement<FMythicActorSpawnRequestTag>(EMassFragmentPresence::All);
    DespawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    DespawnRequests.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    DespawnRequests.AddRequirement<FMythicBodyReleaseFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    DespawnRequests.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    DespawnRequests.AddTagRequirement<FMythicActorDespawnRequestTag>(EMassFragmentPresence::Any);
    DespawnRequests.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::Any);
    // A visible body still consumes a slot until its owner finishes releasing it.
    ActiveBodies.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::All);
    ActiveBodies.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    ActiveBodies.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UMythicActorSpawnProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_Execute);
    UWorld* World = GetWorld();
    UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    UMythicLivingWorldSubsystem* LivingWorld = GameInstance
        ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        return;
    }

    const UMythicLivingWorldSettings* Settings = LivingWorld->GetSettings();
    const UMythicTerritoryGrid* Grid = LivingWorld->GetTerritoryGrid();
    const UMythicPersistentNPCRegistry* Registry = LivingWorld->GetPersistentNPCRegistry();
    if (!Settings || !Grid || !Registry) {
        return;
    }

    if (!bClassesResolved) {
        bClassesResolved = true;
        HumanoidClass = Settings->EmbodiedNPCClass.LoadSynchronous();
    }

    const UMythicPartySubsystem* Party = World->GetSubsystem<UMythicPartySubsystem>();
    TArray<FSpawnObserver, TInlineAllocator<4>> Observers;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const APlayerController* Controller = It->Get();
        const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
        if (Pawn) {
            Observers.Add({Pawn->GetActorLocation(), MythicPlacement::GetPreparationDistance(*Pawn)});
        }
    }

    const double Now = World->GetTimeSeconds();
    auto* HumanoidInterest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
#if WITH_GAMEPLAY_DEBUGGER
    const bool bHasWatches = FMythicLivingWorldDecisionHistory::HasWatches(*World);
    const auto FindWatch = [&](FMassEntityHandle Entity) -> TSharedPtr<FMythicLivingWorldDecisionHistory> {
        const auto* Identity = bHasWatches ? EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity) : nullptr;
        return Identity ? FMythicLivingWorldDecisionHistory::Find(*World, Identity->EntityId) : nullptr;
    };
#endif
    const auto ReleaseBody = [&](FMassEntityHandle Entity, AMythicNPCCharacter* Actor) {
        // Until archiving and unequipping both succeed the Mass entity keeps its body and admission.
        if (Actor && !Actor->RetireResidentInventory()) return false;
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
        if (auto* Creature = Cast<AMythicCreatureCharacter>(Actor)) {
            World->GetSubsystem<UMythicMassWildlifeSubsystem>()->Remember(Entity, *Creature);
        } else if (Actor) {
            World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()->Remember(Entity, *Actor);
        }
        LivingWorld->ReleaseEmbodiedActor(Entity, Actor);
        RetryAfter.Remove(Entity);
        return true;
    };

    struct FReleaseRequest {
        FMassEntityHandle Entity;
        bool bDead;
    };
    TArray<FReleaseRequest, TInlineAllocator<MaxPendingBodies>> Despawns;
    DespawnRequests.ForEachEntityChunk(Context, [&Despawns](FMassExecutionContext& Chunk) {
        const bool bDead = Chunk.DoesArchetypeHaveTag<FMythicDeadTag>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            Despawns.Add({Chunk.GetEntity(Index), bDead});
        }
    });
    int32 RemainingPeople = Settings->MaxDespawnsPerTick;
    int32 RemainingCreatures = Settings->MaxCreatureSpawnsPerTick;
    for (const auto [Entity, bDead] : Despawns) {
        AMythicNPCCharacter* Actor = LivingWorld->FindEmbodiedActor(Entity);
        auto* Retirement = EntityManager.GetFragmentDataPtr<FMythicEncounterRetirementFragment>(Entity);
        auto* Release = EntityManager.GetFragmentDataPtr<FMythicBodyReleaseFragment>(Entity);
        const auto* Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        if (Actor && !World->bIsTearingDown && !(Retirement && bDead)) {
            if (bDead && Release && Release->NextObserverCheck > Now) continue;
            if (!bDead && Release && !Retirement) {
                const auto& Sig = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
                const bool bNear = Settings->bProximityForcesEmbodiment &&
                    GetNearestViewerDistanceSquared(Actor->GetActorLocation(), Observers, 2.0f * Grid->GetCellSize()) < TNumericLimits<double>::Max();
                const bool bDemand = bNear || !UMythicSignificanceProcessor::QualifiesForDemotion(
                    Sig.Score, Settings->DemotionThreshold, Settings->SignificanceHysteresisMargin)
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
                    Retirement->NextObserverCheck = Now + BodyVisibilityCheckInterval;
                } else if (Release) {
                    Release->NextObserverCheck = Now + BodyVisibilityCheckInterval;
                }
                continue;
            }
        }

        if (bDead) {
            int32& Remaining = EntityManager.DoesEntityHaveElement<FMythicCreatureTag>(Entity) ? RemainingCreatures : RemainingPeople;
            if (Remaining <= 0 || PendingBodies.Contains(Entity) || (Party && Party->IsCompanionEntity(Entity))
                || LivingWorld->TryRetireEntityIdentity(Identity->EntityId) != EMythicEntityRetirementResult::Tombstoned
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
            const EMythicEntityRetirementResult Result = Identity ? LivingWorld->TryRetireEntityIdentity(Identity->EntityId)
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

    TArray<FSpawnRequest> Requests;
    TSet<FMassEntityHandle> LiveRequests;
    TSet<FVector> LocalLivestockAnchors;
    TSet<FVector> PendingLivestockAnchors;
    int32 LivestockRequests = 0;
    bool bHasNearHumanoidRequest = false;
    SpawnRequests.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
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
#if WITH_GAMEPLAY_DEBUGGER
            FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.EntityId) : nullptr,
                FMythicWatchedDecision::ESystem::Admission, Sig, TEXT("Checked pending spawn request"));
#endif
            Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::None;
            const bool bKnown = Registry->ContainsEntityIdentity(Identity.EntityId);
            if (!bKnown || LivingWorld->FindEmbodiedActor(Entity) || bReleasing) {
#if WITH_GAMEPLAY_DEBUGGER
                if (Decision.History) {
                    Decision.History->Record(TEXT("Body admission"), !bKnown
                        ? TEXT("Cancelled spawn: identity absent from registry") : LivingWorld->FindEmbodiedActor(Entity)
                        ? TEXT("Cancelled spawn: body already registered") : TEXT("Cancelled spawn: release pending"));
                }
                Decision.Reason = nullptr;
#endif
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }

            UClass* Class = bCreature
                ? LivingWorld->FindCreatureEmbodimentClass(Creatures.IsValidIndex(Index) ? Creatures[Index].SpeciesId : 0)
                : HumanoidClass.Get();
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
                HumanoidInterest->GetRestingPlacement(Entity, Identity.EntityId, Identity.Cell, Resting);
            const bool bUseAnchor = bLivestock || bDebugPed || (!bCreature && Identity.bHasSpawnOverride &&
                Grid->WorldToCell(Identity.SpawnOverridePos) == Identity.Cell);
            const FVector Home = bHasResting ? Resting.GetLocation() :
                (bUseAnchor ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell));
            const double Nearest = GetNearestViewerDistanceSquared(Home, Observers, Grid->GetCellSize());
            if (Nearest == TNumericLimits<double>::Max() && !(Party && Party->IsCompanionEntity(Entity))) {
                Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::None;
                Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::NoViewerInRange;
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }
            LiveRequests.Add(Entity);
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
            Requests.Add({Entity, Identity, Class, bCreature, bDebugPed, bHasPendingBody, LivestockRadius, Nearest});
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

    if (Requests.IsEmpty()) {
        return;
    }
    int32 ActiveHumanoids = 0;
    int32 ActiveDebugPeds = 0;
    int32 NearbyLivestockBodies = 0;
    FMythicCreatureBodyBudget CreatureBudget;
    TArray<FResidentBodyCandidate, TInlineAllocator<32>> ResidentCandidates;
    CreatureBudget.MaxBodies = Settings->MaxCreatureActors;
    TArray<FCreatureBodyCandidate, TInlineAllocator<16>> CreatureCandidates;
    TMap<FVector, int32> LivestockBodiesByAnchor;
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
            if (!bCreature) {
                ++ActiveHumanoids;
                if (bHasNearHumanoidRequest && Identities.IsValidIndex(Index) && !bReleasing) {
                    const auto& Id = Identities[Index].EntityId;
                    const auto* Record = Registry->FindIdentityRecord(Id);
                    const double Distance = GetNearestViewerDistanceSquared(Actor->GetActorLocation(), Observers, 2.f * Grid->GetCellSize());
                    if (Record && Record->Provenance == EMythicEntityIdentityProvenance::SettlementPopulation
                        && Record->Retention == EMythicEntityIdentityRetention::None
                        && FMythicResidentAdmission::CanExchange(0., Distance, Grid->GetCellSize())) {
                        ResidentCandidates.Add({Entity, Actor, Id, Distance});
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
                if (bHasHome && GetNearestViewerDistanceSquared(Home, Observers, Grid->GetCellSize()) < TNumericLimits<double>::Max()) {
                    ++NearbyLivestockBodies;
                    LocalLivestockAnchors.Add(Home);
                }
            } else {
                ++CreatureBudget.WildBodies;
            }
            if (LivestockRequests > 0 && (!bLivestock || bHasHome) && !bReleasing
                && !IsValid(Actor->GetEngagedTarget()) && !(Party && Party->IsCompanionEntity(Entity))) {
                CreatureCandidates.Add({Entity, Actor, GetNearestViewerDistanceSquared(Actor->GetActorLocation(), Observers, Grid->GetCellSize()),
                                        Home, bLivestock});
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
    Requests.StableSort([&](const FSpawnRequest& A, const FSpawnRequest& B) {
        if (A.bHasPendingBody != B.bHasPendingBody) {
            return A.bHasPendingBody;
        }
        if (A.bDebugPed != B.bDebugPed) {
            return A.bDebugPed;
        }
        const bool bFarmA = A.LivestockRadius > 0.0f && LivestockBodiesByAnchor.FindRef(A.Identity.SpawnOverridePos) < LivestockAnchorLimit;
        const bool bFarmB = B.LivestockRadius > 0.0f && LivestockBodiesByAnchor.FindRef(B.Identity.SpawnOverridePos) < LivestockAnchorLimit;
        if (bPrioritizeLivestock && bFarmA != bFarmB) {
            return bFarmA;
        }
        if (bPrioritizeLivestock && bFarmA && bFarmB) {
            const int32 CountA = LivestockBodiesByAnchor.FindRef(A.Identity.SpawnOverridePos);
            const int32 CountB = LivestockBodiesByAnchor.FindRef(B.Identity.SpawnOverridePos);
            if (CountA != CountB) {
                return CountA < CountB;
            }
        }
        if (A.ViewerDistanceSquared != B.ViewerDistanceSquared) return A.ViewerDistanceSquared < B.ViewerDistanceSquared;
        return A.Identity.EntityId.GetAuthorityGuid() < B.Identity.EntityId.GetAuthorityGuid();
    });
    CreatureCandidates.Sort([](const FCreatureBodyCandidate& A, const FCreatureBodyCandidate& B) {
        return A.ViewerDistanceSquared < B.ViewerDistanceSquared;
    });
    const auto ReclaimResidentSlot = [&](double IncomingDistanceSquared) {
        if (NextResidentExchange > Now || ResidentCandidates.IsEmpty() ||
            !FMythicResidentAdmission::IsNear(IncomingDistanceSquared, Grid->GetCellSize())) return false;
        NextResidentExchange = Now + ResidentExchangeInterval;
        ResidentCandidates.Sort([](const FResidentBodyCandidate& A, const FResidentBodyCandidate& B) {
            if (A.ViewerDistanceSquared != B.ViewerDistanceSquared) return A.ViewerDistanceSquared > B.ViewerDistanceSquared;
            return A.EntityId.GetAuthorityGuid() < B.EntityId.GetAuthorityGuid();
        });
        const int32 Count = FMath::Min(MaxResidentVisibilityChecks, ResidentCandidates.Num());
        for (int32 Index = 0; Index < Count; ++Index) {
            const auto& Candidate = ResidentCandidates[ResidentCandidateCursor++ % ResidentCandidates.Num()];
            const auto* Body = Candidate.Body;
            const auto* Capsule = Body->GetCapsuleComponent();
            if (!Capsule || !UMythicMassHumanoidInterestSubsystem::CanReleaseIdleBody(*Body) ||
                (Party && (Party->IsCompanionEntity(Candidate.Entity) || Party->ReferencesEntityIdentity(Candidate.EntityId))) ||
                LivingWorld->IsLeaderOrShopOwner(Candidate.EntityId) ||
                MythicPlacement::IsObserved(World, Body->GetActorLocation(), Capsule->GetScaledCapsuleRadius(),
                    Capsule->GetScaledCapsuleHalfHeight(), Body)) continue;

            if (!ReleaseBody(Candidate.Entity, Candidate.Body)) continue;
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

    const auto ReclaimCreatureSlot = [&](bool bReclaimLivestock) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicActorSpawn_ReclaimConcealedCreatureSlot);
        for (int32 Index = CreatureCandidates.Num() - 1; Index >= 0; --Index) {
            const FCreatureBodyCandidate Candidate = CreatureCandidates[Index];
            if (Candidate.bLivestock != bReclaimLivestock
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
    const auto &PopulationPolicy = UMythicPopulationSettings::Get();
    int32 BodyWorkRemaining = FMath::Clamp(PopulationPolicy.MaxBodyWorkPerTick, 1, MaxPendingBodies);
    int32 ValidationsRemaining = FMath::Max(1, PopulationPolicy.MaxPlacementValidationsPerTick);
    const int32 NearReturning = HumanoidInterest ? HumanoidInterest->GetNearReturningCount() : 0;
    for (const FSpawnRequest& Request : Requests) {
        const FMassEntityHandle Entity = Request.Entity;
        const FMythicIdentityFragment& Identity = Request.Identity;
        FMythicSignificanceFragment& Significance = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
        FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.EntityId) : nullptr,
            FMythicWatchedDecision::ESystem::Admission, Significance, TEXT("Evaluated ranked body request"));
#endif
        const bool bLivestock = Request.LivestockRadius > 0.0f;
        const FVector& LivestockAnchor = Identity.SpawnOverridePos;
        FPendingBody* Pending = PendingBodies.Find(Entity);
        const auto ReleasePending = [&]() {
            if (!LivingWorld->ReleaseEmbodiedActor(Entity, Pending ? Pending->Actor.Get() : nullptr)) return;
            PendingBodies.Remove(Entity);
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
        const bool bMayExchangeWild = bLivestock && CreatureBudget.CanExchangeWildForLivestock();
        const bool bMayExchangeLivestock = bLivestock && LocalLivestockAnchors.Num() > 1
            && CreatureBudget.WildBodies + CreatureBudget.LivestockBodies == CreatureBudget.MaxBodies
            && ExcessLivestockBodies > 0;
        const double* Deferred = RetryAfter.Find(Entity);
        if (Deferred && *Deferred > Now) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::RetryCooldown;
            continue;
        }

        UClass* Class = Request.Class;
        FMythicPlacementParams Params = MakePlacementParams(PlacementPolicy, Class);
        Params.IdentitySeed = GetTypeHash(Identity.EntityId);
        AMythicNPCCharacter* Actor = Pending ? Pending->Actor.Get() : nullptr;
        if (Pending && (!Actor || Pending->Cell != Identity.Cell || Now - Pending->PreparedAt >= BodyPreparationTimeout)) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = !Actor ? TEXT("Prepared actor expired") : Pending->Cell != Identity.Cell
                ? TEXT("Entity left its prepared cell") : TEXT("Body preparation timed out");
#endif
            ReleasePending();
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::RetryCooldown;
            continue;
        }

        const bool bNearResident = FMythicResidentAdmission::IsNear(Request.ViewerDistanceSquared, Grid->GetCellSize());
        const bool bMayExchangeResident = !Request.bCreature && !Request.bDebugPed && !ResidentCandidates.IsEmpty()
            && ActiveHumanoids == Settings->MaxEmbodiedActors && bNearResident;
        const bool bOrdinaryBudgetFull = Request.bCreature
            ? !CreatureBudget.CanAdmit(bLivestock) && !bMayExchangeWild && !bMayExchangeLivestock
            : !FMythicResidentAdmission::HasRefillSlot(ActiveHumanoids, Settings->MaxEmbodiedActors, NearReturning, bNearResident) && !bMayExchangeResident;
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
                && HumanoidInterest->IsRestingRepresentationConfirmed(Entity, Identity.EntityId, Identity.Cell, Center, Viewer, Actor);
        };
        if (bNeedsPreparation) {
            if (ValidationsRemaining <= 0 || PendingBodies.Num() >= MaxPendingBodies
                || (bLivestock && PendingLivestockAnchors.Contains(LivestockAnchor))) {
                Significance.BodyAdmissionBlocker = ValidationsRemaining <= 0 ? EMythicBodyAdmissionBlocker::PlacementBudget
                                                                               : EMythicBodyAdmissionBlocker::PreparationBudget;
                continue;
            }
            if (BodyWorkRemaining <= 0) {
                Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyWorkBudget;
                continue;
            }
            --ValidationsRemaining;
            if (Significance.BodyPlacementAttempts != MAX_uint8) {
                ++Significance.BodyPlacementAttempts;
            }

            FTransform SpawnTransform;
            EMythicSpawnPlacementResult Placement = EMythicSpawnPlacementResult::NavigationUnavailable;
            bool bPlaced = false;
            const bool bHasRestingPlacement = !Request.bDebugPed && (Request.bCreature
                ? World->GetSubsystem<UMythicMassWildlifeSubsystem>()->GetRestingPlacement(Entity, Identity.Cell, SpawnTransform)
                : World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()->GetRestingPlacement(Entity, Identity.EntityId, Identity.Cell, SpawnTransform));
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
            --BodyWorkRemaining;
            Significance.LastBodyPlacementStage = EMythicBodyAdmissionStage::Preparing;
            Actor = LivingWorld->AcquireEmbodiedActor(Class, SpawnTransform.GetLocation(), SpawnTransform.Rotator());
            if (!Actor) {
                Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = TEXT("Body acquisition failed after placement");
#endif
                Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
                RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
                continue;
            }
            Actor->InitializeFromMassEntity(Entity);
            Pending = &PendingBodies.Add(Entity, {Actor, Identity.Cell, Now, Params.bRequireOutdoorSpace});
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
        if (!bNeedsPreparation && BodyStatus == EMythicNPCBodyStatus::Ready && BodyWorkRemaining <= 0) {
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
        if (bMayExchangeResident && !ReclaimResidentSlot(GetNearestViewerDistanceSquared(Actor->GetActorLocation(), Observers, 0.f))) {
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }
        if (!bNeedsPreparation) {
            --BodyWorkRemaining;
        }
        if ((bMayExchangeWild || bMayExchangeLivestock)
            && !(bMayExchangeLivestock && ReclaimCreatureSlot(true)) && !(bMayExchangeWild && ReclaimCreatureSlot(false))) {
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            Significance.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::BodyBudget;
            continue;
        }
        if (!Actor->ActivatePreparedEmbodiment()) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = TEXT("Prepared body failed activation");
#endif
            Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
            Significance.LastBodyPlacementStage = Significance.BodyAdmissionStage;
            ReleasePending();
            RetryAfter.Add(Entity, Now + PlacementPolicy.SpawnDeferCooldownSeconds);
            continue;
        }

        LivingWorld->RegisterEmbodiedActor(Entity, Actor);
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
    TRACE_COUNTER_SET(MythicCreatureBodyLivestockReserve, CreatureBudget.ReservedLivestock);
    TRACE_COUNTER_SET(MythicCreatureBodyLivestockActive, CreatureBudget.LivestockBodies);
    TRACE_COUNTER_SET(MythicCreatureBodyWildActive, CreatureBudget.WildBodies);
}
