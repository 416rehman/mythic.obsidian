
#include "MythicAnimNotify_SphereOverlap.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "Abilities/GameplayAbilityTargetTypes.h"
#include "Animation/ActiveMontageInstanceScope.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Resources/MythicResourceISM.h"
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

void UMythicAnimNotify_SphereOverlap::OrderAndCapHits(TArray<FHitResult> &Hits, const FVector &Origin, int32 MaxTargets) {
    Hits.Sort([&Origin](const FHitResult &A, const FHitResult &B) {
        return FVector::DistSquared(A.ImpactPoint, Origin) < FVector::DistSquared(B.ImpactPoint, Origin);
    });
    if (MaxTargets > 0 && Hits.Num() > MaxTargets) {
        Hits.SetNum(MaxTargets);
    }
}

void UMythicAnimNotify_SphereOverlap::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Attacker) {
    UMythicCombatRelationshipLibrary::RemoveRefusedTargets(Hits, Attacker);
}

void UMythicAnimNotify_SphereOverlap::Notify(USkeletalMeshComponent *MeshComp, UAnimSequenceBase *Animation,
                                             const FAnimNotifyEventReference &EventReference) {
    Super::Notify(MeshComp, Animation, EventReference);

    AActor *Attacker = MeshComp ? MeshComp->GetOwner() : nullptr;
    UWorld *World = Attacker ? Attacker->GetWorld() : nullptr;
    if (!Attacker || !Attacker->HasAuthority() || !World
        || !SendToEventWithTag.IsValid()) {
        return;
    }

    const UE::Anim::FAnimNotifyMontageInstanceContext *MontageContext =
        EventReference.GetContextData<
            UE::Anim::FAnimNotifyMontageInstanceContext>();
    UMythicWeaponAttackAbility *ActiveAttack = Cast<UMythicWeaponAttackAbility>(
        MontageContext
            ? UMythicWeaponAttackAbility::ResolveMontageActivationToken(
                  MeshComp, MontageContext->MontageInstanceID)
            : nullptr);
    const EMythicAttackSourceDomain SourceDomain = ActiveAttack
        ? ActiveAttack->GetActiveSourceDomain()
        : EMythicAttackSourceDomain::Invalid;
    if (!ActiveAttack
        || SourceDomain == EMythicAttackSourceDomain::Invalid) {
        return;
    }

    FMythicHarmScope Harm(*ActiveAttack, Attacker);
    FGameplayAbilityTargetDataHandle TargetData;
    if (SourceDomain == EMythicAttackSourceDomain::Weapon) {
        if (!IsRuntimeQueryConfigurationValid(HitboxRadius, HitboxLocationOffset, MaxTargets)) {
            return;
        }
        const FVector Origin = Attacker->GetActorTransform().TransformPosition(HitboxLocationOffset);
        FMythicWeaponHitSample Sample;
        Sample.AttackerTransform = Attacker->GetActorTransform();
        Sample.LocalOffset = HitboxLocationOffset;
        Sample.SweepEndLocalOffset = HitboxLocationOffset;
        Sample.Radius = HitboxRadius;
        Sample.SourceDomain = SourceDomain;

        FMythicCombatQueryFilter Filter;
        Filter.SourceActor = Attacker;
        Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Attacker);
        Filter.HarmScopeAbility = ActiveAttack;
        Filter.ObjectQueryParams = BuildRuntimeObjectQueryParams();
        Filter.bFilterByHarm = true;

        TArray<FMythicCombatQueryHit> ResolvedCombatHits;
        TArray<FMythicCombatQueryHit> ResolvedResourceHits;
        FMythicCombatQueryResolver::QueryWeaponHitSample(*World, Sample, Filter, ResolvedCombatHits, ResolvedResourceHits);

        auto ConvertAndFilter = [&](TArray<FMythicCombatQueryHit> &Source, TArray<FHitResult> &OutHits) {
            if (Source.IsEmpty()) {
                return;
            }
            OutHits.Reserve(Source.Num());
            for (auto &Hit : Source) {
                if (Hit.Kind != EMythicCombatQueryHitKind::Resource && !Hit.ClaimTarget(*World)) continue;
                OutHits.Add(Hit.ToHitResult());
            }
            UMythicWeaponAttackAbility::FilterTargetHitsForSourceDomain(OutHits, SourceDomain, Attacker);
            UMythicWeaponAttackAbility::NormalizeUniqueTargetHits(OutHits, Attacker, SourceDomain);
            OrderAndCapHits(OutHits, Origin, MaxTargets);
        };

        // Nearby resources and combat targets have separate budgets so one group cannot crowd out the other.
        TArray<FHitResult> CombatOrDestructibleHits;
        TArray<FHitResult> ResourceHits;
        ConvertAndFilter(ResolvedCombatHits, CombatOrDestructibleHits);
        ConvertAndFilter(ResolvedResourceHits, ResourceHits);
        if (CombatOrDestructibleHits.IsEmpty() && ResourceHits.IsEmpty()) {
            return;
        }

        auto AppendTargetData = [&](const TArray<FHitResult> &Hits) {
            for (const FHitResult &Hit : Hits) {
                auto *Entry = new FGameplayAbilityTargetData_SingleTargetHit();
                Entry->HitResult = Hit;
                TargetData.Add(Entry);
            }
        };
        AppendTargetData(CombatOrDestructibleHits);
        AppendTargetData(ResourceHits);
    }

    FGameplayEventData Payload;
    Payload.EventTag = SendToEventWithTag;
    Payload.Instigator = Attacker;
    // OptionalObject identifies the exact authored temporal sample. OptionalObject2 binds that sample to the active
    // montage instance, so concurrent attacks reusing the same animation asset cannot consume one another's event.
    Payload.OptionalObject = this;
    Payload.OptionalObject2 = ActiveAttack;
    Payload.TargetData = TargetData;

    const APawn *AttackerPawn = Cast<APawn>(Attacker);
    AActor *EventTarget = AttackerPawn && AttackerPawn->GetController() ? Cast<AActor>(AttackerPawn->GetController()) : Attacker;
    UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(EventTarget, SendToEventWithTag, Payload);
}
