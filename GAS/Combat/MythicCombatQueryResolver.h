#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "Engine/HitResult.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "Mass/EntityHandle.h"
#include "Templates/UniquePtr.h"
#include "World/Entity/MythicEntityId.h"

class AActor;
class UMassEntitySubsystem;
class UMassNavigationSubsystem;
class UMythicActionEventSubsystem;
class UMythicGameplayAbility;
class UPrimitiveComponent;
class UWorld;
struct FAgentRadiusFragment;
struct FMassEntityManager;
struct FMythicCombatCapsuleFragment;
struct FMythicCombatQuerySettings;

struct MYTHIC_API FMythicCombatCapsule {
    FVector Center = FVector::ZeroVector;
    float Radius = 0.0f;
    float HalfHeight = 0.0f;

    bool IsValid() const {
        return FMath::IsFinite(Radius) && FMath::IsFinite(HalfHeight) && Radius > 0.0f && HalfHeight >= Radius
            && !Center.ContainsNaN();
    }

    FVector ClosestAxisPoint(const FVector &Point) const {
        const double Extent = static_cast<double>(HalfHeight) - Radius;
        return {Center.X, Center.Y, FMath::Clamp(Point.Z, Center.Z - Extent, Center.Z + Extent)};
    }

    static FMythicCombatCapsule ResolveForActor(const AActor &Actor);

    static bool IntersectSphere(const FVector &SphereCenter, float SphereRadius, const FMythicCombatCapsule &Capsule,
                                FVector &OutImpactPoint, FVector &OutImpactNormal, float &OutDistance);

    static bool IntersectRay(const FVector &RayStart, const FVector &RayDir, float RayLength,
                             const FMythicCombatCapsule &Capsule, float ExtraRadius,
                             float &OutT, FVector &OutImpactPoint, FVector &OutImpactNormal);

    static FMythicCombatCapsule ResolveFromFragments(const FVector &EntityLocation,
                                                     const FMythicCombatCapsuleFragment *Capsule,
                                                     const FAgentRadiusFragment *AgentRadius,
                                                     const FMythicCombatQuerySettings &Settings);

    static FMythicCombatCapsule ResolveForMassEntity(const FMassEntityManager &Manager, FMassEntityHandle Entity,
                                                     const FMythicCombatQuerySettings &Settings);
};

enum class EMythicCombatQueryHitKind : uint8 {
    MassEntity,
    Actor,
    Resource
};

enum class EMythicCombatAgentFlags : uint8 {
    None = 0,
    DeadTag = 1 << 0,
    ConditionDead = 1 << 1,
    ConditionDowned = 1 << 2,
    HasCondition = 1 << 3
};
ENUM_CLASS_FLAGS(EMythicCombatAgentFlags);

struct MYTHIC_API FMythicCombatAgentSnapshot {
    FMythicCombatCapsule Capsule;
    FMythicEntityId EntityId;
    uint32 Stamp = 0;
    int32 SerialNumber = 0;
    EMythicCombatAgentFlags Flags = EMythicCombatAgentFlags::None;

    bool HasDeadTag() const { return EnumHasAnyFlags(Flags, EMythicCombatAgentFlags::DeadTag); }
    bool IsConditionDead() const { return EnumHasAnyFlags(Flags, EMythicCombatAgentFlags::ConditionDead); }
    bool IsConditionDowned() const { return EnumHasAnyFlags(Flags, EMythicCombatAgentFlags::ConditionDowned); }
    bool HasConditionFragment() const { return EnumHasAnyFlags(Flags, EMythicCombatAgentFlags::HasCondition); }
};

struct MYTHIC_API FMythicCombatQueryHit {
    EMythicCombatQueryHitKind Kind = EMythicCombatQueryHitKind::Actor;
    FMythicEntityId EntityId;
    FMassEntityHandle MassEntity;
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<UPrimitiveComponent> Component;
    int32 Item = INDEX_NONE;
    int32 FaceIndex = INDEX_NONE;
    FName BoneName = NAME_None;
    FVector ImpactPoint = FVector::ZeroVector;
    FVector ImpactNormal = FVector::UpVector;
    float Distance = 0.0f;
    bool bHasPhysicsHit = false;
    bool bBlockingHit = true;

