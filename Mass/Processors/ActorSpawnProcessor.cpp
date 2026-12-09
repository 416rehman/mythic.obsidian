#include "Mass/Processors/ActorSpawnProcessor.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Party/PartySubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassExecutionContext.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr int32 MaxPendingBodies = 8;
constexpr double BodyPreparationTimeout = 5.0;

struct FSpawnRequest {
    FMassEntityHandle Entity;
    FMythicIdentityFragment Identity;
    bool bCreature = false;
    double ViewerDistanceSquared = TNumericLimits<double>::Max();
};

struct FSpawnObserver {
    FVector Location;
    float PreparationDistance;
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

FMythicPlacementParams MakePlacementParams(const UMythicLivingWorldSettings& Settings, const UClass* Class) {
    FMythicPlacementParams Params;
    Params.ScatterRadius = Settings.SpawnScatterRadius;
    Params.NavExtent = Settings.NavProjectionExtent;
    Params.bRequireReachability = Settings.bRequireReachability;
    Params.RetryBudget = Settings.SpawnRetryBudget;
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
    SpawnRequests.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    SpawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    SpawnRequests.AddTagRequirement<FMythicActorSpawnRequestTag>(EMassFragmentPresence::All);
    DespawnRequests.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    DespawnRequests.AddTagRequirement<FMythicActorDespawnRequestTag>(EMassFragmentPresence::All);
    ActiveBodies.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::All);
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
        UClass* Candidate = Settings->EmbodiedCreatureClass.LoadSynchronous();
        if (AMythicCreatureCharacter::CanUseEmbodimentClass(Candidate)) {
            CreatureClass = Candidate;
        }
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

