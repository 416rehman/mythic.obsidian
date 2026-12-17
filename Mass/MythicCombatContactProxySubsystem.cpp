#include "Mass/MythicCombatContactProxySubsystem.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Actor.h"
#include "Mass/MythicNpcPresentation.h"
#include "MassEntitySubsystem.h"
#include "MassNavigationSubsystem.h"
#include "Misc/MemStack.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

bool FMythicContactProxyCandidate::NeedsContact(const FMythicContactProxySettings& Settings, bool bActive) const {
    if (!MassEntity.IsSet() || !FMath::IsFinite(SpeedSquared) || !FMath::IsFinite(ViewerDistanceSq)) return false;
    if (!bEngaged && SpeedSquared > FMath::Square(FMath::Max(0.f, Settings.StationarySpeedThresholdCmPerSec))) return false;
    const float Range = bActive ? FMath::Max(Settings.ActivationDistanceCm, Settings.DeactivationDistanceCm) : Settings.ActivationDistanceCm;
    return Settings.ActivationDistanceCm > 0.f && ViewerDistanceSq <= FMath::Square(Range);
}

FTransform FMythicContactProxyRules::ComputeProxyTransform(const FVector &Center, const float Radius,
                                                           const float HalfHeight, const FVector &MeshBoxExtent) {
    if (Center.ContainsNaN() || MeshBoxExtent.ContainsNaN()
        || !FMath::IsFinite(Radius) || !FMath::IsFinite(HalfHeight)
        || Radius <= 0.0f || HalfHeight <= 0.0f
        || MeshBoxExtent.X <= UE_KINDA_SMALL_NUMBER
        || MeshBoxExtent.Y <= UE_KINDA_SMALL_NUMBER
        || MeshBoxExtent.Z <= UE_KINDA_SMALL_NUMBER) {
        return FTransform(Center.ContainsNaN() ? FVector::ZeroVector : Center);
    }
    const FVector Scale(
        static_cast<double>(Radius) / MeshBoxExtent.X,
        static_cast<double>(Radius) / MeshBoxExtent.Y,
        static_cast<double>(HalfHeight) / MeshBoxExtent.Z);
    return FTransform(FQuat::Identity, Center, Scale);
}

void UMythicCombatContactProxySubsystem::Deinitialize() {
    ActiveSlots.Reset();
    CachedMassSubsystem = nullptr;
    CachedNavigationSubsystem = nullptr;
    CachedPlayerRegistry = nullptr;
    CachedActionEventSubsystem = nullptr;
    CachedPresentationRegistry = nullptr;
    CachedMeshExtent = FVector::ZeroVector;
    CachedMeshPath.Reset();
    // World teardown already owns its actors and may have removed the world context.
    if (IsValid(ProxyActor) && !GetWorld()->bIsTearingDown) ProxyActor->Destroy();
    ProxyISM = nullptr;
    ProxyActor = nullptr;
    Super::Deinitialize();
}

const AActor *UMythicCombatContactProxySubsystem::FindProxyActor(const UWorld &World) {
    const UMythicCombatContactProxySubsystem *Subsystem = World.GetSubsystem<UMythicCombatContactProxySubsystem>();
    return Subsystem ? Subsystem->GetProxyActor() : nullptr;
}

const AActor *UMythicCombatContactProxySubsystem::GetProxyActor() const {
    return ProxyActor.Get();
}

const UInstancedStaticMeshComponent *UMythicCombatContactProxySubsystem::GetProxyComponent() const {
    return ProxyISM.Get();
}

void UMythicCombatContactProxySubsystem::ResolveWorldSubsystems(FMythicCombatWorldServices &OutServices) {
    const UWorld *World = GetWorld();
    if (!World) {
        OutServices = {};
        return;
    }
    if (!IsValid(CachedMassSubsystem)) {
        CachedMassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
    }
    if (!IsValid(CachedNavigationSubsystem)) {
        CachedNavigationSubsystem = World->GetSubsystem<UMassNavigationSubsystem>();
    }
    if (!IsValid(CachedPlayerRegistry)) {
        CachedPlayerRegistry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    }
    if (!IsValid(CachedActionEventSubsystem)) {
        CachedActionEventSubsystem = World->GetSubsystem<UMythicActionEventSubsystem>();
    }
    if (!IsValid(CachedPresentationRegistry)) {
        CachedPresentationRegistry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    }
    OutServices.Mass = CachedMassSubsystem.Get();
    OutServices.Navigation = CachedNavigationSubsystem.Get();
    OutServices.Players = CachedPlayerRegistry.Get();
    OutServices.Events = CachedActionEventSubsystem.Get();
    OutServices.Presentation = CachedPresentationRegistry.Get();
    OutServices.ProxyActor = ProxyActor.Get();
}

