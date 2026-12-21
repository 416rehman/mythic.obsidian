#include "GAS/Combat/MythicCombatQueryResolver.h"

#include "AbilitySystemGlobals.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Resources/MythicResourceISM.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

FMythicCombatSight::FMythicCombatSight(const UWorld& InWorld)
    : FMythicCombatSight(InWorld, UMythicCombatContactProxySubsystem::FindProxyActor(InWorld), nullptr) {}

FMythicCombatSight::FMythicCombatSight(const UWorld& InWorld, const AActor* Proxy, const AActor* Source)
    : World(InWorld), Params(SCENE_QUERY_STAT(MythicCombatLOS), false, Source) {
    if (Proxy) Params.AddIgnoredActor(Proxy);
}

bool FMythicCombatSight::Allows(const FVector& From, const FVector& To, const AActor* Target) const {
    if (From.ContainsNaN() || To.ContainsNaN()) return false;
    if (!Target) return !World.LineTraceTestByChannel(From, To, ECC_Visibility, Params);
    FHitResult Hit;
    return !World.LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, Params) || Hit.GetActor() == Target;
}

namespace {
struct FDynamicPhysicsBound {
    const UPrimitiveComponent *Component = nullptr;
    FBox Bounds = FBox(EForceInit::ForceInit);
    uint32 ChannelBit = 0u;
};
}

struct FMythicCombatQueryContext::FMassQueryRunner {
    FMassEntityQuery Query;
    TUniquePtr<FMassExecutionContext> CachedExecContext;
    const FMassEntityManager *BoundManager = nullptr;
    FMythicCombatQuerySettings Settings;
    float MaxExtraCapsulePad = 0.0f;
    TArray<FDynamicPhysicsBound, TFixedAllocator<64>> DynamicBounds;
    FBox DynamicBroadphaseBounds = FBox(EForceInit::ForceInit);
    uint32 DynamicBroadphaseMask = 0u;
    bool bHasDynamicBroadphase = false;
    mutable TArray<FOverlapResult> ScratchOverlaps;
    mutable TArray<FHitResult> ScratchPhysicsHits;
};

namespace {
const FMythicCombatQuerySettings &ConfiguredQuerySettings() {
    if (const auto *Settings = GetDefault<UMythicCombatSettings>()) return Settings->CombatQuery;
    static const FMythicCombatQuerySettings Empty;
    return Empty;
}

struct FQueryServices {
    const FMythicCombatQuerySettings &Settings;
    const FMassEntityManager *EntityManager = nullptr;
    const FNavigationObstacleHashGrid2D *ObstacleGrid = nullptr;
    const MythicCombat::FLifeStore *Lives = nullptr;
    const AActor *ProxyActor = nullptr;
    const FMythicCombatQueryContext *SnapshotContext = nullptr;
    TArray<FOverlapResult> *ScratchOverlaps = nullptr;
    TArray<FHitResult> *ScratchPhysicsHits = nullptr;
    TConstArrayView<FDynamicPhysicsBound> DynamicBounds;
    FBox DynamicBroadphaseBounds = FBox(EForceInit::ForceInit);
    uint32 DynamicBroadphaseMask = 0u;
    bool bHasDynamicBroadphase = false;
    float GridExtraPadCm = 0.0f;

    void BindLives(const UMythicActionEventSubsystem *Events) {
        if (Events && !Events->GetCombatLifeStates().IsEmpty()) Lives = &Events->GetCombatLifeStates();
    }
};

struct FResolvedMassCandidate {
    FMythicCombatCapsule Capsule;
    FMythicEntityId EntityId;
    bool bHasCondition = false;
    bool bConditionDead = false;
    bool bConditionDowned = false;
};

struct FFilteredMassMatch {
    FMythicEntityId EntityId;
    FVector ImpactPoint = FVector::ZeroVector;
    FVector ImpactNormal = FVector::UpVector;
    float Distance = 0.0f;
};

FQueryServices GatherServices(const UWorld &World) {
    FQueryServices Out{ConfiguredQuerySettings()};
    if (UMythicCombatContactProxySubsystem *Proxy = World.GetSubsystem<UMythicCombatContactProxySubsystem>()) {
        FMythicCombatWorldServices Cached;
        Proxy->ResolveWorldSubsystems(Cached);
        if (Cached.Mass) {
            Out.EntityManager = &Cached.Mass->GetEntityManager();
        }
        if (Cached.Navigation) {
            Out.ObstacleGrid = &Cached.Navigation->GetObstacleGrid();
        }
        Out.BindLives(Cached.Events);
        Out.ProxyActor = Cached.ProxyActor;
    }
    else {
        if (const UMassEntitySubsystem *Mass = World.GetSubsystem<UMassEntitySubsystem>()) {
            Out.EntityManager = &Mass->GetEntityManager();
        }
        if (const UMassNavigationSubsystem *Navigation = World.GetSubsystem<UMassNavigationSubsystem>()) {
            Out.ObstacleGrid = &Navigation->GetObstacleGrid();
        }
        Out.BindLives(World.GetSubsystem<UMythicActionEventSubsystem>());
        Out.ProxyActor = UMythicCombatContactProxySubsystem::FindProxyActor(World);
    }
    Out.GridExtraPadCm = Out.Settings.DefaultCapsuleRadiusCm;
    return Out;
}

FQueryServices ServicesFromContext(const FMythicCombatQueryContext &Context) {
    const auto *Runner = Context.GetQueryRunner();
    FQueryServices Out{Runner ? Runner->Settings : ConfiguredQuerySettings()};
    Out.EntityManager = Context.GetEntityManager();
    const UMassNavigationSubsystem *Navigation = Context.GetNavigationSubsystem();
    Out.ObstacleGrid = Navigation ? &Navigation->GetObstacleGrid() : nullptr;
    Out.BindLives(Context.GetActionEventSubsystem());
    Out.ProxyActor = Context.GetProxyActor();
    Out.SnapshotContext = &Context;
    if (Runner) {
        Out.GridExtraPadCm = Runner->MaxExtraCapsulePad;
        Out.DynamicBounds = Runner->DynamicBounds;
        Out.DynamicBroadphaseBounds = Runner->DynamicBroadphaseBounds;
        Out.DynamicBroadphaseMask = Runner->DynamicBroadphaseMask;
        Out.bHasDynamicBroadphase = Runner->bHasDynamicBroadphase;
        Out.ScratchOverlaps = &Runner->ScratchOverlaps;
        Out.ScratchPhysicsHits = &Runner->ScratchPhysicsHits;
    }
    else {
        Out.GridExtraPadCm = Out.Settings.DefaultCapsuleRadiusCm;
    }
    return Out;
}

bool ShouldRunPhysicsActorQuery(const FQueryServices &Services, const FCollisionObjectQueryParams &ObjectQueryParams,
                                const FBox &QueryBounds) {
    if (!Services.bHasDynamicBroadphase || !ObjectQueryParams.IsValid()) {
        return true;
    }
    const uint32 QueryMask = ObjectQueryParams.GetObjectTypesToQuery();
    if (QueryMask == 0u || (QueryMask & ~Services.DynamicBroadphaseMask) != 0u) {
        return true;
    }
    if (!Services.DynamicBroadphaseBounds.IsInsideOrOn(QueryBounds.Min)
        || !Services.DynamicBroadphaseBounds.IsInsideOrOn(QueryBounds.Max)) {
        return true;
    }
    for (const FDynamicPhysicsBound &Entry : Services.DynamicBounds) {
        if ((Entry.ChannelBit & QueryMask) != 0u && Entry.Bounds.Intersect(QueryBounds)) {
            return true;
        }
    }
    return false;
}

FMythicEntityId ResolveFilterSourceEntityId(const FMythicCombatQueryFilter &Filter) {
    if (Filter.SourceEntityId.IsValid()) {
        return Filter.SourceEntityId;
    }
    return Filter.SourceActor ? UMythicCombatRelationshipLibrary::ResolveEntityId(Filter.SourceActor) : FMythicEntityId();
}

template <typename SinkT>
void QueryObstacleGridAlongSegment(const FNavigationObstacleHashGrid2D &Grid, const FVector &Start, const FVector &End,
                                   const float PadRadius, SinkT &Sink) {
    const FVector Delta = End - Start;
    const double LengthSq = Delta.SizeSquared();
    const float LevelCellSize = Grid.GetCellSize(0);
    const float FineStepSize = LevelCellSize * static_cast<float>(FNavigationObstacleHashGrid2D::NumLevels)
        * static_cast<float>(FNavigationObstacleHashGrid2D::NumLevels);
    const float MaxSingleBoxSpan = FMath::Max(LevelCellSize, FineStepSize);
    if (MaxSingleBoxSpan <= UE_KINDA_SMALL_NUMBER || LengthSq <= FMath::Square(static_cast<double>(MaxSingleBoxSpan))) {
        FBox SegmentBounds(EForceInit::ForceInit);
        SegmentBounds += Start;
        SegmentBounds += End;
        Grid.QuerySmall(SegmentBounds.ExpandBy(FVector(PadRadius)), Sink);
        return;
    }

    const double Length = FMath::Sqrt(LengthSq);
    const int32 StepCount = FMath::Max(1, FMath::CeilToInt(static_cast<float>(Length) / MaxSingleBoxSpan));
    if (StepCount <= 1) {
        FBox SegmentBounds(EForceInit::ForceInit);
        SegmentBounds += Start;
        SegmentBounds += End;
        Grid.QuerySmall(SegmentBounds.ExpandBy(FVector(PadRadius)), Sink);
        return;
    }

    struct FDedupSink {
        SinkT &Inner;
        TSet<FMassEntityHandle, DefaultKeyFuncs<FMassEntityHandle>, TInlineSetAllocator<32>> SeenEntities;

        void Add(const FMassNavigationObstacleItem &Item) {
            if (!Item.Entity.IsSet()) {
                return;
            }
            bool bAlreadySeen = false;
            SeenEntities.Add(Item.Entity, &bAlreadySeen);
            if (!bAlreadySeen) {
                Inner.Add(Item);
            }
        }
    } DedupSink{Sink};

    const FVector StepDelta = Delta / static_cast<double>(StepCount);
    const FVector Expand(PadRadius);
    for (int32 StepIndex = 0; StepIndex < StepCount; ++StepIndex) {
        const FVector StepStart = Start + StepDelta * static_cast<double>(StepIndex);
        const FVector StepEnd = (StepIndex + 1 == StepCount) ? End : (Start + StepDelta * static_cast<double>(StepIndex + 1));
        FBox StepBounds(EForceInit::ForceInit);
        StepBounds += StepStart;
        StepBounds += StepEnd;
        Grid.QuerySmall(StepBounds.ExpandBy(Expand), DedupSink);
    }
}

bool IsMassLifeBlocked(const FQueryServices &Services, const FMythicCombatQueryFilter &Filter,
                       const FResolvedMassCandidate &Resolved) {
    if (!Filter.bExcludeDead && !Filter.bExcludeDowned) return false;
    if (Services.Lives && Resolved.EntityId.IsValid()) {
        if (const auto *State = Services.Lives->FindState(Resolved.EntityId)) {
            return (Filter.bExcludeDead && State->IsDead()) || (Filter.bExcludeDowned && State->IsDowned());
        }
    }
    return Resolved.bHasCondition && ((Filter.bExcludeDead && Resolved.bConditionDead)
        || (Filter.bExcludeDowned && Resolved.bConditionDowned));
}

bool IsPhysicsLifeBlocked(const FQueryServices &Services, const FMythicCombatQueryFilter &Filter, const AActor *TargetActor,
                          const FMythicEntityId &TargetEntityId, const FMassEntityHandle MassEntity) {
    if (!Filter.bExcludeDead && !Filter.bExcludeDowned) {
        return false;
    }
    if (TargetActor) {
        if (const UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(TargetActor)) {
            return (Filter.bExcludeDead && Life->IsDead()) || (Filter.bExcludeDowned && Life->IsDowned());
        }
    }
    if (Services.Lives && TargetEntityId.IsValid()) {
        if (const FMythicEntityLifeState *LifeState = Services.Lives->FindState(TargetEntityId)) {
            return (Filter.bExcludeDead && LifeState->IsDead()) || (Filter.bExcludeDowned && LifeState->IsDowned());
        }
    }
    if (Services.EntityManager && MassEntity.IsSet()) {
        if (const FMythicCombatAgentSnapshot *Snap = Services.SnapshotContext
                ? Services.SnapshotContext->FindSnapshot(MassEntity)
                : nullptr) {
            if (Filter.bExcludeDead && Snap->HasDeadTag()) {
                return true;
            }
            if (Snap->HasConditionFragment()) {
                return (Filter.bExcludeDead && Snap->IsConditionDead())
                    || (Filter.bExcludeDowned && Snap->IsConditionDowned());
            }
            return false;
        }
        const FMassEntityView View = FMassEntityView::TryMakeView(*Services.EntityManager, MassEntity);
        if (View.IsSet()) {
            if (Filter.bExcludeDead && View.HasTag<FMythicDeadTag>()) {
                return true;
            }
            if (const FMythicConditionFragment *Condition = View.GetFragmentDataPtr<FMythicConditionFragment>()) {
                return (Filter.bExcludeDead && Condition->Values.Life.IsDead())
                    || (Filter.bExcludeDowned && Condition->Values.Life.IsDowned());
            }
        }
    }
    return false;
}

bool PassesConeFilter(const FMythicCombatQueryFilter &Filter, const FVector &QueryOrigin, const FVector &TargetLocation) {
    if (!Filter.bUseCone || Filter.ConeDirection.IsNearlyZero()) {
        return true;
    }
    const FVector Delta = TargetLocation - QueryOrigin;
    const FVector Arc = Filter.bHorizontalCone ? FVector(Delta.X, Delta.Y, 0.0) : Delta;
    if (Arc.IsNearlyZero()) {
        return true;
    }
    const FVector NormalizedDir = Filter.bHorizontalCone
        ? FVector(Filter.ConeDirection.X, Filter.ConeDirection.Y, 0.0).GetSafeNormal()
        : Filter.ConeDirection.GetSafeNormal();
    if (NormalizedDir.IsNearlyZero()) {
        return true;
    }
    return FVector::DotProduct(Arc.GetSafeNormal(), NormalizedDir) >= Filter.ConeCosine;
}

bool HasLineOfSightInternal(const UWorld &World, const AActor *ProxyActor, const float HeightOffsetCm, const FVector &From,
                            const FVector &To, const AActor *IgnoreSource, const AActor *TargetActor,
                            const bool bApplyHeightOffset) {
    const FVector Offset = FVector::UpVector * (bApplyHeightOffset ? HeightOffsetCm : 0.f);
    return FMythicCombatSight(World, ProxyActor, IgnoreSource).Allows(From + Offset, To + Offset, TargetActor);
}

bool PassesHarmAndLOSFields(const UWorld &World, const FQueryServices &Services, const FMythicCombatQueryFilter &Filter,
                            const FMythicEntityId &SourceId, const FVector &QueryOrigin, const EMythicCombatQueryHitKind Kind,
                            const FMythicEntityId &TargetEntityId, const AActor *TargetActor, const FVector &ImpactPoint,
                            const bool bCheckLOS) {
    if (Filter.bFilterByHarm && Kind != EMythicCombatQueryHitKind::Resource) {
        if (SourceId.IsValid() && TargetEntityId.IsValid()) {
            const bool bAdmitted = Filter.HarmScopeAbility
                ? FMythicHarmScope::Admit(*Filter.HarmScopeAbility, &World, SourceId, TargetEntityId)
                : UMythicCombatRelationshipLibrary::CanHarm(&World, SourceId, TargetEntityId);
            if (!bAdmitted) {
                return false;
            }
        }
        else if (TargetActor) {
            const bool bAdmitted = Filter.HarmScopeAbility
                ? FMythicHarmScope::Admit(*Filter.HarmScopeAbility, Filter.SourceActor, TargetActor)
                : UMythicCombatRelationshipLibrary::CanHarm(Filter.SourceActor, TargetActor);
            if (!bAdmitted) {
                return false;
            }
        }
    }

    if (bCheckLOS && Filter.bRequireLineOfSight) {
        if (!HasLineOfSightInternal(World, Services.ProxyActor, Services.Settings.LineOfSightHeightOffsetCm, QueryOrigin,
                                    ImpactPoint, Filter.SourceActor, TargetActor, false)) {
            return false;
        }
    }
    return true;
}

bool PassesPhysicsCandidateFilter(const UWorld &World, const FQueryServices &Services, const FMythicCombatQueryFilter &Filter,
                                  const FMythicEntityId &SourceId, const FVector &QueryOrigin,
                                  const FMythicCombatQueryHit &Candidate, const FVector &ConeTargetLocation,
                                  const bool bCheckLOS = true) {
    if (Filter.bExcludeSource) {
        if (Filter.SourceActor && Candidate.Actor.Get() == Filter.SourceActor) {
            return false;
        }
        if (SourceId.IsValid() && Candidate.EntityId.IsValid() && SourceId == Candidate.EntityId) {
            return false;
        }
    }
    if (Filter.bRequireAbilityTarget && Candidate.Kind != EMythicCombatQueryHitKind::MassEntity
        && (Candidate.Kind == EMythicCombatQueryHitKind::Resource || !Candidate.Actor.IsValid()
            || !UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Candidate.Actor.Get()))) return false;
    if (!PassesConeFilter(Filter, QueryOrigin, ConeTargetLocation)) {
        return false;
    }
    if (Candidate.Kind != EMythicCombatQueryHitKind::Resource
        && IsPhysicsLifeBlocked(Services, Filter, Candidate.Actor.Get(), Candidate.EntityId, Candidate.MassEntity)) {
        return false;
    }
    return PassesHarmAndLOSFields(World, Services, Filter, SourceId, QueryOrigin, Candidate.Kind,
                                  Candidate.EntityId, Candidate.Actor.Get(), Candidate.ImpactPoint, bCheckLOS);
}

