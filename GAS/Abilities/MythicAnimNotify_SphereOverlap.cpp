
#include "MythicAnimNotify_SphereOverlap.h"

#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Settings/MythicCombatSettings.h"

bool UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
    const float Radius, const FVector &LocationOffset,
    const int32 TargetCap) {
    return FMath::IsFinite(Radius) && Radius > 0.0f
        && !LocationOffset.ContainsNaN() && TargetCap >= 0;
}

FCollisionObjectQueryParams
UMythicAnimNotify_SphereOverlap::BuildRuntimeObjectQueryParams() {
    FCollisionObjectQueryParams ObjectTypes;
    const TArray<TEnumAsByte<ECollisionChannel>> &Configured =
        GetDefault<UMythicCombatSettings>()->CombatQuery.MeleeObjectTypes;
    if (Configured.IsEmpty()) {
        ObjectTypes.AddObjectTypesToQuery(ECC_Pawn);
        ObjectTypes.AddObjectTypesToQuery(ECC_WorldDynamic);
        // Resource ISMs intentionally use the Destructible object channel. Omitting it prevents the physics query from
        // ever producing a typed resource contact, so neither combat filtering nor harvesting authorization can run.
        ObjectTypes.AddObjectTypesToQuery(ECC_Destructible);
        return ObjectTypes;
    }
    for (const ECollisionChannel Channel : Configured) {
        ObjectTypes.AddObjectTypesToQuery(Channel);
    }
    return ObjectTypes;
}

void UMythicAnimNotify_SphereOverlap::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Attacker) {
    UMythicCombatRelationshipLibrary::RemoveRefusedTargets(Hits, Attacker);
}

FMythicWeaponHitSample UMythicAnimNotify_SphereOverlap::Sweep(const FTransform &Frame,
                                                              const UMythicAnimNotify_SphereOverlap *Previous) const {
    // Keep both endpoints relative to the current pose. A turn or teleport cannot sweep across the world.
    FMythicWeaponHitSample Sample;
    Sample.AttackerTransform = Frame;
    Sample.LocalOffset = Previous ? Previous->HitboxLocationOffset : HitboxLocationOffset;
    Sample.SweepEndLocalOffset = HitboxLocationOffset;
    Sample.Radius = HitboxRadius;
    Sample.MaxTargets = MaxTargets;
    return Sample;
}