    /** Looking up an existing recipient must not turn a Mass hit into a request for an actor. */
    AActor *ResolveActor(const UWorld &World);
    FHitResult ToHitResult(const FVector &Origin) const;
};

struct MYTHIC_API FMythicCombatQueryFilter {
    const AActor *SourceActor = nullptr;
    FMythicEntityId SourceEntityId;
    const UMythicGameplayAbility *HarmScopeAbility = nullptr;
    FCollisionObjectQueryParams ObjectQueryParams = FCollisionObjectQueryParams(ECC_Pawn);
    bool bIncludeMassEntities = true;
    bool bIncludeActors = true;
    bool bExcludeSource = true;
    bool bExcludeDead = true;
    bool bExcludeDowned = false;
    bool bFilterByHarm = false;
    bool bRequireLineOfSight = false;
    bool bUseCone = false;
    bool bHorizontalCone = false;
    FVector ConeDirection = FVector::ZeroVector;
    float ConeCosine = -1.0f;
    int32 MaxResults = 0;
    bool bRequireAbilityTarget = false;
    bool bCallerRanksSphere = false;
};

struct MYTHIC_API FMythicWeaponHitSample {
    static void OrderAndCapHits(TArray<FMythicCombatQueryHit>& Hits, const FVector& Origin, int32 Limit);

    FTransform AttackerTransform = FTransform::Identity;
    FVector LocalOffset = FVector::ZeroVector;
    FVector SweepEndLocalOffset = FVector::ZeroVector;
    float Radius = 0.0f;
    int32 MaxTargets = 0;
    EMythicAttackSourceDomain SourceDomain = EMythicAttackSourceDomain::Weapon;
};

/**
 * Reusable per-frame combat query snapshot storing flat Mass capsule and life state for O(1) lookup across bursts of queries.
 */
struct MYTHIC_API FMythicCombatQueryContext {
    struct FMassQueryRunner;
    enum class EActorQueries : uint8 { CacheBounds, Direct };

    FMythicCombatQueryContext();
    ~FMythicCombatQueryContext();
    FMythicCombatQueryContext(FMythicCombatQueryContext &&) noexcept;
    FMythicCombatQueryContext &operator=(FMythicCombatQueryContext &&) noexcept;
    FMythicCombatQueryContext(const FMythicCombatQueryContext &) = delete;
    FMythicCombatQueryContext &operator=(const FMythicCombatQueryContext &) = delete;

    void Capture(const UWorld &InWorld, EActorQueries ActorQueries = EActorQueries::CacheBounds);
    void MarkEntityDead(FMassEntityHandle Entity);

    bool IsValid() const { return World != nullptr; }
    const UWorld *GetWorld() const { return World; }
    const FMassEntityManager *GetEntityManager() const { return EntityManager; }
    const UMassNavigationSubsystem *GetNavigationSubsystem() const { return Navigation; }
    const UMythicActionEventSubsystem *GetActionEventSubsystem() const { return Events; }
    const AActor *GetProxyActor() const { return ProxyActor; }
    FMassQueryRunner *GetQueryRunner() const { return QueryRunner.Get(); }

    const FMythicCombatAgentSnapshot *FindSnapshot(const FMassEntityHandle Entity) const {
        if (!Entity.IsSet() || !Agents.IsValidIndex(Entity.Index)) {
            return nullptr;
        }
        const FMythicCombatAgentSnapshot &Snap = Agents[Entity.Index];
        return (Snap.Stamp == SnapshotStamp && Snap.SerialNumber == Entity.SerialNumber) ? &Snap : nullptr;
    }

private:
    friend class FMythicCombatQueryResolver;