FCollisionQueryParams BuildPhysicsQueryParams(const FQueryServices &Services, const FMythicCombatQueryFilter &Filter) {
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicCombatQueryResolver), false);
    if (Filter.bExcludeSource && Filter.SourceActor) {
        Params.AddIgnoredActor(Filter.SourceActor);
    }
    if (Services.ProxyActor) {
        Params.AddIgnoredActor(Services.ProxyActor);
    }
    return Params;
}

bool AreSameHitTarget(const FMythicCombatQueryHit &A, const FMythicCombatQueryHit &B) {
    if (B.EntityId.IsValid() && A.EntityId.IsValid() && B.EntityId == A.EntityId) {
        return true;
    }
    if (B.MassEntity.IsSet() && A.MassEntity.IsSet() && B.MassEntity == A.MassEntity) {
        return true;
    }
    if (B.Kind == EMythicCombatQueryHitKind::Resource || A.Kind == EMythicCombatQueryHitKind::Resource) {
        return B.Component.IsValid() && A.Component == B.Component && B.Item == A.Item;
    }
    return B.Actor.IsValid() && A.Actor == B.Actor;
}

void CombineHitData(FMythicCombatQueryHit &Existing, const FMythicCombatQueryHit &Candidate) {
    if (!Existing.MassEntity.IsSet() && Candidate.MassEntity.IsSet()) {
        Existing.MassEntity = Candidate.MassEntity;
    }
    if (!Existing.EntityId.IsValid() && Candidate.EntityId.IsValid()) {
        Existing.EntityId = Candidate.EntityId;
    }
    if (!Existing.Actor.IsValid() && Candidate.Actor.IsValid()) {
        Existing.Actor = Candidate.Actor;
        // A pawn and its spatial record are one target. Only a borrowed NPC actor can change owners between hits.
        if (Existing.Kind == EMythicCombatQueryHitKind::MassEntity && !Candidate.Actor->IsA<AMythicNpcHusk>()) {
            Existing.Kind = EMythicCombatQueryHitKind::Actor;
        }
    }
    if (!Existing.bHasPhysicsHit && Candidate.bHasPhysicsHit) {
        Existing.bHasPhysicsHit = true;
        Existing.bBlockingHit = Candidate.bBlockingHit;
        Existing.Component = Candidate.Component;
        Existing.Item = Candidate.Item;
        Existing.FaceIndex = Candidate.FaceIndex;
        Existing.BoneName = Candidate.BoneName;
        Existing.ImpactPoint = Candidate.ImpactPoint;
        Existing.ImpactNormal = Candidate.ImpactNormal;
        Existing.Distance = Candidate.Distance;
    }
    else if (Candidate.Distance < Existing.Distance && Existing.bHasPhysicsHit == Candidate.bHasPhysicsHit) {
        Existing.ImpactPoint = Candidate.ImpactPoint;
        Existing.ImpactNormal = Candidate.ImpactNormal;
        Existing.Distance = Candidate.Distance;
    }
}

void MergeHit(TArray<FMythicCombatQueryHit> &Hits, FMythicCombatQueryHit &&Candidate) {
    for (FMythicCombatQueryHit &Existing : Hits) {
        if (AreSameHitTarget(Existing, Candidate)) {
            CombineHitData(Existing, Candidate);
            return;
        }
    }
    Hits.Add(MoveTemp(Candidate));
}

bool IsNearerImpact(const FMythicCombatQueryHit &A, const FMythicCombatQueryHit &B, const FVector &Origin) {
    const double Left = FVector::DistSquared(A.ImpactPoint, Origin);
    const double Right = FVector::DistSquared(B.ImpactPoint, Origin);
    if (Left != Right) return Left < Right;
    if (A.EntityId.GetAuthorityGuid() != B.EntityId.GetAuthorityGuid()) {
        return A.EntityId.GetAuthorityGuid() < B.EntityId.GetAuthorityGuid();
    }
    if (A.EntityId.GetDomain() != B.EntityId.GetDomain()) return A.EntityId.GetDomain() < B.EntityId.GetDomain();
    return A.MassEntity.AsNumber() < B.MassEntity.AsNumber();
}

