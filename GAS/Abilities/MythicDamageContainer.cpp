#include "MythicDamageContainer.h"

#include "Components/PrimitiveComponent.h"
#include "Destructible.h"
#include "GameFramework/Actor.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"

bool FMythicMassDamageSource::Capture(const UGameplayEffect *Application, const FGameplayEffectContextHandle &Context,
        FGameplayTagContainer ActionTags) {
    if (!MythicWeaponDamage::CanApplyToMass(Application)) return false;
    Effect = Application;
    DynamicTags = MoveTemp(ActionTags);
    auto &SpecTags = Tags.GetSpecTags();
    SpecTags = Effect->GetAssetTags();
    SpecTags.AppendTags(DynamicTags);
    Refresh(Context);
    return true;
}

void FMythicMassDamageSource::Refresh(const FGameplayEffectContextHandle &Context) {
    auto &ActorTags = Tags.GetActorTags();
    ActorTags.Reset();
    Context.GetOwnedGameplayTags(ActorTags, Tags.GetSpecTags());
}

FMythicDestructibleTargetIdentity
FMythicDestructibleTargetIdentity::ResolveActor(const AActor *Actor) {
    if (!::IsValid(Actor)
        || !Actor->GetClass()->ImplementsInterface(
            UDestructible::StaticClass())) {
        return {};
    }
    return {Actor, INDEX_NONE, false};
}

FMythicDestructibleTargetIdentity
FMythicDestructibleTargetIdentity::Resolve(const FHitResult &Hit) {
    const AActor *HitActor = Hit.GetActor();
    if (!::IsValid(HitActor)) {
        return {};
    }

    const UPrimitiveComponent *HitComponent = Hit.GetComponent();
    if (::IsValid(HitComponent)
        && HitComponent->GetClass()->ImplementsInterface(
            UDestructible::StaticClass())) {
        return {HitComponent, Hit.Item, true};
    }
    return ResolveActor(HitActor);
}

void FMythicDamageContainerSpec::AddTargets(
    const TArray<FHitResult> &HitResults,
    const TArray<AActor *> &TargetActors, const UMythicGameplayAbility *Ability) {
    const AActor *Attacker = Ability ? Ability->GetAvatarActorFromActorInfo() : nullptr;
    const auto Admit = [&](const AActor *Target) {
        return IsValid(Target) && (!Ability || FMythicHarmScope::Admit(*Ability, Attacker, Target));
    };
    for (const FHitResult &HitResult : HitResults) {
        if (!Admit(HitResult.GetActor())) {
            continue;
        }

        FGameplayAbilityTargetData_SingleTargetHit *TargetHit =
            new FGameplayAbilityTargetData_SingleTargetHit();
        TargetHit->HitResult = HitResult;

        if (FMythicDestructibleTargetIdentity::Resolve(HitResult).IsValid()) {
            DestructibleTargetsHandle.Add(TargetHit);
        }
        else {
            TargetsHandle.Add(TargetHit);
        }
    }

    if (TargetActors.Num() > 0) {
        FGameplayAbilityTargetData_ActorArray *DestructibleActors = nullptr;
        FGameplayAbilityTargetData_ActorArray *Actors = nullptr;
        for (AActor *Actor : TargetActors) {
            if (!Admit(Actor)) {
                continue;
            }

            auto *&Group = FMythicDestructibleTargetIdentity::ResolveActor(Actor).IsValid() ? DestructibleActors : Actors;
            if (!Group) {
                Group = new FGameplayAbilityTargetData_ActorArray();
            }
            Group->TargetActorArray.Add(Actor);
        }

        if (DestructibleActors) {
            DestructibleTargetsHandle.Add(DestructibleActors);
        }
        if (Actors) {
            TargetsHandle.Add(Actors);
        }
    }
}
