#include "Mass/MythicCombatContactProxySubsystem.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MassEntitySubsystem.h"
#include "MassNavigationSubsystem.h"
#include "Misc/MemStack.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

bool FMythicContactProxyRules::ShouldHaveProxy(const bool bHydrated, const bool bDead, const bool bEngaged,
                                               const float SpeedSquared, const float StationarySpeedThreshold,
                                               const float ViewerDistSquared, const float ActivationDist,
                                               const float DeactivationDist, const bool bCurrentlyActive) {
    if (bHydrated || bDead || ActivationDist <= 0.0f
        || !FMath::IsFinite(SpeedSquared) || !FMath::IsFinite(ViewerDistSquared)) {
        return false;
    }
    const float MaxStationarySpeedSq = FMath::Square(FMath::Max(0.0f, StationarySpeedThreshold));
    if (!bEngaged && SpeedSquared > MaxStationarySpeedSq) {
        return false;
    }
    const float EffectiveRange = bCurrentlyActive ? FMath::Max(ActivationDist, DeactivationDist) : ActivationDist;
    return ViewerDistSquared <= FMath::Square(EffectiveRange);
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
    CachedCollisionProfile = NAME_None;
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
        if (ProxyISM->GetInstanceIndexForId(Pair.Value.InstanceId) == Hit.Item) {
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
    if (RequestedPath != CachedMeshPath || CachedMeshExtent.IsNearlyZero()) {
        UStaticMesh *Mesh = Settings.ProxyMesh.LoadSynchronous();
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
        ProxyISM->SetStaticMesh(Settings.ProxyMesh.LoadSynchronous());
        ProxyISM->SetMobility(EComponentMobility::Movable);
        ProxyISM->SetGenerateOverlapEvents(false);
        ProxyISM->SetCanEverAffectNavigation(false);
        ProxyISM->SetCastShadow(false);
        ProxyISM->SetHiddenInGame(true);
        ProxyISM->SetVisibility(false);
        ProxyISM->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        CachedCollisionProfile = Settings.CollisionProfileName.IsNone()
            ? UCollisionProfile::Pawn_ProfileName
            : Settings.CollisionProfileName;
        ProxyISM->SetCollisionProfileName(CachedCollisionProfile);
        ProxyISM->RegisterComponent();
        if (const auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>()) {
            for (const auto& Pair : Living->GetEmbodiedActors()) {
                if (auto* Body = Pair.Value.Get()) BindNpcMovement(*Body);
            }
        }
    }
    else if (ProxyISM) {
        const FName TargetProfile = Settings.CollisionProfileName.IsNone()
            ? UCollisionProfile::Pawn_ProfileName
            : Settings.CollisionProfileName;
        if (CachedCollisionProfile != TargetProfile) {
            CachedCollisionProfile = TargetProfile;
            ProxyISM->SetCollisionProfileName(TargetProfile);
        }
    }

    return IsValid(ProxyISM);
}

void UMythicCombatContactProxySubsystem::SyncCandidates(TConstArrayView<FMythicContactProxyCandidate> Candidates,
                                                        const FMythicContactProxySettings &Settings) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_SyncContactProxies);

    if (Settings.MaxActiveProxies <= 0 || Candidates.IsEmpty()) {
        if (ProxyISM && !ActiveSlots.IsEmpty()) {
            ProxyISM->ClearInstances();
            ActiveSlots.Reset();
        }
        return;
    }

    FMemMark Mark(FMemStack::Get());
    TArray<int32, TMemStackAllocator<>> EligibleIndices;
    EligibleIndices.Reserve(Candidates.Num());
    for (int32 Index = 0; Index < Candidates.Num(); ++Index) {
        const FMythicContactProxyCandidate &Cand = Candidates[Index];
        if (!Cand.MassEntity.IsSet()) {
            continue;
        }
        const bool bCurrentlyActive = ActiveSlots.Contains(Cand.MassEntity);
        if (FMythicContactProxyRules::ShouldHaveProxy(Cand.bHydrated, Cand.bDead, Cand.bEngaged, Cand.SpeedSquared,
                                                      Settings.StationarySpeedThresholdCmPerSec, Cand.ViewerDistanceSq,
                                                      Settings.ActivationDistanceCm, Settings.DeactivationDistanceCm,
                                                      bCurrentlyActive)) {
            EligibleIndices.Add(Index);
        }
    }

    if (EligibleIndices.IsEmpty()) {
        if (ProxyISM && !ActiveSlots.IsEmpty()) {
            ProxyISM->ClearInstances();
            ActiveSlots.Reset();
        }
        return;
    }

    EligibleIndices.Sort([&Candidates](const int32 A, const int32 B) {
        const FMythicContactProxyCandidate &CandA = Candidates[A];
        const FMythicContactProxyCandidate &CandB = Candidates[B];
        if (!FMath::IsNearlyEqual(CandA.ViewerDistanceSq, CandB.ViewerDistanceSq)) {
            return CandA.ViewerDistanceSq < CandB.ViewerDistanceSq;
        }
        return CandA.MassEntity.AsNumber() < CandB.MassEntity.AsNumber();
    });

    if (EligibleIndices.Num() > Settings.MaxActiveProxies) {
        EligibleIndices.SetNum(Settings.MaxActiveProxies);
    }

    if (!PrepareProxyActor(Settings)) {
        return;
    }

    TSet<FMassEntityHandle, DefaultKeyFuncs<FMassEntityHandle>, TInlineSetAllocator<64>> DesiredSet;
    DesiredSet.Reserve(EligibleIndices.Num());
    for (const int32 Index : EligibleIndices) {
        DesiredSet.Add(Candidates[Index].MassEntity);
    }

    TArray<FPrimitiveInstanceId, TMemStackAllocator<>> RemoveIds;
    TArray<FMassEntityHandle, TMemStackAllocator<>> RemoveEntities;
    for (const TPair<FMassEntityHandle, FProxySlot> &Pair : ActiveSlots) {
        if (!DesiredSet.Contains(Pair.Key) || !ProxyISM->IsValidId(Pair.Value.InstanceId)) {
            if (ProxyISM->IsValidId(Pair.Value.InstanceId)) {
                RemoveIds.Add(Pair.Value.InstanceId);
            }
            RemoveEntities.Add(Pair.Key);
        }
    }

    if (!RemoveIds.IsEmpty()) {
        ProxyISM->RemoveInstancesById(RemoveIds, false);
    }
    for (const FMassEntityHandle Entity : RemoveEntities) {
        ActiveSlots.Remove(Entity);
    }

    const float MoveThreshold = FMath::Max(0.0f, Settings.TransformUpdateThresholdCm);
    for (const int32 Index : EligibleIndices) {
        const FMythicContactProxyCandidate &Cand = Candidates[Index];
        const FTransform ProxyTransform = FMythicContactProxyRules::ComputeProxyTransform(
            Cand.Center, Cand.Radius, Cand.HalfHeight, CachedMeshExtent);

        if (FProxySlot *Existing = ActiveSlots.Find(Cand.MassEntity)) {
            Existing->EntityId = Cand.EntityId;
            if (!Cand.Center.Equals(Existing->LastCenter, MoveThreshold)
                || !FMath::IsNearlyEqual(Cand.Radius, Existing->LastRadius, UE_KINDA_SMALL_NUMBER)
                || !FMath::IsNearlyEqual(Cand.HalfHeight, Existing->LastHalfHeight, UE_KINDA_SMALL_NUMBER)) {
                ProxyISM->UpdateInstanceTransformById(Existing->InstanceId, ProxyTransform, true, true);
                Existing->LastCenter = Cand.Center;
                Existing->LastRadius = Cand.Radius;
                Existing->LastHalfHeight = Cand.HalfHeight;
            }
        }
        else {
            FProxySlot &Slot = ActiveSlots.Add(Cand.MassEntity);
            Slot.InstanceId = ProxyISM->AddInstanceById(ProxyTransform, true);
            Slot.EntityId = Cand.EntityId;
            Slot.LastCenter = Cand.Center;
            Slot.LastRadius = Cand.Radius;
            Slot.LastHalfHeight = Cand.HalfHeight;
        }
    }
}