bool IsBetterHit(const FMythicCombatQueryHit &A, const FMythicCombatQueryHit &B, const FVector &Origin) {
    return A.Distance == B.Distance ? IsNearerImpact(A, B, Origin) : A.Distance < B.Distance;
}

template <auto Earlier = IsBetterHit>
void FinalizeOutHits(const FVector &SortOrigin, int32 MaxResults, TArray<FMythicCombatQueryHit> &OutHits) {
    if (OutHits.Num() < 2) return;
    OutHits.Sort([&SortOrigin](const auto &A, const auto &B) { return Earlier(A, B, SortOrigin); });
    if (MaxResults > 0 && OutHits.Num() > MaxResults) {
        OutHits.SetNum(MaxResults, EAllowShrinking::No);
    }
}

void AssignMassMatchToHit(const UWorld &World, FMassEntityHandle Entity, const FFilteredMassMatch &Match, FMythicCombatQueryHit &Dst) {
    Dst.Kind = EMythicCombatQueryHitKind::MassEntity;
    Dst.EntityId = Match.EntityId;
    Dst.MassEntity = Entity;
    Dst.Actor.Reset();
    if (Match.EntityId.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        Dst.Kind = EMythicCombatQueryHitKind::Actor;
        if (const auto *Players = World.GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
            Dst.Actor = Players->GetPawnForEntity(Match.EntityId);
        }
    }
    Dst.Component.Reset();
    Dst.Item = INDEX_NONE;
    Dst.FaceIndex = INDEX_NONE;
    Dst.BoneName = NAME_None;
    Dst.ImpactPoint = Match.ImpactPoint;
    Dst.ImpactNormal = Match.ImpactNormal;
    Dst.Distance = Match.Distance;
    Dst.bHasPhysicsHit = false;
    Dst.bBlockingHit = true;
}

bool IntersectSphereUnchecked(const FVector &SphereCenter, const float SphereRadius, const FMythicCombatCapsule &Capsule,
                              FVector &OutImpactPoint, FVector &OutImpactNormal, float &OutDistance) {
    const FVector SpinePoint = Capsule.ClosestAxisPoint(SphereCenter);
    const FVector Delta = SphereCenter - SpinePoint;
    const double DistSq = Delta.SizeSquared();
    const double CombinedRadius = static_cast<double>(Capsule.Radius) + static_cast<double>(SphereRadius);
    if (DistSq > FMath::Square(CombinedRadius)) {
        return false;
    }
    const double Dist = FMath::Sqrt(DistSq);
    OutImpactNormal = Dist > UE_KINDA_SMALL_NUMBER ? (Delta / Dist) : FVector::UpVector;
    if (Dist <= static_cast<double>(Capsule.Radius)) {
        OutImpactPoint = SphereCenter;
        OutDistance = 0.0f;
    }
    else {
        OutImpactPoint = SpinePoint + OutImpactNormal * static_cast<double>(Capsule.Radius);
        OutDistance = static_cast<float>(Dist - static_cast<double>(Capsule.Radius));
    }
    return true;
}

bool IntersectRaySphereCap(const FVector &RayStart, const FVector &RayDir, float RayLength, const FVector &CapCenter,
                           double RadiusSq, float Radius, double &InOutBestT, FVector &InOutBestNormal) {
    const FVector Delta = RayStart - CapCenter;
    const double HalfB = FVector::DotProduct(Delta, RayDir);
    const double C = Delta.SizeSquared() - RadiusSq;
    const double Disc = HalfB * HalfB - C;
    if (Disc < 0.0) {
        return false;
    }
    const double Root = FMath::Sqrt(Disc);
    const double T = -HalfB - Root;
    if (T < 0.0 || T > static_cast<double>(RayLength) || T >= InOutBestT) {
        return false;
    }
    InOutBestT = T;
    const FVector HitPoint = RayStart + RayDir * T;
    InOutBestNormal = Radius > UE_KINDA_SMALL_NUMBER
        ? ((HitPoint - CapCenter) / static_cast<double>(Radius)).GetSafeNormal()
        : FVector::UpVector;
    return true;
}

bool IntersectUnitRayUnchecked(const FVector &RayStart, const FVector &UnitDir, const float RayLength,
                               const FMythicCombatCapsule &Capsule, const float ExtraRadius,
                               float &OutT, FVector &OutImpactPoint, FVector &OutImpactNormal) {
    if (RayLength <= UE_KINDA_SMALL_NUMBER) {
        float Distance = 0.0f;
        if (!IntersectSphereUnchecked(RayStart, ExtraRadius, Capsule, OutImpactPoint, OutImpactNormal, Distance)) {
            return false;
        }
        OutT = 0.0f;
        return true;
    }

    const double SpineHalf = FMath::Max(0.0, static_cast<double>(Capsule.HalfHeight) - static_cast<double>(Capsule.Radius));
    const double BottomZ = Capsule.Center.Z - SpineHalf;
    const double TopZ = Capsule.Center.Z + SpineHalf;
    const double EffectiveRadius = static_cast<double>(Capsule.Radius) + static_cast<double>(ExtraRadius);
    const double EffectiveRadiusSq = FMath::Square(EffectiveRadius);

    {
        const double StartZ = FMath::Clamp(RayStart.Z, BottomZ, TopZ);
        const FVector StartSpine(Capsule.Center.X, Capsule.Center.Y, StartZ);
        const FVector StartDelta = RayStart - StartSpine;
        if (StartDelta.SizeSquared() <= EffectiveRadiusSq) {
            float UnusedDist = 0.0f;
            IntersectSphereUnchecked(RayStart, ExtraRadius, Capsule, OutImpactPoint, OutImpactNormal, UnusedDist);
            OutT = 0.0f;
            return true;
        }
    }

    double BestT = static_cast<double>(RayLength) + 1.0;
    FVector BestNormal = FVector::UpVector;
    bool bHit = false;

    const double M_x = RayStart.X - Capsule.Center.X;
    const double M_y = RayStart.Y - Capsule.Center.Y;
    const double A_xy = UnitDir.X * UnitDir.X + UnitDir.Y * UnitDir.Y;
    if (A_xy > UE_SMALL_NUMBER) {
        const double HalfB_xy = M_x * UnitDir.X + M_y * UnitDir.Y;
        const double C_xy = M_x * M_x + M_y * M_y - EffectiveRadiusSq;
        const double Disc_xy = HalfB_xy * HalfB_xy - A_xy * C_xy;
        if (Disc_xy < 0.0) {
            return false;
        }
        const double Root_xy = FMath::Sqrt(Disc_xy);
        const double T_enter = (-HalfB_xy - Root_xy) / A_xy;
        const double T_exit = (-HalfB_xy + Root_xy) / A_xy;
        if (T_exit < 0.0 || T_enter > static_cast<double>(RayLength)) {
            return false;
        }
        if (T_enter >= 0.0) {
            const double HitZ = RayStart.Z + UnitDir.Z * T_enter;
            if (HitZ >= BottomZ && HitZ <= TopZ) {
                OutT = static_cast<float>(T_enter);
                OutImpactNormal = FVector((M_x + UnitDir.X * T_enter) / EffectiveRadius,
                                          (M_y + UnitDir.Y * T_enter) / EffectiveRadius, 0.0).GetSafeNormal();
                OutImpactPoint = (RayStart + UnitDir * T_enter) - OutImpactNormal * static_cast<double>(ExtraRadius);
                return true;
            }
        }
    }

    bHit |= IntersectRaySphereCap(RayStart, UnitDir, RayLength, FVector(Capsule.Center.X, Capsule.Center.Y, TopZ),
                                  EffectiveRadiusSq, static_cast<float>(EffectiveRadius), BestT, BestNormal);
    bHit |= IntersectRaySphereCap(RayStart, UnitDir, RayLength, FVector(Capsule.Center.X, Capsule.Center.Y, BottomZ),
                                  EffectiveRadiusSq, static_cast<float>(EffectiveRadius), BestT, BestNormal);

    if (!bHit || BestT > static_cast<double>(RayLength)) {
        return false;
    }

    OutT = static_cast<float>(BestT);
    OutImpactNormal = BestNormal;
    OutImpactPoint = (RayStart + UnitDir * BestT) - BestNormal * static_cast<double>(ExtraRadius);
    return true;
}

void ResolvePhysicsActorIdentity(const FQueryServices &Services, AActor *HitActor, FMythicCombatQueryHit &Out) {
    if (!HitActor || Out.Kind == EMythicCombatQueryHitKind::Resource) {
        return;
    }
    Out.EntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(HitActor);
    if (Services.Lives && Out.EntityId.IsValid()) {
        if (const auto *Entry = Services.Lives->FindEntry(Out.EntityId);
            Entry && Entry->MassEntity.IsSet()) {
            Out.MassEntity = Entry->MassEntity;
            return;
        }
    }
    Out.MassEntity = FMythicLifeRules::ResolveMassEntity(HitActor->GetWorld(), HitActor);
}

FMythicCombatQueryHit MakePhysicsHit(const FQueryServices &Services, const FHitResult &PhysicsHit, const FVector &SortOrigin) {
    FMythicCombatQueryHit Out;
    UMythicResourceISM *ResourceISM = Cast<UMythicResourceISM>(PhysicsHit.GetComponent());
    Out.Kind = ResourceISM ? EMythicCombatQueryHitKind::Resource : EMythicCombatQueryHitKind::Actor;
    AActor *HitActor = PhysicsHit.GetActor();
    Out.Actor = HitActor;
    Out.Component = PhysicsHit.GetComponent();
    Out.Item = PhysicsHit.Item;
    Out.FaceIndex = PhysicsHit.FaceIndex;
    Out.BoneName = PhysicsHit.BoneName;
    Out.bHasPhysicsHit = true;
    Out.bBlockingHit = PhysicsHit.bBlockingHit;
    Out.ImpactPoint = PhysicsHit.ImpactPoint.ContainsNaN() ? FVector(PhysicsHit.Location) : FVector(PhysicsHit.ImpactPoint);
    Out.ImpactNormal = PhysicsHit.ImpactNormal.IsNearlyZero() ? FVector::UpVector : FVector(PhysicsHit.ImpactNormal);
    Out.Distance = (PhysicsHit.bStartPenetrating || PhysicsHit.Distance > 0.0f)
        ? PhysicsHit.Distance
        : static_cast<float>(FVector::Dist(SortOrigin, Out.ImpactPoint));
    ResolvePhysicsActorIdentity(Services, HitActor, Out);
    return Out;
}