bool UMythicCombatContactProxySubsystem::GetProxyTransform(const FMassEntityHandle Entity, FTransform &OutTransform) const {
    const FProxySlot *Slot = ActiveSlots.Find(Entity);
    if (!Slot || !ProxyISM) {
        return false;
    }
    const int32 InstanceIndex = ProxyISM->GetInstanceIndexForId(Slot->InstanceId);
    return InstanceIndex != INDEX_NONE && ProxyISM->GetInstanceTransform(InstanceIndex, OutTransform, true);
}

bool UMythicCombatContactProxySubsystem::ResolveEntityFromHit(const FHitResult &Hit, FMassEntityHandle &OutMassEntity,
                                                              FMythicEntityId &OutEntityId) const {
    OutMassEntity = {};
    OutEntityId = {};
    if (!ProxyISM || Hit.GetComponent() != ProxyISM.Get() || Hit.Item == INDEX_NONE) {
        return false;
    }
    for (const TPair<FMassEntityHandle, FProxySlot> &Pair : ActiveSlots) {
        if (Pair.Value.EntityId.IsValid() && ProxyISM->GetInstanceIndexForId(Pair.Value.InstanceId) == Hit.Item) {
            OutMassEntity = Pair.Key;
            OutEntityId = Pair.Value.EntityId;
            return true;
        }
    }
    return false;
}

void UMythicCombatContactProxySubsystem::BindNpcMovement(APawn& Body) const {
    // These instances block the player. Other NPCs already see their neighbours in the Mass obstacle grid.
    if (ProxyActor && !Body.IsPlayerControlled()) Body.MoveIgnoreActorAdd(ProxyActor);
}

bool UMythicCombatContactProxySubsystem::PrepareProxyActor(const FMythicContactProxySettings &Settings) {
    UWorld *World = GetWorld();
    if (!World) {
        return false;
    }
    const FSoftObjectPath RequestedPath = Settings.ProxyMesh.ToSoftObjectPath();
    if (!RequestedPath.IsValid()) {
        return false;
    }
    UStaticMesh* Mesh = Settings.ProxyMesh.Get();
    if (!Mesh || RequestedPath != CachedMeshPath || CachedMeshExtent.IsNearlyZero()) {
        if (!Mesh) Mesh = Settings.ProxyMesh.LoadSynchronous();
        if (!Mesh) {
            return false;
        }
        const FVector Extent = Mesh->GetBoundingBox().GetExtent();
        if (Extent.X <= UE_KINDA_SMALL_NUMBER || Extent.Y <= UE_KINDA_SMALL_NUMBER || Extent.Z <= UE_KINDA_SMALL_NUMBER) {
            return false;
        }
        CachedMeshExtent = Extent;
        CachedMeshPath = RequestedPath;
        if (ProxyISM) {
            ProxyISM->SetStaticMesh(Mesh);
        }
    }

    if (!IsValid(ProxyActor)) {
        FActorSpawnParameters SpawnParams;
        SpawnParams.ObjectFlags |= RF_Transient;
        ProxyActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
        if (!ProxyActor) {
            return false;
        }
        ProxyActor->SetCanBeDamaged(false);
        ProxyActor->SetActorHiddenInGame(true);

        ProxyISM = NewObject<UInstancedStaticMeshComponent>(ProxyActor, TEXT("MythicContactProxyISM"));
        if (!ProxyISM) {
            ProxyActor->Destroy();
            ProxyActor = nullptr;
            return false;
        }
        ProxyActor->SetRootComponent(ProxyISM);
        ProxyISM->SetStaticMesh(Mesh);
        ProxyISM->SetMobility(EComponentMobility::Movable);
        ProxyISM->SetGenerateOverlapEvents(false);
        ProxyISM->SetCanEverAffectNavigation(false);
        ProxyISM->SetCastShadow(false);
        ProxyISM->SetHiddenInGame(true);
        ProxyISM->SetVisibility(false);
        ProxyISM->SetCollisionProfileName(UCollisionProfile::Pawn_ProfileName);
        ProxyISM->RegisterComponent();
        if (const auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>()) {
            for (const auto& Pair : Living->GetEmbodiedActors()) {
                if (auto* Body = Pair.Value.Get()) BindNpcMovement(*Body);
            }
        }
    }

    return IsValid(ProxyISM);
}