    const UWorld *World = nullptr;
    UMassEntitySubsystem *Mass = nullptr;
    const FMassEntityManager *EntityManager = nullptr;
    const UMassNavigationSubsystem *Navigation = nullptr;
    const UMythicActionEventSubsystem *Events = nullptr;
    const AActor *ProxyActor = nullptr;
    uint32 SnapshotStamp = 0;
    TArray<FMythicCombatAgentSnapshot> Agents;
    TUniquePtr<FMassQueryRunner> QueryRunner;
};

/** A batch shares the proxy exclusion. Point tests can run in parallel without resolving actors. */
class MYTHIC_API FMythicCombatSight {
public:
    explicit FMythicCombatSight(const UWorld& World);
    FMythicCombatSight(const UWorld& World, const AActor* Proxy, const AActor* Source);
    bool Allows(const FVector& From, const FVector& To, const AActor* Target = nullptr) const;

private:
    const UWorld& World;
    FCollisionQueryParams Params;
};

class MYTHIC_API FMythicCombatQueryResolver {
public:
    static bool HasLineOfSight(const UWorld &World, const FVector &From, const FVector &To,
                               const AActor *IgnoreSource = nullptr, const AActor *TargetActor = nullptr,
                               bool bApplyHeightOffset = false);

    static bool HasLineOfSight(const FMythicCombatQueryContext &Context, const FVector &From, const FVector &To,
                               const AActor *IgnoreSource = nullptr, const AActor *TargetActor = nullptr,
                               bool bApplyHeightOffset = false);

    /** Visit unordered Mass matches for a caller that owns ranking. Disable actors and leave MaxResults at zero.
     * Keep the grid unchanged during the visit. Returns false for an unsupported filter or unavailable query.
     */
    static bool VisitMassSphere(const FMythicCombatQueryContext &Context, const FVector &Center, float Radius,
                                const FMythicCombatQueryFilter &Filter,
                                TFunctionRef<void(FMassEntityHandle, const FMythicEntityId &)> Visit);

    static void QuerySphere(const UWorld &World, const FVector &Center, float Radius,
                            const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits);

    static void QuerySphere(const FMythicCombatQueryContext &Context, const FVector &Center, float Radius,
                            const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits);

    /** Sweep a movement segment without collecting or sorting hits. A stationary subject passes nobody. */
    static bool CrossedEnemy(const UWorld &World, const FMythicEntityId &Source, const FVector &Start,
                             const FVector &End, float Radius);

    static void QuerySweep(const UWorld &World, const FVector &Start, const FVector &End, float Radius,
                           const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits);

    static void QuerySweep(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End, float Radius,
                           const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits);

    static bool QueryRay(const UWorld &World, const FVector &Start, const FVector &End,
                         const FMythicCombatQueryFilter &Filter, FMythicCombatQueryHit &OutHit,
                         float *OutBlockingDistance = nullptr);

    static bool QueryRay(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End,
                         const FMythicCombatQueryFilter &Filter, FMythicCombatQueryHit &OutHit,
                         float *OutBlockingDistance = nullptr);

    static void QueryRayAll(const UWorld &World, const FVector &Start, const FVector &End,
                            const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits,
                            float *OutBlockingDistance = nullptr);

    static void QueryRayAll(const FMythicCombatQueryContext &Context, const FVector &Start, const FVector &End,
                            const FMythicCombatQueryFilter &Filter, TArray<FMythicCombatQueryHit> &OutHits,
                            float *OutBlockingDistance = nullptr);

    static void QueryWeaponHitSample(const UWorld &World, const FMythicWeaponHitSample &Sample,
                                     const FMythicCombatQueryFilter &Filter,
                                     TArray<FMythicCombatQueryHit> &OutCombatHits,
                                     TArray<FMythicCombatQueryHit> &OutResourceHits);

    static void QueryWeaponHitSample(const FMythicCombatQueryContext &Context, const FMythicWeaponHitSample &Sample,
                                     const FMythicCombatQueryFilter &Filter,
                                     TArray<FMythicCombatQueryHit> &OutCombatHits,
                                     TArray<FMythicCombatQueryHit> &OutResourceHits);
};