FMythicCombatQueryHit MakeOverlapHit(const FQueryServices &Services, const FOverlapResult &Overlap, const FVector &Origin) {
    FMythicCombatQueryHit Out;
    UPrimitiveComponent *Prim = Overlap.GetComponent();
    AActor *HitActor = Overlap.GetActor();
    Out.Kind = Cast<UMythicResourceISM>(Prim) ? EMythicCombatQueryHitKind::Resource : EMythicCombatQueryHitKind::Actor;
    Out.Actor = HitActor;
    Out.Component = Prim;
    Out.Item = Overlap.ItemIndex;

    FVector Point = HitActor ? HitActor->GetActorLocation() : Origin;
    if (Prim && Prim->GetClosestPointOnCollision(Origin, Point) < 0.0f) {
        Point = HitActor ? HitActor->GetActorLocation() : Prim->GetComponentLocation();
    }
    const FVector Delta = Point - Origin;
    const float Dist = static_cast<float>(Delta.Size());
    const FVector Normal = Dist > UE_KINDA_SMALL_NUMBER ? (-Delta / Dist) : FVector::UpVector;

    Out.ImpactPoint = Point;
    Out.ImpactNormal = Normal;
    Out.Distance = Dist;
    Out.bHasPhysicsHit = true;
    Out.bBlockingHit = Overlap.bBlockingHit;
    ResolvePhysicsActorIdentity(Services, HitActor, Out);
    return Out;
}

template <typename GeometryPred>
bool EvaluateMassGridItem(const UWorld &World, const FQueryServices &Services, const FMassEntityHandle Entity,
                          const FMythicCombatQueryFilter &Filter, const FMythicEntityId &SourceId, const FVector &QueryOrigin,
                          GeometryPred &&TestGeometry, FFilteredMassMatch &OutMatch, const bool bCheckLOS = true) {
    FResolvedMassCandidate Resolved;
    const FMythicCombatAgentSnapshot *Snap = Services.SnapshotContext
        ? Services.SnapshotContext->FindSnapshot(Entity)
        : nullptr;
    if (Snap) {
        if (Filter.bExcludeDead && Snap->HasDeadTag()) {
            return false;
        }
        if (Filter.bExcludeDead && !Services.Lives && Snap->IsConditionDead()) {
            return false;
        }
        if (Filter.bExcludeSource && SourceId.IsValid() && Snap->EntityId.IsValid() && SourceId == Snap->EntityId) {
            return false;
        }
        if (!TestGeometry(Snap->Capsule, OutMatch.ImpactPoint, OutMatch.ImpactNormal, OutMatch.Distance)) {
            return false;
        }
        Resolved.Capsule = Snap->Capsule;
        Resolved.EntityId = Snap->EntityId;
        Resolved.bHasCondition = Snap->HasConditionFragment();
        Resolved.bConditionDead = Snap->IsConditionDead();
        Resolved.bConditionDowned = Snap->IsConditionDowned();
    }
    else {
        const FMassEntityView View = FMassEntityView::TryMakeView(*Services.EntityManager, Entity);
        if (!View.IsSet()) {
            return false;
        }
        const FTransformFragment *Transform = View.GetFragmentDataPtr<FTransformFragment>();
        if (!Transform) {
            return false;
        }
        const FMythicCombatCapsuleFragment *CapsuleFrag = View.GetFragmentDataPtr<FMythicCombatCapsuleFragment>();
        const FAgentRadiusFragment *AgentRadius = (CapsuleFrag && CapsuleFrag->Radius > 0.0f && CapsuleFrag->HalfHeight > 0.0f)
            ? nullptr
            : View.GetFragmentDataPtr<FAgentRadiusFragment>();
        Resolved.Capsule = FMythicCombatCapsule::ResolveFromFragments(
            Transform->GetTransform().GetLocation(), CapsuleFrag, AgentRadius, Services.Settings);
        if (!Resolved.Capsule.IsValid()
            || !TestGeometry(Resolved.Capsule, OutMatch.ImpactPoint, OutMatch.ImpactNormal, OutMatch.Distance)) {
            return false;
        }
        if (Filter.bExcludeDead && View.HasTag<FMythicDeadTag>()) {
            return false;
        }
        const FMythicIdentityFragment *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
        Resolved.EntityId = Identity ? Identity->GetEntityId() : FMythicEntityId();
        if (Filter.bExcludeSource && SourceId.IsValid() && Resolved.EntityId.IsValid() && SourceId == Resolved.EntityId) {
            return false;
        }
        if (const FMythicConditionFragment *Condition = View.GetFragmentDataPtr<FMythicConditionFragment>()) {
            Resolved.bHasCondition = true;
            Resolved.bConditionDead = Condition->Values.Life.IsDead();
            Resolved.bConditionDowned = Condition->Values.Life.IsDowned();
        }
    }

    if (!PassesConeFilter(Filter, QueryOrigin, Resolved.Capsule.Center) || IsMassLifeBlocked(Services, Filter, Resolved)) {
        return false;
    }

    OutMatch.EntityId = Resolved.EntityId;
    return PassesHarmAndLOSFields(World, Services, Filter, SourceId, QueryOrigin, EMythicCombatQueryHitKind::MassEntity,
                                   Resolved.EntityId, nullptr, OutMatch.ImpactPoint, bCheckLOS);
}

template <typename Visitor>
void VisitSphereMatches(const FQueryServices &Services, const UWorld &World, const FVector &Center, const float Radius,
                        const FMythicCombatQueryFilter &Filter, const FMythicEntityId &ResolvedSourceId, Visitor Visit) {
    const float SafeRadius = FMath::Max(Radius, Services.Settings.MinQueryExtentCm);
    const FBox Bounds = FBox::BuildAABB(Center, FVector(SafeRadius + Services.GridExtraPadCm));
    auto TestSphere = [&Center, Radius](const FMythicCombatCapsule &Capsule, FVector &OutPoint,
                                        FVector &OutNormal, float &OutDist) {
        return IntersectSphereUnchecked(Center, Radius, Capsule, OutPoint, OutNormal, OutDist);
    };
    struct FSphereSink {
        const UWorld &World;
        const FQueryServices &Services;
        const FMythicCombatQueryFilter &Filter;
        const FMythicEntityId &SourceId;
        const FVector &Center;
        decltype(TestSphere) &Geometry;
        Visitor &Emit;

        void Add(const FMassNavigationObstacleItem &Item) {
            if (!Item.Entity.IsSet()) {
                return;
            }
            FFilteredMassMatch Match;
            if (EvaluateMassGridItem(World, Services, Item.Entity, Filter, SourceId, Center, Geometry, Match)) {
                Emit(Item.Entity, Match);
            }
        }
    } Sink{World, Services, Filter, ResolvedSourceId, Center, TestSphere, Visit};

    Services.ObstacleGrid->QuerySmall(Bounds, Sink);
}

void QuerySphereToOutputs(const FQueryServices &Services, const UWorld &World, const FVector &Center, const float Radius,
                          const FMythicCombatQueryFilter &Filter, const FMythicEntityId &ResolvedSourceId,
                          TArray<FMythicCombatQueryHit> &OutCombatHits, TArray<FMythicCombatQueryHit> *OutResourceHits) {
    if (Filter.bIncludeMassEntities && Services.EntityManager && Services.ObstacleGrid) {
        VisitSphereMatches(Services, World, Center, Radius, Filter, ResolvedSourceId,
            [&](FMassEntityHandle Entity, const FFilteredMassMatch &Match) {
                AssignMassMatchToHit(World, Entity, Match, OutCombatHits.AddDefaulted_GetRef());
            });
    }

    if (Filter.bIncludeActors) {
        const float SafeRadius = FMath::Max(Radius, Services.Settings.MinQueryExtentCm);
        const FBox PhysicsQueryBounds = FBox::BuildAABB(Center, FVector(SafeRadius));
        if (!ShouldRunPhysicsActorQuery(Services, Filter.ObjectQueryParams, PhysicsQueryBounds)) {
            return;
        }
        TArray<FOverlapResult> LocalOverlaps;
        TArray<FOverlapResult> &Overlaps = Services.ScratchOverlaps ? *Services.ScratchOverlaps : LocalOverlaps;
        Overlaps.Reset();
        const FCollisionQueryParams Params = BuildPhysicsQueryParams(Services, Filter);
        World.OverlapMultiByObjectType(Overlaps, Center, FQuat::Identity, Filter.ObjectQueryParams,
                                       FCollisionShape::MakeSphere(SafeRadius), Params);
        for (const FOverlapResult &Overlap : Overlaps) {
            FMythicCombatQueryHit Candidate = MakeOverlapHit(Services, Overlap, Center);
            const AActor *Actor = Candidate.Actor.Get();
            if (!Actor && !Candidate.Component.IsValid()) {
                continue;
            }
            const FVector ConeLocation = Actor ? Actor->GetActorLocation() : Candidate.ImpactPoint;
            if (!PassesPhysicsCandidateFilter(World, Services, Filter, ResolvedSourceId, Center, Candidate, ConeLocation)) {
                continue;
            }
            if (OutResourceHits && Candidate.Kind == EMythicCombatQueryHitKind::Resource) {
                MergeHit(*OutResourceHits, MoveTemp(Candidate));
            }
            else {
                MergeHit(OutCombatHits, MoveTemp(Candidate));
            }
        }
    }
}