void UMythicCombatContactProxySubsystem::PredictContacts(const FMythicMassViewers& Viewers,
        const FMythicContactProxySettings& Settings, float Range) {
    FMemMark Mark(FMemStack::Get());
    TArray<FMythicContactProxyCandidate, TMemStackAllocator<>> Candidates;
    const auto* World = GetWorld();
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Views) {
        SyncCandidates({}, Settings);
        return;
    }
    const auto* Mounts = World->GetSubsystem<UMythicNpcPresentationSubsystem>();
    const double Now = UMythicClockSubsystem::Now(*World);
    for (const auto& Viewer : Viewers.All()) {
        if (!Viewer.bTracksBody) continue;
        Views->GatherNearby(Viewer.Location, Range, Nearby);
        for (const auto Entity : Nearby) {
            const auto* View = Views->Find(Entity);
            if (!View) continue;
            const auto& Frame = View->Frame;
            if (Frame.IsSite() || !Frame.ContactRadius || !Frame.ContactHalfHeight || Views->HasCorpse(Frame.Instance)
                || Frame.Events.HasKind(EMythicMassRowEventKind::Death) || (Mounts && Mounts->IsRidden(Frame.Instance))) continue;

            const auto Shape = View->ContactAt(Now);
            const float DistanceSq = FVector::DistSquaredXY(Shape.Center, Viewer.Location);
            Candidates.Add({Entity, {}, Shape.Center, Shape.Radius, Shape.HalfHeight, DistanceSq,
                Frame.Motion.bEngaged, FMath::Square(float(Frame.Motion.Speed))});
        }
    }
    SyncCandidates(Candidates, Settings);
}

void UMythicCombatContactProxySubsystem::SyncCandidates(TConstArrayView<FMythicContactProxyCandidate> Candidates,
                                                        const FMythicContactProxySettings &Settings) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_SyncContactProxies);

    const float MoveThreshold = FMath::Max(0.f, Settings.TransformUpdateThresholdCm);
    bool bPrepared = false;
    for (const auto& Candidate : Candidates) {
        auto* Existing = ActiveSlots.Find(Candidate.MassEntity);
        if (!Candidate.NeedsContact(Settings, Existing != nullptr)) continue;
        if (!bPrepared) {
            if (!PrepareProxyActor(Settings)) break;
            bPrepared = true;
        }
        auto& Slot = Existing ? *Existing : ActiveSlots.Add(Candidate.MassEntity);
        Slot.bSeen = true;
        Slot.EntityId = Candidate.EntityId;
        const bool bActive = Existing && ProxyISM->IsValidId(Slot.InstanceId);
        if (bActive && Candidate.Center.Equals(Slot.LastCenter, MoveThreshold)
            && Candidate.Radius == Slot.LastRadius && Candidate.HalfHeight == Slot.LastHalfHeight) continue;

        const FTransform Transform = FMythicContactProxyRules::ComputeProxyTransform(
            Candidate.Center, Candidate.Radius, Candidate.HalfHeight, CachedMeshExtent);
        if (bActive) {
            ProxyISM->UpdateInstanceTransformById(Slot.InstanceId, Transform, true, true);
        } else {
            Slot.InstanceId = ProxyISM->AddInstanceById(Transform, true);
        }
        Slot.LastCenter = Candidate.Center;
        Slot.LastRadius = Candidate.Radius;
        Slot.LastHalfHeight = Candidate.HalfHeight;
    }

    FMemMark Mark(FMemStack::Get());
    TArray<FPrimitiveInstanceId, TMemStackAllocator<>> Retired;
    for (auto It = ActiveSlots.CreateIterator(); It; ++It) {
        auto& Slot = It.Value();
        if (Slot.bSeen) {
            Slot.bSeen = false;
            continue;
        }
        if (ProxyISM && ProxyISM->IsValidId(Slot.InstanceId)) Retired.Add(Slot.InstanceId);
        It.RemoveCurrent();
    }
    if (!Retired.IsEmpty()) ProxyISM->RemoveInstancesById(Retired, false);
}
