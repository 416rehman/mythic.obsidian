#pragma once

#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicCombatContactProxySubsystem.generated.h"

class AActor;
class APawn;
class UMassEntitySubsystem;
class UMassNavigationSubsystem;
class UMythicActionEventSubsystem;
class UMythicEntityPresentationRegistry;
class UMythicPlayerRegistrySubsystem;
class UWorld;
struct FHitResult;
struct FMythicContactProxySettings;

struct MYTHIC_API FMythicCombatWorldServices {
    UMassEntitySubsystem *Mass = nullptr;
    const UMassNavigationSubsystem *Navigation = nullptr;
    const UMythicPlayerRegistrySubsystem *Players = nullptr;
    const UMythicActionEventSubsystem *Events = nullptr;
    const UMythicEntityPresentationRegistry *Presentation = nullptr;
    const AActor *ProxyActor = nullptr;
};

struct MYTHIC_API FMythicContactProxyCandidate {
    FMassEntityHandle MassEntity;
    FMythicEntityId EntityId;
    FVector Center = FVector::ZeroVector;
    float Radius = 0.0f;
    float HalfHeight = 0.0f;
    float ViewerDistanceSq = 0.0f;
    bool bHydrated = false;
    bool bDead = false;
    bool bEngaged = false;
    float SpeedSquared = 0.0f;
};

struct MYTHIC_API FMythicContactProxyRules {
    static bool ShouldHaveProxy(bool bHydrated, bool bDead, bool bEngaged, float SpeedSquared,
                                float StationarySpeedThreshold, float ViewerDistSquared,
                                float ActivationDist, float DeactivationDist, bool bCurrentlyActive);

    static FTransform ComputeProxyTransform(const FVector &Center, float Radius, float HalfHeight,
                                            const FVector &MeshBoxExtent);
};

/**
 * Maintains one instanced static mesh of physics-only capsule proxies for stationary or engaged
 * unembodied Mass combatants near active viewers.
 */
UCLASS()
class MYTHIC_API UMythicCombatContactProxySubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Deinitialize() override;

    static const AActor *FindProxyActor(const UWorld &World);
    const AActor *GetProxyActor() const;
    const UInstancedStaticMeshComponent *GetProxyComponent() const;
    int32 GetActiveProxyCount() const { return ActiveSlots.Num(); }
    bool HasProxyForEntity(FMassEntityHandle Entity) const { return ActiveSlots.Contains(Entity); }
    bool GetProxyTransform(FMassEntityHandle Entity, FTransform &OutTransform) const;
    bool ResolveEntityFromHit(const FHitResult &Hit, FMassEntityHandle &OutMassEntity, FMythicEntityId &OutEntityId) const;

    void BindNpcMovement(APawn& Body) const;
    void SyncCandidates(TConstArrayView<FMythicContactProxyCandidate> Candidates, const FMythicContactProxySettings &Settings);
    void ResolveWorldSubsystems(FMythicCombatWorldServices &OutServices);

private:
    struct FProxySlot {
        FPrimitiveInstanceId InstanceId;
        FMythicEntityId EntityId;
        FVector LastCenter = FVector::ZeroVector;
        float LastRadius = 0.0f;
        float LastHalfHeight = 0.0f;
    };

    bool PrepareProxyActor(const FMythicContactProxySettings &Settings);

    /** Transient hidden host actor owning the shared contact proxy ISM component. */
    UPROPERTY(Transient)
    TObjectPtr<AActor> ProxyActor;

    /** Shared instanced static mesh providing physics-only contact bodies with overlaps disabled. */
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> ProxyISM;

    /** Cached Mass entity subsystem for fast repeated combat queries in this world. */
    UPROPERTY(Transient)
    TObjectPtr<UMassEntitySubsystem> CachedMassSubsystem;

    /** Cached Mass navigation subsystem owning the obstacle hash grid for this world. */
    UPROPERTY(Transient)
    TObjectPtr<UMassNavigationSubsystem> CachedNavigationSubsystem;

    /** Cached player registry subsystem for resolving player entity bindings in this world. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicPlayerRegistrySubsystem> CachedPlayerRegistry;

    /** Cached action event subsystem owning combat life state tables for this world. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicActionEventSubsystem> CachedActionEventSubsystem;

    /** Cached entity presentation registry for resolving embodied presentation components. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicEntityPresentationRegistry> CachedPresentationRegistry;

    TMap<FMassEntityHandle, FProxySlot> ActiveSlots;
    FVector CachedMeshExtent = FVector::ZeroVector;
    FSoftObjectPath CachedMeshPath;
    FName CachedCollisionProfile;
};