template <typename MassVisitor, typename ActorVisitor>
bool VisitSweepMatches(const FQueryServices &Services, const UWorld &World, const FVector &Start, const FVector &End,
                       float Radius, const FMythicCombatQueryFilter &Filter, const FMythicEntityId &ResolvedSourceId,
                       MassVisitor VisitMass, ActorVisitor VisitActor) {
    const FVector Segment = End - Start;
    const double SegmentLengthSq = Segment.SizeSquared();

    const float SafeRadius = FMath::Max(Radius, Services.Settings.MinQueryExtentCm);
    const float SegmentLength = static_cast<float>(FMath::Sqrt(SegmentLengthSq));
    const FVector SegmentDir = Segment / SegmentLength;

    if (Filter.bIncludeMassEntities && Services.EntityManager && Services.ObstacleGrid) {
        auto TestSweep = [&Start, &SegmentDir, SegmentLength, Radius](const FMythicCombatCapsule &Capsule,
                                                                      FVector &OutPoint, FVector &OutNormal, float &OutDist) {
            return IntersectUnitRayUnchecked(Start, SegmentDir, SegmentLength, Capsule, Radius, OutDist, OutPoint, OutNormal);
        };
        struct FSweepSink {
            const UWorld &World;
            const FQueryServices &Services;
            const FMythicCombatQueryFilter &Filter;
            const FMythicEntityId &SourceId;
            const FVector &Start;
            decltype(TestSweep) &Geometry;
            MassVisitor &Emit;
            bool bDone = false;

            void Add(const FMassNavigationObstacleItem &Item) {
                if (bDone || !Item.Entity.IsSet()) {
                    return;
                }
                FFilteredMassMatch Match;
                if (EvaluateMassGridItem(World, Services, Item.Entity, Filter, SourceId, Start, Geometry, Match)) {
                    bDone = Emit(Item.Entity, Match);
                }
            }
        } Sink{World, Services, Filter, ResolvedSourceId, Start, TestSweep, VisitMass};

        QueryObstacleGridAlongSegment(*Services.ObstacleGrid, Start, End, SafeRadius + Services.GridExtraPadCm, Sink);
        if (Sink.bDone) return true;
    }

    if (Filter.bIncludeActors) {
        FBox PhysicsQueryBounds(EForceInit::ForceInit);
        PhysicsQueryBounds += Start;
        PhysicsQueryBounds += End;
        PhysicsQueryBounds = PhysicsQueryBounds.ExpandBy(FVector(SafeRadius));
        if (!ShouldRunPhysicsActorQuery(Services, Filter.ObjectQueryParams, PhysicsQueryBounds)) {
            return false;
        }
        TArray<FHitResult> LocalPhysicsHits;
        TArray<FHitResult> &PhysicsHits = Services.ScratchPhysicsHits ? *Services.ScratchPhysicsHits : LocalPhysicsHits;
        PhysicsHits.Reset();
        const FCollisionQueryParams Params = BuildPhysicsQueryParams(Services, Filter);
        World.SweepMultiByObjectType(PhysicsHits, Start, End, FQuat::Identity, Filter.ObjectQueryParams,
                                     FCollisionShape::MakeSphere(SafeRadius), Params);
        for (const FHitResult &PhysicsHit : PhysicsHits) {
            FMythicCombatQueryHit Candidate = MakePhysicsHit(Services, PhysicsHit, Start);
            const AActor *Actor = Candidate.Actor.Get();
            if (!Actor && !Candidate.Component.IsValid()) {
                continue;
            }
            const FVector ConeLocation = Actor ? Actor->GetActorLocation() : Candidate.ImpactPoint;
            if (!PassesPhysicsCandidateFilter(World, Services, Filter, ResolvedSourceId, Start, Candidate, ConeLocation)) {
                continue;
            }
            if (VisitActor(MoveTemp(Candidate))) return true;
        }
    }
    return false;
}

void QuerySweepToOutputs(const FQueryServices &Services, const UWorld &World, const FVector &Start, const FVector &End,
                         const float Radius, const FMythicCombatQueryFilter &Filter, const FMythicEntityId &ResolvedSourceId,
                         TArray<FMythicCombatQueryHit> &OutCombatHits, TArray<FMythicCombatQueryHit> *OutResourceHits) {
    if (FVector::DistSquared(Start, End) <= UE_KINDA_SMALL_NUMBER) {
        QuerySphereToOutputs(Services, World, Start, Radius, Filter, ResolvedSourceId, OutCombatHits, OutResourceHits);
        return;
    }
    VisitSweepMatches(Services, World, Start, End, Radius, Filter, ResolvedSourceId,
        [&](FMassEntityHandle Entity, const FFilteredMassMatch &Match) {
            AssignMassMatchToHit(World, Entity, Match, OutCombatHits.AddDefaulted_GetRef());
            return false;
        },
        [&](FMythicCombatQueryHit &&Hit) {
            auto &Results = OutResourceHits && Hit.Kind == EMythicCombatQueryHitKind::Resource ? *OutResourceHits : OutCombatHits;
            MergeHit(Results, MoveTemp(Hit));
            return false;
        });
}

void QuerySphereInternal(const FQueryServices &Services, const UWorld &World, const FVector &Center, const float Radius,
                         const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits) {
    OutHits.Reset();
    if (Center.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.0f) {
        return;
    }
    const FMythicEntityId ResolvedSourceId = ResolveFilterSourceEntityId(Filter);
    QuerySphereToOutputs(Services, World, Center, Radius, Filter, ResolvedSourceId, OutHits, nullptr);
    if (!Filter.bCallerRanksSphere || Filter.MaxResults > 0) FinalizeOutHits(Center, Filter.MaxResults, OutHits);
}

void QuerySweepInternal(const FQueryServices &Services, const UWorld &World, const FVector &Start, const FVector &End,
                        const float Radius, const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits) {
    OutHits.Reset();
    if (Start.ContainsNaN() || End.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.0f) {
        return;
    }
    const FMythicEntityId ResolvedSourceId = ResolveFilterSourceEntityId(Filter);
    QuerySweepToOutputs(Services, World, Start, End, Radius, Filter, ResolvedSourceId, OutHits, nullptr);
    FinalizeOutHits(Start, Filter.MaxResults, OutHits);
}

void QueryRayAllInternal(const FQueryServices &Services, const UWorld &World, const FVector &Start, const FVector &End,
                         const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits,
                         float *OutBlockingDistance) {
    OutHits.Reset();
    if (OutBlockingDistance) {
        *OutBlockingDistance = 0.0f;
    }
    if (Start.ContainsNaN() || End.ContainsNaN()) {
        return;
    }

    const FVector Delta = End - Start;
    const float FullLength = static_cast<float>(Delta.Size());
    if (OutBlockingDistance) {
        *OutBlockingDistance = FullLength;
    }
    if (FullLength <= UE_KINDA_SMALL_NUMBER) {
        return;
    }
    const FVector RayDir = Delta / FullLength;

    const FMythicEntityId ResolvedSourceId = ResolveFilterSourceEntityId(Filter);
    const FCollisionQueryParams Params = BuildPhysicsQueryParams(Services, Filter);

    FHitResult VisibilityHit;
    const bool bBlocked = World.LineTraceSingleByChannel(VisibilityHit, Start, End, ECC_Visibility, Params);
    const float MaxDistance = bBlocked ? VisibilityHit.Distance : FullLength;
    if (OutBlockingDistance) {
        *OutBlockingDistance = MaxDistance;
    }
    const FVector EffectiveEnd = Start + RayDir * MaxDistance;

    if (Filter.bIncludeMassEntities && Services.EntityManager && Services.ObstacleGrid) {
        auto TestRay = [&Start, &RayDir, MaxDistance](const FMythicCombatCapsule &Capsule, FVector &OutPoint,
                                                      FVector &OutNormal, float &OutDist) {
            return IntersectUnitRayUnchecked(Start, RayDir, MaxDistance, Capsule, 0.0f, OutDist, OutPoint, OutNormal);
        };
        struct FRayAllSink {
            const UWorld &World;
            const FQueryServices &Services;
            const FMythicCombatQueryFilter &Filter;
            const FMythicEntityId &SourceId;
            const FVector &Start;
            decltype(TestRay) &Geometry;
            TArray<FMythicCombatQueryHit> &OutHits;

            void Add(const FMassNavigationObstacleItem &Item) {
                if (!Item.Entity.IsSet()) {
                    return;
                }
                FFilteredMassMatch Match;
                if (EvaluateMassGridItem(World, Services, Item.Entity, Filter, SourceId, Start, Geometry, Match)) {
                    FMythicCombatQueryHit &Hit = OutHits.AddDefaulted_GetRef();
                    AssignMassMatchToHit(World, Item.Entity, Match, Hit);
                }
            }
        } Sink{World, Services, Filter, ResolvedSourceId, Start, TestRay, OutHits};

        QueryObstacleGridAlongSegment(*Services.ObstacleGrid, Start, EffectiveEnd, Services.GridExtraPadCm, Sink);
    }

    if (Filter.bIncludeActors) {
        const FVector PhysicsEnd = Start + RayDir * (MaxDistance + Services.Settings.MinQueryExtentCm);
        FBox PhysicsQueryBounds(EForceInit::ForceInit);
        PhysicsQueryBounds += Start;
        PhysicsQueryBounds += PhysicsEnd;
        PhysicsQueryBounds = PhysicsQueryBounds.ExpandBy(FVector(Services.Settings.MinQueryExtentCm));
        const bool bShouldTracePhysics = ShouldRunPhysicsActorQuery(Services, Filter.ObjectQueryParams, PhysicsQueryBounds)
            || (bBlocked && VisibilityHit.GetActor());
        if (bShouldTracePhysics) {
            TArray<FHitResult> LocalPhysicsHits;
            TArray<FHitResult> &PhysicsHits = Services.ScratchPhysicsHits ? *Services.ScratchPhysicsHits : LocalPhysicsHits;
            PhysicsHits.Reset();
            World.LineTraceMultiByObjectType(PhysicsHits, Start, PhysicsEnd, Filter.ObjectQueryParams, Params);
            if (bBlocked && VisibilityHit.GetActor()) {
                const UPrimitiveComponent *HitComp = VisibilityHit.GetComponent();
                const ECollisionChannel HitChannel = HitComp ? HitComp->GetCollisionObjectType() : ECC_WorldStatic;
                if (!Filter.ObjectQueryParams.IsValid()
                    || (Filter.ObjectQueryParams.GetObjectTypesToQuery() & ECC_TO_BITFIELD(HitChannel)) != 0) {
                    PhysicsHits.Add(VisibilityHit);
                }
            }
            for (const FHitResult &PhysicsHit : PhysicsHits) {
                if (PhysicsHit.Distance > MaxDistance + Services.Settings.MinQueryExtentCm) {
                    continue;
                }
                FMythicCombatQueryHit Candidate = MakePhysicsHit(Services, PhysicsHit, Start);
                const AActor *Actor = Candidate.Actor.Get();
                if (!Actor && !Candidate.Component.IsValid()) {
                    continue;
                }
                const FVector ConeLocation = Actor ? Actor->GetActorLocation() : Candidate.ImpactPoint;
                if (PassesPhysicsCandidateFilter(World, Services, Filter, ResolvedSourceId, Start, Candidate, ConeLocation)) {
                    MergeHit(OutHits, MoveTemp(Candidate));
                }
            }
        }
    }

    FinalizeOutHits(Start, Filter.MaxResults, OutHits);
}

