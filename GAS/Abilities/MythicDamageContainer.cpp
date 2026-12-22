#include "MythicDamageContainer.h"

#include "AbilitySystemComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Destructible.h"
#include "GameFramework/Actor.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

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

int32 MythicCombat::DispatchCombatEvent(UAbilitySystemComponent &Source, FGameplayEventData &Event,
        const FMythicStrikeTarget *Target) {
    const bool bPreHit = Event.EventTag == GAS_EVENT_DMG_PRE;
    const auto *Listeners = bPreHit && Target ? Source.GenericGameplayEventCallbacks.Find(Event.EventTag) : nullptr;
    if (Target && (!bPreHit || (Listeners && Listeners->IsBound()))) {
        auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
        auto *World = Source.GetWorld();
        auto *Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        auto *Mass = Living ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        MythicMassCombat::FEventTarget Participant;
        if (Context && Mass && Living->MassCombat().Describe(Mass->GetMutableEntityManager(), *Target, Participant)) {
            TGuardValue<const MythicMassCombat::FEventTarget *> Scope(Context->MassParticipant, &Participant);
            Event.TargetTags = Participant.Tags;
            return Source.HandleGameplayEvent(Event.EventTag, &Event);
        }
    }
    return Source.HandleGameplayEvent(Event.EventTag, &Event);
}

namespace {
void WithMassSource(const FMythicEntityId &Attacker, UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context,
        const FMythicMassDamageSource *Damage, const FGameplayEffectAttributeCaptureSpecContainer *Captures,
        TFunctionRef<void(MythicMassCombat::FAttack &)> Apply) {
    auto *Avatar = ASC.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar) != Attacker) return;
    const auto *Snapshot = Context.ActionSnapshot.Get();
    const auto *Source = Snapshot ? Snapshot->Source.Get() : nullptr;
    if (Snapshot && !Source) return;
    FGameplayTagContainer Scratch;
    if (!Damage && !Source) {
        ASC.GetOwnedGameplayTags(Scratch);
        Scratch.AppendTags(Context.ActionFacets);
    }
    const auto &Tags = Source ? Source->GetEvaluationTags(Context.ActionFacets, Scratch)
        : Damage ? *Damage->Tags.GetAggregatedTags() : Scratch;
    const auto Read = [&](const FGameplayAttribute &Attribute, const FGameplayTagContainer &TargetTags) {
        float Value = 0.f;
        if (Source) return Source->EvaluateStat(Attribute, Tags, &TargetTags, Value) ? Value : 0.f;
        FAggregatorEvaluateParameters Evaluation;
        Evaluation.SourceTags = &Tags;
        Evaluation.TargetTags = &TargetTags;
        if (Captures) {
            const FGameplayEffectAttributeCaptureDefinition Key(Attribute, EGameplayEffectAttributeCaptureSource::Source, false);
            const auto *Capture = Captures->FindCaptureSpecByDefinition(Key, true);
            if (Capture && Context.Evaluate(*Capture, Evaluation, Value)) return Value;
        }
        return Context.ReadSource(ASC, Attribute, Evaluation, Value) ? Value : 0.f;
    };
    const auto &Weapon = Damage && !Source ? Damage->DynamicTags : FGameplayTagContainer::EmptyContainer;
    const auto &Facets = Damage && !Source ? Damage->Tags.GetSpecTags() : Context.ActionFacets;
    MythicMassCombat::FAttack Attack{Attacker, Avatar->GetActorLocation(), Tags, Weapon, Facets,
        Damage ? Context.DamageOrigin : GAS_HIT_SKILL.GetTag(), Read};
    Attack.Activation = Context.SourceActivationId;
    Attack.Branch = Context.RollBranch;
    Attack.Reactions = Context.GetReactions();
    if (Source) {
        const MythicMassCombat::FAction Action{Source->StateTags, Context.SourceRolls, Snapshot->RolledDamage,
            Context.ActionShare, Snapshot->bScaleWithPrimaryStats};
        Attack.Action = &Action;
        if (Source->StateTags.HasTag(GAS_DEBUFF_WEAKENED)) Attack.Control = Source->ControlDamageMultiplier;
        Apply(Attack);
    } else {
        if (Damage && Tags.HasTag(GAS_DEBUFF_WEAKENED)) {
            Attack.Control = UMythicStatusRegistry::GetControlReductionMultiplier(&ASC, GAS_DEBUFF_WEAKENED,
                GetDefault<UMythicCombatSettings>()->WeakenedDamagePenalty);
        }
        Apply(Attack);
    }
}
}

MythicCombat::FHitRollKey MythicCombat::ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Reserved,
        UAbilitySystemComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
        const FGameplayEffectAttributeCaptureSpecContainer *Captures) {
    auto *Avatar = ASC.GetAvatarActor();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !IsValid(Avatar) || !FMythicHarmScope::Allows(Handle, Avatar->GetWorld(), Attacker, Contact.Target.Id)
        || (Context->DamageOrigin != GAS_HIT_DIRECTWEAPON && Context->DamageOrigin != GAS_HIT_SKILL)) return {};
    bool bSecondary = false;
    if (!Context->ActionSnapshot) {
        if (!UMythicDamageApplication::ValidateWeapon(Handle.GetSourceObject(), Damage.DynamicTags, bSecondary)) return {};
        // Earlier contacts can change the attacker's state. A committed cast keeps its original tags.
        Damage.Refresh(Handle);
    }
    MythicMassCombat::FReceipt Receipt;
    WithMassSource(Attacker, ASC, *Context, &Damage, Captures, [&](MythicMassCombat::FAttack &Attack) {
        Attack.bSecondary = bSecondary;
        Attack.Intents = &Context->HitIntents;
        Attack.Overrides = &Context->IntentOverrides;
        Attack.Bonus = Context->GetBonusDamageMultiplier();
        Combat.Receive(Manager, Attack, Contact, Reserved, Receipt);
    });
    if (Receipt.Key.IsValid() && IsValid(Avatar) && ASC.GetAvatarActor() == Avatar) {
        UMythicAttributeSet_Life::ReportMassHit(ASC, Handle, &Damage, Contact, Receipt);
    }
    return Receipt.Key;
}

void MythicCombat::ApplySkillStatus(const UObject &Action, AActor *Instigator, AActor *Target, FGameplayTag Status,
        float Chance, float Duration, const FGameplayEffectContextHandle &Context) {
    if (!Target || !FMythicHarmScope::Admit(Action, Instigator, Target)) return;
    const auto Key = FMythicHarmScope::StatusHit(Action, Instigator, Target);
    const FHitRolls Rolls(Key);
    if (!RollSucceeds(Chance, Rolls.Roll(ERollLane::SkillStatus))) return;
    const float Survives = SurviveChanceFromResistance(UMythicGA_Triggered::GetStatusResistance(Target, Status));
    if (!RollSucceeds(Survives, Rolls.Roll(ERollLane::ResistSkillStatus))) return;
    FMythicHarmScope::Bind(Action, Context);
    UMythicStatusRegistry::ApplyStatusToActorWithContext(Target, Status, Instigator, Duration, Context, nullptr, Key);
}

void MythicCombat::ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Key,
        UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration, TOptional<float> Gain) {
    const auto Resistance = MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus);
    WithMassSource(Attacker, ASC, Context, nullptr, nullptr, [&](const MythicMassCombat::FAttack &Attack) {
        Combat.ApplyStatus(Manager, Attack, Target, Status, Duration, Key, Resistance, Gain);
    });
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
