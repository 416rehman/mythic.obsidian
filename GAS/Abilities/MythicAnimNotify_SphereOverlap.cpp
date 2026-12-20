
#include "MythicAnimNotify_SphereOverlap.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "Abilities/GameplayAbilityTargetTypes.h"
#include "Animation/ActiveMontageInstanceScope.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Resources/MythicResourceISM.h"
#include "Settings/MythicCombatSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythicContact, Log, All);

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
    UE_LOG(LogMythicContact, Verbose, TEXT("notify=%s montage=%d active=%d origin=%s yaw=%.1f"),
        *GetName(), MontageContext ? MontageContext->MontageInstanceID : INDEX_NONE, ActiveAttack != nullptr,
        *Attacker->GetActorLocation().ToString(), Attacker->GetActorRotation().Yaw);
    const UMythicAnimNotify_SphereOverlap *Previous = nullptr;
    if (!ActiveAttack || SourceDomain == EMythicAttackSourceDomain::Invalid || !ActiveAttack->ResolveContact(*this, Previous)) {
        return;
    }

    FMythicHarmScope Harm(*ActiveAttack, Attacker);
    FGameplayAbilityTargetDataHandle TargetData;
    TArray<FMythicMassContact> MassHits;
    if (SourceDomain == EMythicAttackSourceDomain::Weapon) {
        if (!IsRuntimeQueryConfigurationValid(HitboxRadius, HitboxLocationOffset, MaxTargets)) {
            return;
        }
        auto Sample = Sweep(Attacker->GetActorTransform(), Previous);
        const FVector Origin = Sample.AttackerTransform.GetLocation();
        // Apply the section limit after filtering out non-combat actors.
        Sample.MaxTargets = 0;

        FMythicCombatQueryFilter Filter;
        Filter.SourceActor = Attacker;
        Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Attacker);
        Filter.HarmScopeAbility = ActiveAttack;
        Filter.ObjectQueryParams = BuildRuntimeObjectQueryParams();
        Filter.bFilterByHarm = true;

        TArray<FMythicCombatQueryHit> ResolvedCombatHits;
        TArray<FMythicCombatQueryHit> ResolvedResourceHits;
        FMythicCombatQueryResolver::QueryWeaponHitSample(*World, Sample, Filter, ResolvedCombatHits, ResolvedResourceHits);

        UE_LOG(LogMythicContact, Verbose, TEXT("sample=%s combat=%d resource=%d"),
            *GetName(), ResolvedCombatHits.Num(), ResolvedResourceHits.Num());

        const auto &Contacts = ActiveAttack->GetContacts();
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        const bool bUseMass = Mass && Living && Filter.SourceEntityId.IsValid()
            && UMythicWeaponAttackAbility::UsesDefaultWeaponAttackTargetFilter(ActiveAttack->GetClass());
        auto ConvertAndFilter = [&](TArray<FMythicCombatQueryHit>& Source, TArray<FHitResult>& OutHits, bool bResources) {
            const int32 AlreadyHit = Contacts.Count(bResources);
            if (Source.IsEmpty() || (MaxTargets > 0 && AlreadyHit >= MaxTargets)) return;
            const int32 Remaining = MaxTargets > 0 ? MaxTargets - AlreadyHit : Source.Num();
            OutHits.Reserve(FMath::Min(Remaining, Source.Num()));
            TSet<FMythicSwingTarget, DefaultKeyFuncs<FMythicSwingTarget>, TInlineSetAllocator<4>> Seen;
            int32 ActorsBefore = 0;
            for (auto &Hit : Source) {
                if (OutHits.Num() + (bResources ? 0 : MassHits.Num()) >= Remaining) break;
                if (!bResources && Contacts.Contains(Hit.EntityId)) continue;
                // Both ends of the sweep can be beyond a wall.
                if (!FMythicCombatQueryResolver::HasLineOfSight(*World, Origin,
                    Hit.ImpactPoint, Attacker, Hit.Actor.Get(), false)) {
                    UE_LOG(LogMythicContact, Verbose, TEXT("occluded=%s"), *Hit.EntityId.ToDebugString());
                    continue;
                }
                if (bUseMass && Hit.Kind == EMythicCombatQueryHitKind::MassEntity) {
                    const FMythicStrikeTarget Target(Hit.MassEntity, Hit.EntityId);
                    if (Living->MassCombat().CanReceive(Mass->GetMutableEntityManager(), Target)) {
                        bool bSeen;
                        Seen.Add(FMythicSwingTarget{Hit.EntityId}, &bSeen);
                        if (!bSeen) MassHits.Add(FMythicMassContact{Target, Hit.ToHitResult(Origin), ActorsBefore});
                        continue;
                    }
                }
                if (Hit.Kind != EMythicCombatQueryHitKind::Resource) {
                    const AActor* Claimed = Hit.ClaimTarget(*World);
                    UE_LOG(LogMythicContact, Verbose, TEXT("claim=%s actor=%s"), *Hit.EntityId.ToDebugString(), *GetNameSafe(Claimed));
                    if (!Claimed) continue;
                }
                auto Result = Hit.ToHitResult(Origin);
                if (!UMythicWeaponAttackAbility::IsHitAllowed(Result, SourceDomain, Attacker)) continue;
                const auto Key = FMythicSwingTarget::FromHit(Result);
                if (!Key.IsValid() || Contacts.Contains(Key)) continue;
                bool bSeen;
                Seen.Add(Key, &bSeen);
                if (bSeen) continue;
                if (Key.Entity.IsValid()) ++ActorsBefore;
                OutHits.Add(MoveTemp(Result));
            }
        };

        // Nearby resources and combat targets have separate budgets so one group cannot crowd out the other.
        TArray<FHitResult> CombatOrDestructibleHits;
        TArray<FHitResult> ResourceHits;
        ConvertAndFilter(ResolvedCombatHits, CombatOrDestructibleHits, false);
        ConvertAndFilter(ResolvedResourceHits, ResourceHits, true);
        if (CombatOrDestructibleHits.IsEmpty() && ResourceHits.IsEmpty() && MassHits.IsEmpty()) {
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
    // Only this server montage sample can supply Mass identities to the synchronous event.
    UMythicWeaponAttackAbility::FSampleContacts Confirmed{this, MassHits};
    TGuardValue<UMythicWeaponAttackAbility::FSampleContacts *> Scope(ActiveAttack->PendingContacts, &Confirmed);
    UE_LOG(LogMythicContact, Verbose, TEXT("dispatch=%s targets=%d mass=%d"), *GetNameSafe(EventTarget), TargetData.Num(), MassHits.Num());
    UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(EventTarget, SendToEventWithTag, Payload);
}