bool QueryRayInternal(const FQueryServices &Services, const UWorld &World, const FVector &Start, const FVector &End,
                      const FMythicCombatQueryFilter &Filter, FMythicCombatQueryHit &OutHit, float *OutBlockingDistance) {
    OutHit = {};
    if (OutBlockingDistance) {
        *OutBlockingDistance = 0.0f;
    }
    if (Start.ContainsNaN() || End.ContainsNaN()) {
        return false;
    }

    const FVector Delta = End - Start;
    const float FullLength = static_cast<float>(Delta.Size());
    if (OutBlockingDistance) {
        *OutBlockingDistance = FullLength;
    }
    if (FullLength <= UE_KINDA_SMALL_NUMBER) {
        return false;
    }
    const FVector RayDir = Delta / FullLength;

    const FMythicEntityId ResolvedSourceId = ResolveFilterSourceEntityId(Filter);
    const FCollisionQueryParams Params = BuildPhysicsQueryParams(Services, Filter);

    const bool bLazyVisibility = (OutBlockingDistance == nullptr) && Filter.ObjectQueryParams.IsValid();
    FHitResult VisibilityHit;
    bool bBlocked = false;
    float MaxDistance = FullLength;
    if (!bLazyVisibility) {
        bBlocked = World.LineTraceSingleByChannel(VisibilityHit, Start, End, ECC_Visibility, Params);
        if (bBlocked) {
            MaxDistance = VisibilityHit.Distance;
        }
        if (OutBlockingDistance) {
            *OutBlockingDistance = MaxDistance;
        }
    }

    bool bHasBest = false;
    FMythicCombatQueryHit BestHit;
    auto ConsiderHit = [&bHasBest, &BestHit, &Start](FMythicCombatQueryHit &&Candidate) {
        if (!bHasBest) {
            BestHit = MoveTemp(Candidate);
            bHasBest = true;
            return;
        }
        if (AreSameHitTarget(BestHit, Candidate)) {
            CombineHitData(BestHit, Candidate);
            return;
        }
        if (IsBetterHit(Candidate, BestHit, Start)) {
            BestHit = MoveTemp(Candidate);
        }
    };

    if (Filter.bIncludeMassEntities && Services.EntityManager && Services.ObstacleGrid) {
        const FVector EffectiveEnd = Start + RayDir * MaxDistance;
        struct FRaySingleSink {
            const UWorld &World;
            const FQueryServices &Services;
            const FMythicCombatQueryFilter &Filter;
            const FMythicEntityId &SourceId;
            const FVector &Start;
            const FVector &RayDir;
            const float MaxDistance;
            bool &bHasBest;
            FMythicCombatQueryHit &BestHit;

            void Add(const FMassNavigationObstacleItem &Item) {
                if (!Item.Entity.IsSet()) {
                    return;
                }
                const float RayLimit = bHasBest
                    ? FMath::Min(MaxDistance, BestHit.Distance + Services.Settings.MinQueryExtentCm)
                    : MaxDistance;
                auto TestRay = [this, RayLimit](const FMythicCombatCapsule &Capsule, FVector &OutPoint,
                                                FVector &OutNormal, float &OutDist) {
                    return IntersectUnitRayUnchecked(Start, RayDir, RayLimit, Capsule, 0.0f, OutDist, OutPoint, OutNormal);
                };
                FFilteredMassMatch Match;
                if (!EvaluateMassGridItem(World, Services, Item.Entity, Filter, SourceId, Start, TestRay, Match, false)) {
                    return;
                }
                FMythicCombatQueryHit Candidate;
                AssignMassMatchToHit(World, Item.Entity, Match, Candidate);
                if (bHasBest && !AreSameHitTarget(BestHit, Candidate) && !IsBetterHit(Candidate, BestHit, Start)) {
                    return;
                }
                if (Filter.bRequireLineOfSight
                    && !HasLineOfSightInternal(World, Services.ProxyActor, Services.Settings.LineOfSightHeightOffsetCm, Start,
                                               Candidate.ImpactPoint, Filter.SourceActor, Candidate.Actor.Get(), false)) {
                    return;
                }
                if (!bHasBest) {
                    BestHit = MoveTemp(Candidate);
                    bHasBest = true;
                }
                else if (AreSameHitTarget(BestHit, Candidate)) {
                    CombineHitData(BestHit, Candidate);
                }
                else {
                    BestHit = MoveTemp(Candidate);
                }
            }
        } Sink{World, Services, Filter, ResolvedSourceId, Start, RayDir, MaxDistance, bHasBest, BestHit};

        QueryObstacleGridAlongSegment(*Services.ObstacleGrid, Start, EffectiveEnd, Services.GridExtraPadCm, Sink);
    }

    if (Filter.bIncludeActors) {
        const float PhysicsSearchMax = bHasBest
            ? FMath::Min(MaxDistance, BestHit.Distance + Services.Settings.DefaultCapsuleRadiusCm)
            : MaxDistance;
        const FVector PhysicsEnd = Start + RayDir * (PhysicsSearchMax + Services.Settings.MinQueryExtentCm);
        FBox PhysicsQueryBounds(EForceInit::ForceInit);
        PhysicsQueryBounds += Start;
        PhysicsQueryBounds += PhysicsEnd;
        PhysicsQueryBounds = PhysicsQueryBounds.ExpandBy(FVector(Services.Settings.MinQueryExtentCm));
        const bool bShouldTracePhysics = ShouldRunPhysicsActorQuery(Services, Filter.ObjectQueryParams, PhysicsQueryBounds)
            || (!bLazyVisibility && bBlocked && VisibilityHit.GetActor());
        if (bShouldTracePhysics) {
            TArray<FHitResult> LocalPhysicsHits;
            TArray<FHitResult> &PhysicsHits = Services.ScratchPhysicsHits ? *Services.ScratchPhysicsHits : LocalPhysicsHits;
            PhysicsHits.Reset();
            World.LineTraceMultiByObjectType(PhysicsHits, Start, PhysicsEnd, Filter.ObjectQueryParams, Params);
            if (!bLazyVisibility && bBlocked && VisibilityHit.GetActor()) {
                const UPrimitiveComponent *HitComp = VisibilityHit.GetComponent();
                const ECollisionChannel HitChannel = HitComp ? HitComp->GetCollisionObjectType() : ECC_WorldStatic;
                if (!Filter.ObjectQueryParams.IsValid()
                    || (Filter.ObjectQueryParams.GetObjectTypesToQuery() & ECC_TO_BITFIELD(HitChannel)) != 0) {
                    PhysicsHits.Add(VisibilityHit);
                }
            }
            for (const FHitResult &PhysicsHit : PhysicsHits) {
                if (PhysicsHit.Distance > MaxDistance + Services.Settings.MinQueryExtentCm) {
                    continue;
                }
                FMythicCombatQueryHit Candidate = MakePhysicsHit(Services, PhysicsHit, Start);
                const AActor *Actor = Candidate.Actor.Get();
                if (!Actor && !Candidate.Component.IsValid()) {
                    continue;
                }
                const FVector ConeLocation = Actor ? Actor->GetActorLocation() : Candidate.ImpactPoint;
                if (!PassesPhysicsCandidateFilter(World, Services, Filter, ResolvedSourceId, Start, Candidate, ConeLocation, false)) {
                    continue;
                }
                if (bHasBest && !AreSameHitTarget(BestHit, Candidate) && !IsBetterHit(Candidate, BestHit, Start)) {
                    continue;
                }
                if (Filter.bRequireLineOfSight
                    && !HasLineOfSightInternal(World, Services.ProxyActor, Services.Settings.LineOfSightHeightOffsetCm, Start,
                                               Candidate.ImpactPoint, Filter.SourceActor, Candidate.Actor.Get(), false)) {
                    continue;
                }
                ConsiderHit(MoveTemp(Candidate));
            }
        }
    }

    if (!bHasBest) {
        return false;
    }

    if (bLazyVisibility) {
        const FVector VisibilityEnd = Start + RayDir * BestHit.Distance;
        if (World.LineTraceSingleByChannel(VisibilityHit, Start, VisibilityEnd, ECC_Visibility, Params)) {
            const bool bHitTargetItself = BestHit.Actor.IsValid() && VisibilityHit.GetActor() == BestHit.Actor.Get();
            if (!bHitTargetItself) {
                return false;
            }
        }
    }

    OutHit = MoveTemp(BestHit);
    return true;
}

void QueryWeaponHitSampleInternal(const FQueryServices &Services, const UWorld &World, const FMythicWeaponHitSample &Sample,
                                  const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutCombatHits,
                                  TArray<FMythicCombatQueryHit> &OutResourceHits) {
    OutCombatHits.Reset();
    OutResourceHits.Reset();
    if (!FMath::IsFinite(Sample.Radius) || Sample.Radius <= 0.0f
        || Sample.LocalOffset.ContainsNaN() || Sample.SweepEndLocalOffset.ContainsNaN() || Sample.MaxTargets < 0) {
        return;
    }

    const FVector Start = Sample.AttackerTransform.TransformPosition(Sample.LocalOffset);
    const FVector End = Sample.AttackerTransform.TransformPosition(Sample.SweepEndLocalOffset);
    const FMythicEntityId ResolvedSourceId = ResolveFilterSourceEntityId(Filter);

    QuerySweepToOutputs(Services, World, Start, End, Sample.Radius, Filter, ResolvedSourceId, OutCombatHits, &OutResourceHits);

    FMythicWeaponHitSample::OrderAndCapHits(OutCombatHits, End, Sample.MaxTargets);
    FMythicWeaponHitSample::OrderAndCapHits(OutResourceHits, End, Sample.MaxTargets);
}
}

FMythicCombatQueryContext::FMythicCombatQueryContext() = default;
FMythicCombatQueryContext::~FMythicCombatQueryContext() = default;
FMythicCombatQueryContext::FMythicCombatQueryContext(FMythicCombatQueryContext &&) noexcept = default;
FMythicCombatQueryContext &FMythicCombatQueryContext::operator=(FMythicCombatQueryContext &&) noexcept = default;

