#include "GAS/Combat/MythicSwingContacts.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicTagComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "MassEntitySubsystem.h"
#include "Resources/MythicResourceISM.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythicContact, Log, All);

namespace {
bool HasLivingAbilitySystem(const AActor *HitActor) {
    const UAbilitySystemComponent *AbilitySystem = IsValid(HitActor)
        ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(HitActor)
        : nullptr;
    return IsValid(AbilitySystem)
        && !UMythicTagComponent::Has(AbilitySystem, GAS_STATE_DEAD);
}
}

FMythicSwingTarget FMythicSwingTarget::FromHit(const FHitResult& Hit) {
    const AActor* Actor = Hit.GetActor();
    if (!::IsValid(Actor)) return {};
    const bool bResource = Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr;
    if (!bResource && HasLivingAbilitySystem(Actor)) {
        const auto Id = UMythicCombatRelationshipLibrary::ResolveEntityId(Actor);
        if (Id.IsValid()) return {Id};
    } else {
        const auto Target = FMythicDestructibleTargetIdentity::Resolve(Hit);
        if (Target.IsValid()) return {{}, FObjectKey(Target.TargetObject), Target.bPerInstance ? Target.InstanceIndex : INDEX_NONE};
        if (bResource) return {};
    }
    return {{}, FObjectKey(Actor)};
}

bool FMythicSwingContacts::Contains(const FMythicEntityId& Entity) const {
    return Entity.IsValid() && Targets.Contains(FMythicSwingTarget{Entity});
}

bool FMythicSwingContacts::Accept(const FMythicSwingTarget &Key, int32 MaxTargets, bool bResource) {
    if (!Key.IsValid() || (MaxTargets > 0 && Count(bResource) >= MaxTargets)) return false;
    bool bAlreadyHit;
    Targets.Add(Key, &bAlreadyHit);
    if (!bAlreadyHit && bResource) ++Resources;
    return !bAlreadyHit;
}

void FMythicSwingContacts::TakeNew(TArray<FHitResult>& Hits, int32 MaxTargets) {
    Hits.RemoveAll([&](const FHitResult &Hit) {
        return !Accept(FMythicSwingTarget::FromHit(Hit), MaxTargets, Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr);
    });
}

bool MythicWeaponAction::IsTargetAllowedForSourceDomain(EMythicAttackSourceDomain Domain, bool bLiving,
        bool bDestructible, bool bResource) {
    if (Domain == EMythicAttackSourceDomain::HarvestTool) return bResource;
    return Domain == EMythicAttackSourceDomain::Weapon && (bResource || bDestructible || bLiving);
}

bool MythicWeaponAction::IsHitAllowed(const FHitResult& Hit, EMythicAttackSourceDomain SourceDomain,
                                             const AActor* AvatarActor) {
    const AActor* Actor = Hit.GetActor();
    if (!IsValid(Actor) || Actor == AvatarActor) return false;
    const bool bResource = Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr;
    return IsTargetAllowedForSourceDomain(SourceDomain, !bResource && HasLivingAbilitySystem(Actor),
        !bResource && FMythicDestructibleTargetIdentity::Resolve(Hit).IsValid(), bResource);
}

void FMythicSwingContacts::Collect(AActor &Attacker, const UObject &Action, const UMythicAnimNotify_SphereOverlap &Point,
        const UMythicAnimNotify_SphereOverlap *Previous, TArray<FHitResult> &Hits, TArray<FMythicMassContact> &MassHits) {
    UWorld &World = *Attacker.GetWorld();
    auto Sample = Point.Sweep(Attacker.GetActorTransform(), Previous);
    const FVector Origin = Sample.AttackerTransform.GetLocation();
    // Only new, reachable targets spend this section's allowance.
    Sample.MaxTargets = 0;
    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = &Attacker;
    Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(&Attacker);
    Filter.HarmAction = &Action;
    Filter.ObjectQueryParams = Point.BuildRuntimeObjectQueryParams();
    Filter.bFilterByHarm = true;
    TArray<FMythicCombatQueryHit> Combat;
    TArray<FMythicCombatQueryHit> Nodes;
    FMythicCombatQueryResolver::QueryWeaponHitSample(World, Sample, Filter, Combat, Nodes);

    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const bool bUseMass = Mass && Living && Filter.SourceEntityId.IsValid();
    int32 ActorsBefore = 0;
    const auto Take = [&](TArray<FMythicCombatQueryHit> &Candidates, bool bResource) {
        for (auto &Hit : Candidates) {
            if (Point.MaxTargets > 0 && Count(bResource) >= Point.MaxTargets) break;
            if (!bResource && Contains(Hit.EntityId)) continue;
            if (!FMythicCombatQueryResolver::HasLineOfSight(World, Origin, Hit.ImpactPoint, &Attacker, Hit.Actor.Get(), false)) continue;
            if (bUseMass && Hit.Kind == EMythicCombatQueryHitKind::MassEntity) {
                const FMythicStrikeTarget Target(Hit.MassEntity, Hit.EntityId);
                if (Living->MassCombat().CanReceive(Mass->GetMutableEntityManager(), Target)) {
                    if (Accept({Hit.EntityId}, Point.MaxTargets, false))
                        MassHits.Add(FMythicMassContact{Target, Hit.ToHitResult(Origin), ActorsBefore});
                    continue;
                }
            }
            if (!bResource && !Hit.ResolveActor(World)) continue;
            auto Result = Hit.ToHitResult(Origin);
            if (!MythicWeaponAction::IsHitAllowed(Result, EMythicAttackSourceDomain::Weapon, &Attacker)) continue;
            const auto Key = FMythicSwingTarget::FromHit(Result);
            if (!Accept(Key, Point.MaxTargets, bResource)) continue;
            if (Key.Entity.IsValid()) ++ActorsBefore;
            Hits.Add(MoveTemp(Result));
        }
    };
    Take(Combat, false);
    Take(Nodes, true);
    UE_LOG(LogMythicContact, Verbose, TEXT("dispatch=%s targets=%d mass=%d"), *Attacker.GetName(), Hits.Num(), MassHits.Num());
}
