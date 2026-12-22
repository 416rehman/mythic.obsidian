#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"
#include "World/Entity/MythicEntityId.h"

class UMythicAnimNotify_SphereOverlap;
struct FMythicMassContact;

/** One living identity can change bodies mid-swing. A single resource component can own many nodes. */
struct MYTHIC_API FMythicSwingTarget {
    FMythicEntityId Entity;
    FObjectKey Object;
    int32 Instance = INDEX_NONE;

    static FMythicSwingTarget FromHit(const FHitResult& Hit);
    bool IsValid() const { return Entity.IsValid() || Object != FObjectKey{}; }
    bool operator==(const FMythicSwingTarget&) const = default;
    friend uint32 GetTypeHash(const FMythicSwingTarget& Target) {
        return Target.Entity.IsValid() ? GetTypeHash(Target.Entity) : HashCombine(GetTypeHash(Target.Object), GetTypeHash(Target.Instance));
    }
};

struct MYTHIC_API FMythicSwingContacts {
    bool Contains(const FMythicEntityId& Entity) const;
    bool Contains(const FMythicSwingTarget& Target) const { return Targets.Contains(Target); }
    int32 Count(bool bResources) const { return bResources ? Resources : Targets.Num() - Resources; }
    bool Accept(const FMythicSwingTarget &Key, int32 MaxTargets, bool bResource);
    void TakeNew(TArray<FHitResult> &Hits, int32 MaxTargets);
    void Collect(AActor &Attacker, const UObject &Action, const UMythicAnimNotify_SphereOverlap &Point,
        const UMythicAnimNotify_SphereOverlap *Previous, TArray<FHitResult> &Hits, TArray<FMythicMassContact> &MassHits);
    void Reset() { Targets.Reset(); Resources = 0; }

private:
    TSet<FMythicSwingTarget> Targets;
    int32 Resources = 0;
};

enum class EMythicAttackSourceDomain : uint8;

namespace MythicWeaponAction {
    bool IsTargetAllowedForSourceDomain(EMythicAttackSourceDomain Domain, bool bLiving, bool bDestructible, bool bResource);
    bool IsHitAllowed(const FHitResult &Hit, EMythicAttackSourceDomain Domain, const AActor *Attacker);
}