void FMythicCombatQueryContext::Capture(const UWorld &InWorld, EActorQueries ActorQueries) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryContextCapture);
    World = &InWorld;
    if (!QueryRunner) {
        QueryRunner = MakeUnique<FMassQueryRunner>();
    }
    if (UMythicCombatContactProxySubsystem *Proxy = InWorld.GetSubsystem<UMythicCombatContactProxySubsystem>()) {
        FMythicCombatWorldServices Cached;
        Proxy->ResolveWorldSubsystems(Cached);
        Mass = Cached.Mass;
        Navigation = Cached.Navigation;
        Events = Cached.Events;
        ProxyActor = Cached.ProxyActor;
    }
    else {
        Mass = InWorld.GetSubsystem<UMassEntitySubsystem>();
        Navigation = InWorld.GetSubsystem<UMassNavigationSubsystem>();
        Events = InWorld.GetSubsystem<UMythicActionEventSubsystem>();
        ProxyActor = UMythicCombatContactProxySubsystem::FindProxyActor(InWorld);
    }

    EntityManager = Mass ? &Mass->GetEntityManager() : nullptr;
    QueryRunner->Settings = ConfiguredQuerySettings();
    QueryRunner->MaxExtraCapsulePad = 0.0f;
    QueryRunner->DynamicBounds.Reset();
    QueryRunner->DynamicBroadphaseBounds.Init();
    QueryRunner->DynamicBroadphaseMask = 0u;
    QueryRunner->bHasDynamicBroadphase = false;

    ++SnapshotStamp;
    if (SnapshotStamp == 0) {
        SnapshotStamp = 1;
        Agents.Reset();
    }

    if (!Mass) {
        return;
    }
    FMassEntityManager &MutableManager = Mass->GetMutableEntityManager();
    if (QueryRunner->BoundManager != &MutableManager) {
        QueryRunner->Query = FMassEntityQuery(MutableManager.AsShared());
        QueryRunner->Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
        QueryRunner->Query.AddRequirement<FMassNavigationObstacleGridCellLocationFragment>(EMassFragmentAccess::ReadOnly);
        QueryRunner->Query.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
        QueryRunner->Query.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
        QueryRunner->Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
        QueryRunner->Query.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
        QueryRunner->Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::Optional);
        QueryRunner->CachedExecContext = MakeUnique<FMassExecutionContext>(MutableManager, 0.0f, false);
        QueryRunner->BoundManager = &MutableManager;
    }

    const uint32 ActiveStamp = SnapshotStamp;
    const FMythicCombatQuerySettings &QuerySettings = QueryRunner->Settings;
    const float HalfCellSize0 = Navigation ? (Navigation->GetObstacleGrid().GetCellSize(0) * 0.5f) : 0.0f;
    float MaxExtraPad = 0.0f;
    const bool bCacheBounds = ActorQueries == EActorQueries::CacheBounds && Navigation != nullptr;
    FBox AgentEnvelope(EForceInit::ForceInit);
    QueryRunner->Query.ForEachEntityChunk(*QueryRunner->CachedExecContext,
                                          [this, ActiveStamp, &QuerySettings, HalfCellSize0, &MaxExtraPad, bCacheBounds, &AgentEnvelope](FMassExecutionContext &ChunkCtx) {
        const TConstArrayView<FTransformFragment> Transforms = ChunkCtx.GetFragmentView<FTransformFragment>();
        const TConstArrayView<FMythicCombatCapsuleFragment> Capsules = ChunkCtx.GetFragmentView<FMythicCombatCapsuleFragment>();
        const TConstArrayView<FAgentRadiusFragment> Radii = ChunkCtx.GetFragmentView<FAgentRadiusFragment>();
        const TConstArrayView<FMythicIdentityFragment> Identities = ChunkCtx.GetFragmentView<FMythicIdentityFragment>();
        const TConstArrayView<FMythicConditionFragment> Conditions = ChunkCtx.GetFragmentView<FMythicConditionFragment>();
        const bool bHasCapsules = !Capsules.IsEmpty();
        const bool bHasRadii = !Radii.IsEmpty();
        const bool bHasIdentities = !Identities.IsEmpty();
        const bool bHasConditions = !Conditions.IsEmpty();
        const bool bChunkDeadTag = ChunkCtx.DoesArchetypeHaveTag<FMythicDeadTag>();
        const TConstArrayView<FMassEntityHandle> Entities = ChunkCtx.GetEntities();

        for (int32 LocalIndex = 0; LocalIndex < Entities.Num(); ++LocalIndex) {
            const FMassEntityHandle Entity = Entities[LocalIndex];
            if (Entity.Index >= Agents.Num()) {
                Agents.SetNum(Entity.Index + 1, EAllowShrinking::No);
            }
            FMythicCombatAgentSnapshot &Dst = Agents[Entity.Index];
            Dst.Capsule = FMythicCombatCapsule::ResolveFromFragments(
                Transforms[LocalIndex].GetTransform().GetLocation(),
                bHasCapsules ? &Capsules[LocalIndex] : nullptr,
                bHasRadii ? &Radii[LocalIndex] : nullptr,
                QuerySettings);
            if (!Dst.Capsule.IsValid()) {
                Dst.Stamp = 0;
                continue;
            }
            if (bCacheBounds) {
                const FVector CapsuleExtent(Dst.Capsule.Radius, Dst.Capsule.Radius, Dst.Capsule.HalfHeight);
                AgentEnvelope += Dst.Capsule.Center + CapsuleExtent;
                AgentEnvelope += Dst.Capsule.Center - CapsuleExtent;
            }
            MaxExtraPad = FMath::Max(MaxExtraPad, FMath::Max(0.0f, Dst.Capsule.Radius - HalfCellSize0));
            Dst.EntityId = bHasIdentities ? Identities[LocalIndex].GetEntityId() : FMythicEntityId();
            Dst.Stamp = ActiveStamp;
            Dst.SerialNumber = Entity.SerialNumber;

            EMythicCombatAgentFlags Flags = bChunkDeadTag ? EMythicCombatAgentFlags::DeadTag : EMythicCombatAgentFlags::None;
            if (bHasConditions) {
                EnumAddFlags(Flags, EMythicCombatAgentFlags::HasCondition);
                const FMythicEntityLifeState &Life = Conditions[LocalIndex].Values.Life;
                if (Life.IsDead()) {
                    EnumAddFlags(Flags, EMythicCombatAgentFlags::ConditionDead);
                }
                if (Life.IsDowned()) {
                    EnumAddFlags(Flags, EMythicCombatAgentFlags::ConditionDowned);
                }
            }
            Dst.Flags = Flags;
        }
    });
    QueryRunner->MaxExtraCapsulePad = MaxExtraPad;

    if (AgentEnvelope.IsValid) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CacheActorBounds);
        const float BroadphasePad = Navigation->GetObstacleGrid().GetCellSize(FNavigationObstacleHashGrid2D::NumLevels - 1);
        const FBox BroadphaseBox = AgentEnvelope.ExpandBy(FVector(BroadphasePad));

        FCollisionObjectQueryParams DynamicObjectParams;
        DynamicObjectParams.AddObjectTypesToQuery(ECC_Pawn);
        DynamicObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
        DynamicObjectParams.AddObjectTypesToQuery(ECC_PhysicsBody);
        DynamicObjectParams.AddObjectTypesToQuery(ECC_Vehicle);
        DynamicObjectParams.AddObjectTypesToQuery(ECC_Destructible);

        FCollisionQueryParams BroadphaseParams(SCENE_QUERY_STAT(MythicCombatBroadphase), false);
        BroadphaseParams.bSkipNarrowPhase = true;
        if (ProxyActor) {
            BroadphaseParams.AddIgnoredActor(ProxyActor);
        }

        QueryRunner->ScratchOverlaps.Reset();
        InWorld.OverlapMultiByObjectType(QueryRunner->ScratchOverlaps, BroadphaseBox.GetCenter(), FQuat::Identity,
                                       DynamicObjectParams, FCollisionShape::MakeBox(BroadphaseBox.GetExtent()),
                                       BroadphaseParams);

        bool bBroadphaseValid = true;
        for (const FOverlapResult &Overlap : QueryRunner->ScratchOverlaps) {
            const UPrimitiveComponent *Prim = Overlap.GetComponent();
            if (!Prim || !Prim->IsRegistered() || Prim->Bounds.SphereRadius <= 0.0f) {
                bBroadphaseValid = false;
                break;
            }
            bool bAlreadyAdded = false;
            for (const FDynamicPhysicsBound &Existing : QueryRunner->DynamicBounds) {
                if (Existing.Component == Prim) {
                    bAlreadyAdded = true;
                    break;
                }
            }
            if (bAlreadyAdded) {
                continue;
            }
            if (QueryRunner->DynamicBounds.Num() >= QueryRunner->DynamicBounds.Max()) {
                bBroadphaseValid = false;
                break;
            }
            FDynamicPhysicsBound &Entry = QueryRunner->DynamicBounds.AddDefaulted_GetRef();
            Entry.Component = Prim;
            Entry.Bounds = Prim->Bounds.GetBox();
            Entry.ChannelBit = ECC_TO_BITFIELD(Prim->GetCollisionObjectType());
        }
        if (bBroadphaseValid) {
            QueryRunner->DynamicBroadphaseBounds = BroadphaseBox;
            QueryRunner->DynamicBroadphaseMask = DynamicObjectParams.GetObjectTypesToQuery();
            QueryRunner->bHasDynamicBroadphase = true;
        }
        else {
            QueryRunner->DynamicBounds.Reset();
        }
    }
}

void FMythicCombatQueryContext::MarkEntityDead(const FMassEntityHandle Entity) {
    if (!Entity.IsSet() || !Agents.IsValidIndex(Entity.Index)) {
        return;
    }
    FMythicCombatAgentSnapshot &Snap = Agents[Entity.Index];
    if (Snap.Stamp == SnapshotStamp && Snap.SerialNumber == Entity.SerialNumber) {
        EnumAddFlags(Snap.Flags, EMythicCombatAgentFlags::DeadTag | EMythicCombatAgentFlags::ConditionDead);
    }
}

FMythicCombatCapsule FMythicCombatCapsule::ResolveForActor(const AActor &Actor) {
    FMythicCombatCapsule Result;
    if (const auto *Shape = Cast<UCapsuleComponent>(Actor.GetRootComponent()); Shape && Shape->IsQueryCollisionEnabled()) {
        Result.Center = Shape->GetComponentLocation();
        Shape->GetScaledCapsuleSize(Result.Radius, Result.HalfHeight);
    }
    return Result;
}

bool FMythicCombatCapsule::IntersectSphere(const FVector &SphereCenter, const float SphereRadius,
                                           const FMythicCombatCapsule &Capsule, FVector &OutImpactPoint,
                                           FVector &OutImpactNormal, float &OutDistance) {
    if (!Capsule.IsValid() || !FMath::IsFinite(SphereRadius) || SphereRadius < 0.0f || SphereCenter.ContainsNaN()) {
        return false;
    }
    return IntersectSphereUnchecked(SphereCenter, SphereRadius, Capsule, OutImpactPoint, OutImpactNormal, OutDistance);
}

bool FMythicCombatCapsule::IntersectRay(const FVector &RayStart, const FVector &RayDir, const float RayLength,
                                        const FMythicCombatCapsule &Capsule, const float ExtraRadius,
                                        float &OutT, FVector &OutImpactPoint, FVector &OutImpactNormal) {
    if (!Capsule.IsValid() || RayStart.ContainsNaN() || RayDir.ContainsNaN()
        || !FMath::IsFinite(RayLength) || RayLength < 0.0f
        || !FMath::IsFinite(ExtraRadius) || ExtraRadius < 0.0f) {
        return false;
    }
    if (RayLength <= UE_KINDA_SMALL_NUMBER) {
        return IntersectUnitRayUnchecked(RayStart, FVector::ForwardVector, RayLength, Capsule, ExtraRadius, OutT, OutImpactPoint, OutImpactNormal);
    }
    const FVector UnitDir = RayDir.GetSafeNormal();
    if (UnitDir.IsNearlyZero()) {
        return false;
    }
    return IntersectUnitRayUnchecked(RayStart, UnitDir, RayLength, Capsule, ExtraRadius, OutT, OutImpactPoint, OutImpactNormal);
}