    TArray<FMassEntityHandle> Despawns;
    DespawnRequests.ForEachEntityChunk(Context, [&Despawns](FMassExecutionContext& Chunk) {
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            Despawns.Add(Chunk.GetEntity(Index));
        }
    });
    for (const FMassEntityHandle Entity : Despawns) {
        AMythicNPCCharacter* Actor = LivingWorld->FindEmbodiedActor(Entity);
        if (Actor) {
            const UCapsuleComponent* Capsule = Actor->GetCapsuleComponent();
            if (Capsule && MythicPlacement::IsObserved(World, Actor->GetActorLocation(),
                    Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(), Actor)) {
                continue;
            }
        }
        Context.Defer().RemoveTag<FMythicActorDespawnRequestTag>(Entity);
        Context.Defer().RemoveTag<FMythicCognitiveTag>(Entity);
        if (FMythicSignificanceFragment* Significance =
                EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity)) {
            if (Significance->Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Significance->Tier = EMythicSignificanceTier::Tier1_Reactive;
            }
            Significance->BodyAdmissionStage = EMythicBodyAdmissionStage::None;
        }
        LivingWorld->ReleaseEmbodiedActor(Entity, Actor);
        RetryAfter.Remove(Entity);
    }

    TArray<FSpawnRequest> Requests;
    TSet<FMassEntityHandle> LiveRequests;
    SpawnRequests.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        auto Significance = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
        const bool bCreature = Chunk.DoesArchetypeHaveTag<FMythicCreatureTag>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            const FMythicIdentityFragment& Identity = Identities[Index];
            if (!Registry->ContainsEntityIdentity(Identity.EntityId) || Registry->IsPermaDead(Identity.EntityId)
                || LivingWorld->FindEmbodiedActor(Entity) || Despawns.Contains(Entity)) {
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }

            if (bCreature ? !CreatureClass : !HumanoidClass) {
                Significance[Index].BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }

            const FVector CellCenter = Grid->CellToWorld(Identity.Cell);
            double Nearest = TNumericLimits<double>::Max();
            for (const FSpawnObserver& Observer : Observers) {
                const double Distance = FVector::DistSquared2D(Observer.Location, CellCenter);
                if (Distance <= FMath::Square(Observer.PreparationDistance + Grid->GetCellSize())) {
                    Nearest = FMath::Min(Nearest, Distance);
                }
            }
            if (Nearest == TNumericLimits<double>::Max() && !(Party && Party->IsCompanionEntity(Entity))) {
                Significance[Index].BodyAdmissionStage = EMythicBodyAdmissionStage::None;
                Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
                continue;
            }
            LiveRequests.Add(Entity);
            Requests.Add({Entity, Identity, bCreature, Nearest});
        }
    });

    for (auto It = PendingBodies.CreateIterator(); It; ++It) {
        if (!LiveRequests.Contains(It.Key())) {
            LivingWorld->ReleaseEmbodiedActor(It.Key(), It.Value().Actor.Get());
            It.RemoveCurrent();
        }
    }
    for (auto It = RetryAfter.CreateIterator(); It; ++It) {
        if (!LiveRequests.Contains(It.Key())) {
            It.RemoveCurrent();
        }
    }

    Requests.StableSort([](const FSpawnRequest& A, const FSpawnRequest& B) {
        return A.ViewerDistanceSquared < B.ViewerDistanceSquared;
    });

    if (Requests.IsEmpty()) {
        return;
    }
    int32 ActiveHumanoids = 0;
    int32 ActiveCreatures = 0;
    ActiveBodies.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const bool bCreature = Chunk.DoesArchetypeHaveTag<FMythicCreatureTag>();
        int32& Count = bCreature ? ActiveCreatures : ActiveHumanoids;
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            if (LivingWorld->FindEmbodiedActor(Chunk.GetEntity(Index))) {
                ++Count;
            }
        }
    });

    const double Now = World->GetTimeSeconds();
    int32 ValidationsRemaining = FMath::Max(1, Settings->MaxPlacementValidationsPerTick);
    for (const FSpawnRequest& Request : Requests) {
        const FMassEntityHandle Entity = Request.Entity;
        const FMythicIdentityFragment& Identity = Request.Identity;
        FMythicSignificanceFragment& Significance = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
        const int32 Capacity = Request.bCreature ? Settings->MaxCreatureActors : Settings->MaxEmbodiedActors;
        int32& Active = Request.bCreature ? ActiveCreatures : ActiveHumanoids;
        if (Active >= Capacity) {
            continue;
        }

        const double* Deferred = RetryAfter.Find(Entity);
        if (Deferred && *Deferred > Now) {
            continue;
        }

        UClass* Class = Request.bCreature ? CreatureClass.Get() : HumanoidClass.Get();
        FMythicPlacementParams Params = MakePlacementParams(*Settings, Class);
        FPendingBody* Pending = PendingBodies.Find(Entity);
        AMythicNPCCharacter* Actor = Pending ? Pending->Actor.Get() : nullptr;
        if (Pending && (!Actor || Pending->Cell != Identity.Cell || Now - Pending->PreparedAt >= BodyPreparationTimeout)) {
            LivingWorld->ReleaseEmbodiedActor(Entity, Actor);
            PendingBodies.Remove(Entity);
            RetryAfter.Add(Entity, Now + Settings->SpawnDeferCooldownSeconds);
            continue;
        }

        if (!Actor) {
            if (ValidationsRemaining <= 0 || PendingBodies.Num() >= MaxPendingBodies) {
                continue;
            }
            --ValidationsRemaining;

            FTransform SpawnTransform;
            EMythicSpawnPlacementResult Placement = EMythicSpawnPlacementResult::NavigationUnavailable;
            bool bPlaced = false;
            if (Identity.bHasSpawnOverride) {
                FMythicPlacementParams Site = Params;
                Site.CellCenterXY = Identity.SpawnOverridePos;
                Site.ScatterRadius = 0.0f;
                Site.NavExtent.Z = 350.0f;
                Site.RetryBudget = 1;
                bPlaced = MythicPlacement::FindValidSpawn(World, Site, SpawnTransform, &Placement);
            }
            if (!bPlaced) {
                Params.CellCenterXY = Grid->CellToWorld(Identity.Cell);
                Params.bFindOutdoorGround = true;
                Params.ScatterRadius = FMath::Min(Settings->SpawnScatterRadius, 1.5f * Grid->GetCellSize());
                bPlaced = MythicPlacement::FindValidSpawn(World, Params, SpawnTransform, &Placement);
            }
            if (!bPlaced) {
                Significance.BodyAdmissionStage = AdmissionStage(Placement);
                RetryAfter.Add(Entity, Now + Settings->SpawnDeferCooldownSeconds);
                continue;
            }

            Actor = LivingWorld->AcquireEmbodiedActor(Class, SpawnTransform.GetLocation(), SpawnTransform.Rotator());
            if (!Actor) {
                Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::InvalidBody;
                RetryAfter.Add(Entity, Now + Settings->SpawnDeferCooldownSeconds);
                continue;
            }
            Actor->InitializeFromMassEntity(Entity);
            PendingBodies.Add(Entity, {Actor, Identity.Cell, Now});
        }

        const EMythicNPCBodyStatus BodyStatus = Actor->GetPreparedBodyStatus();
        if (BodyStatus == EMythicNPCBodyStatus::Pending) {
            Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::Preparing;
            continue;
        }
        const EMythicSpawnPlacementResult Placement =
            MythicPlacement::CheckPreparedSpawn(World, Params, Actor->GetActorLocation(), Actor);
        if (BodyStatus != EMythicNPCBodyStatus::Ready || Placement != EMythicSpawnPlacementResult::Ready
            || !Actor->ActivatePreparedEmbodiment()) {
            Significance.BodyAdmissionStage = Placement == EMythicSpawnPlacementResult::Ready ?
                EMythicBodyAdmissionStage::InvalidBody : AdmissionStage(Placement);
            LivingWorld->ReleaseEmbodiedActor(Entity, Actor);
            PendingBodies.Remove(Entity);
            RetryAfter.Add(Entity, Now + Settings->SpawnDeferCooldownSeconds);
            continue;
        }

        LivingWorld->RegisterEmbodiedActor(Entity, Actor);
        Significance.Tier = EMythicSignificanceTier::Tier2_Cognitive;
        Significance.BodyAdmissionStage = EMythicBodyAdmissionStage::Active;
        Context.Defer().RemoveTag<FMythicActorSpawnRequestTag>(Entity);
        Context.Defer().AddTag<FMythicCognitiveTag>(Entity);
        PendingBodies.Remove(Entity);
        RetryAfter.Remove(Entity);
        ++Active;
    }
}