FMythicCombatCapsule FMythicCombatCapsule::ResolveFromFragments(const FVector &EntityLocation,
                                                                const FMythicCombatCapsuleFragment *Capsule,
                                                                const FAgentRadiusFragment *AgentRadius,
                                                                const FMythicCombatQuerySettings &Settings) {
    FMythicCombatCapsule Out;
    if (Capsule && Capsule->Radius > 0.0f && Capsule->HalfHeight > 0.0f) {
        Out.Radius = Capsule->Radius;
        Out.HalfHeight = FMath::Max(Capsule->HalfHeight, Capsule->Radius);
        Out.Center = Capsule->CenterAt(EntityLocation);
        return Out;
    }

    const float Radius = (AgentRadius && AgentRadius->Radius > 0.0f) ? AgentRadius->Radius : Settings.DefaultCapsuleRadiusCm;
    const float DerivedHalfHeight = (AgentRadius && AgentRadius->Radius > 0.0f && Settings.CapsuleHalfHeightRadiusScale > 0.0f)
        ? (AgentRadius->Radius * Settings.CapsuleHalfHeightRadiusScale)
        : Settings.DefaultCapsuleHalfHeightCm;
    Out.Radius = Radius;
    Out.HalfHeight = FMath::Max(Radius, DerivedHalfHeight);
    Out.Center = EntityLocation + FVector::UpVector * Out.HalfHeight;
    return Out;
}

FMythicCombatCapsule FMythicCombatCapsule::ResolveForMassEntity(const FMassEntityManager &Manager, const FMassEntityHandle Entity,
                                                                const FMythicCombatQuerySettings &Settings) {
    if (!Entity.IsSet()) {
        return {};
    }
    const FMassEntityView View = FMassEntityView::TryMakeView(Manager, Entity);
    if (!View.IsSet()) {
        return {};
    }
    const FTransformFragment *Transform = View.GetFragmentDataPtr<FTransformFragment>();
    if (!Transform) {
        return {};
    }
    const FMythicCombatCapsuleFragment *CapsuleFrag = View.GetFragmentDataPtr<FMythicCombatCapsuleFragment>();
    const FAgentRadiusFragment *AgentRadius = (CapsuleFrag && CapsuleFrag->Radius > 0.0f && CapsuleFrag->HalfHeight > 0.0f)
        ? nullptr
        : View.GetFragmentDataPtr<FAgentRadiusFragment>();
    return ResolveFromFragments(Transform->GetTransform().GetLocation(), CapsuleFrag, AgentRadius, Settings);
}

void FMythicWeaponHitSample::OrderAndCapHits(TArray<FMythicCombatQueryHit>& Hits, const FVector& Origin, int32 Limit) {
    FinalizeOutHits<IsNearerImpact>(Origin, Limit, Hits);
}

AActor *FMythicCombatQueryHit::ResolveActor(const UWorld &World) {
    auto *Current = Actor.Get();
    if (!MassEntity.IsSet() || (Current && !Current->IsA<AMythicNpcHusk>())) return Current;
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Body = Living && EntityId.IsValid() ? Living->FindHusk(MassEntity) : nullptr;
    if (Body && (Body->GetEntityId() != EntityId || Body->Health().IsDead())) Body = nullptr;
    Actor = Body;
    return Body;
}

FHitResult FMythicCombatQueryHit::ToHitResult(const FVector &Origin) const {
    FHitResult Hit;
    Hit.bBlockingHit = bBlockingHit;
    Hit.Location = ImpactPoint;
    Hit.ImpactPoint = ImpactPoint;
    Hit.Normal = ImpactNormal;
    Hit.ImpactNormal = ImpactNormal;
    MythicCombat::SetImpactPath(Hit, Origin);
    Hit.Item = Item;
    Hit.FaceIndex = FaceIndex;
    Hit.BoneName = BoneName;
    if (Actor.IsValid()) {
        Hit.HitObjectHandle = FActorInstanceHandle(Actor.Get());
    }
    if (Component.IsValid()) {
        Hit.Component = Component;
    }
    return Hit;
}

bool FMythicCombatQueryResolver::HasLineOfSight(const UWorld &World, const FVector &From, const FVector &To,
                                                const AActor *IgnoreSource, const AActor *TargetActor,
                                                const bool bApplyHeightOffset) {
    const FQueryServices Services = GatherServices(World);
    return HasLineOfSightInternal(World, Services.ProxyActor, Services.Settings.LineOfSightHeightOffsetCm,
                                  From, To, IgnoreSource, TargetActor, bApplyHeightOffset);
}

bool FMythicCombatQueryResolver::HasLineOfSight(const FMythicCombatQueryContext &Context, const FVector &From, const FVector &To,
                                                const AActor *IgnoreSource, const AActor *TargetActor,
                                                const bool bApplyHeightOffset) {
    if (!Context.World) {
        return false;
    }
    const float OffsetCm = Context.QueryRunner
        ? Context.QueryRunner->Settings.LineOfSightHeightOffsetCm
        : (GetDefault<UMythicCombatSettings>() ? GetDefault<UMythicCombatSettings>()->CombatQuery.LineOfSightHeightOffsetCm : 0.0f);
    return HasLineOfSightInternal(*Context.World, Context.ProxyActor, OffsetCm, From, To, IgnoreSource, TargetActor, bApplyHeightOffset);
}

bool FMythicCombatQueryResolver::VisitMassSphere(const FMythicCombatQueryContext &Context, const FVector &Center, float Radius,
        const FMythicCombatQueryFilter &Filter, TFunctionRef<void(FMassEntityHandle, const FMythicEntityId &)> Visit) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_VisitMassSphere);
    if (!Context.World || Center.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f
        || !Filter.bIncludeMassEntities || Filter.bIncludeActors || Filter.MaxResults != 0) return false;
    const FQueryServices Services = ServicesFromContext(Context);
    if (!Services.EntityManager || !Services.ObstacleGrid) return false;
    VisitSphereMatches(Services, *Context.World, Center, Radius, Filter, ResolveFilterSourceEntityId(Filter),
        [&](FMassEntityHandle Entity, const FFilteredMassMatch &Match) { Visit(Entity, Match.EntityId); });
    return true;
}

void FMythicCombatQueryResolver::QuerySphere(const UWorld &World, const FVector &Center, const float Radius,
                                             const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QuerySphere);
    const FQueryServices Services = GatherServices(World);
    QuerySphereInternal(Services, World, Center, Radius, Filter, OutHits);
}

void FMythicCombatQueryResolver::QuerySphere(const FMythicCombatQueryContext &Context, const FVector &Center, const float Radius,
                                             const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QuerySphere);
    if (!Context.World) {
        OutHits.Reset();
        return;
    }
    const FQueryServices Services = ServicesFromContext(Context);
    QuerySphereInternal(Services, *Context.World, Center, Radius, Filter, OutHits);
}

bool FMythicCombatQueryResolver::CrossedEnemy(const UWorld &World, const FMythicEntityId &Source,
        const FVector &Start, const FVector &End, float Radius) {
    if (!Source.IsValid() || Start.ContainsNaN() || End.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f) return false;
    if (FVector::DistSquared(Start, End) <= UE_KINDA_SMALL_NUMBER) return false;
    FMythicCombatQueryFilter Filter;
    Filter.SourceEntityId = Source;
    Filter.bExcludeDowned = true;
    const auto Enemy = [&](const FMythicEntityId &Id) {
        return UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(&World, Source, Id);
    };
    return VisitSweepMatches(GatherServices(World), World, Start, End, Radius, Filter, Source,
        [&](FMassEntityHandle, const FFilteredMassMatch &Match) { return Enemy(Match.EntityId); },
        [&](const FMythicCombatQueryHit &Hit) { return Enemy(Hit.EntityId); });
}

void FMythicCombatQueryResolver::QuerySweep(const UWorld &World, const FVector &Start, const FVector &End, const float Radius,
                                            const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QuerySweep);
    const FQueryServices Services = GatherServices(World);
    QuerySweepInternal(Services, World, Start, End, Radius, Filter, OutHits);
}

void FMythicCombatQueryResolver::QuerySweep(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End,
                                            const float Radius, const FMythicCombatQueryFilter &Filter,
                                            TArray<FMythicCombatQueryHit> &OutHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QuerySweep);
    if (!Context.World) {
        OutHits.Reset();
        return;
    }
    const FQueryServices Services = ServicesFromContext(Context);
    QuerySweepInternal(Services, *Context.World, Start, End, Radius, Filter, OutHits);
}

void FMythicCombatQueryResolver::QueryRayAll(const UWorld &World, const FVector &Start, const FVector &End,
                                             const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits,
                                             float *OutBlockingDistance) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryRayAll);
    const FQueryServices Services = GatherServices(World);
    QueryRayAllInternal(Services, World, Start, End, Filter, OutHits, OutBlockingDistance);
}

void FMythicCombatQueryResolver::QueryRayAll(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End,
                                             const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits,
                                             float *OutBlockingDistance) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryRayAll);
    if (!Context.World) {
        OutHits.Reset();
        if (OutBlockingDistance) {
            *OutBlockingDistance = 0.0f;
        }
        return;
    }
    const FQueryServices Services = ServicesFromContext(Context);
    QueryRayAllInternal(Services, *Context.World, Start, End, Filter, OutHits, OutBlockingDistance);
}

bool FMythicCombatQueryResolver::QueryRay(const UWorld &World, const FVector &Start, const FVector &End,
                                          const FMythicCombatQueryFilter &Filter, FMythicCombatQueryHit &OutHit,
                                          float *OutBlockingDistance) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryRay);
    const FQueryServices Services = GatherServices(World);
    return QueryRayInternal(Services, World, Start, End, Filter, OutHit, OutBlockingDistance);
}

bool FMythicCombatQueryResolver::QueryRay(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End,
                                          const FMythicCombatQueryFilter &Filter, FMythicCombatQueryHit &OutHit,
                                          float *OutBlockingDistance) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryRay);
    if (!Context.World) {
        OutHit = {};
        if (OutBlockingDistance) {
            *OutBlockingDistance = 0.0f;
        }
        return false;
    }
    const FQueryServices Services = ServicesFromContext(Context);
    return QueryRayInternal(Services, *Context.World, Start, End, Filter, OutHit, OutBlockingDistance);
}

void FMythicCombatQueryResolver::QueryWeaponHitSample(const UWorld &World, const FMythicWeaponHitSample &Sample,
                                                      const FMythicCombatQueryFilter &Filter,
                                                      TArray<FMythicCombatQueryHit> &OutCombatHits,
                                                      TArray<FMythicCombatQueryHit> &OutResourceHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryWeaponHitSample);
    const FQueryServices Services = GatherServices(World);
    QueryWeaponHitSampleInternal(Services, World, Sample, Filter, OutCombatHits, OutResourceHits);
}

void FMythicCombatQueryResolver::QueryWeaponHitSample(const FMythicCombatQueryContext &Context, const FMythicWeaponHitSample &Sample,
                                                      const FMythicCombatQueryFilter &Filter,
                                                      TArray<FMythicCombatQueryHit> &OutCombatHits,
                                                      TArray<FMythicCombatQueryHit> &OutResourceHits) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryWeaponHitSample);
    if (!Context.World) {
        OutCombatHits.Reset();
        OutResourceHits.Reset();
        return;
    }
    const FQueryServices Services = ServicesFromContext(Context);
    QueryWeaponHitSampleInternal(Services, *Context.World, Sample, Filter, OutCombatHits, OutResourceHits);
}
