#include "MythicVitalEffect.h"

#include "Abilities/GameplayAbilityTypes.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTagComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

TOptional<FMythicVitalEffect> FMythicVitalEffect::Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied) {
    const bool bTimed = Effect.DurationPolicy == EGameplayEffectDurationType::HasDuration;
    if (!bTimed && (Effect.DurationPolicy != EGameplayEffectDurationType::Instant
        || Effect.GetStackingType() != EGameplayEffectStackingType::None || !Effect.GetGrantedTags().IsEmpty())) return {};
    if (Effect.Modifiers.Num() != 1 || !FMath::IsFinite(Level) || Level <= 0.f) return {};
    const auto &Mod = Effect.Modifiers[0];
    const bool bHeal = Mod.Attribute == UMythicAttributeSet_Life::GetHealingAttribute();
    if (!bHeal && Mod.Attribute != UMythicAttributeSet_Survival::GetNourishmentChangeAttribute()) return {};
    if (Mod.ModifierOp != EGameplayModOp::AddBase || !MythicEffectTranslation::UnsupportedModifier(Mod).IsEmpty()) return {};

    const auto Read = [&](const FGameplayEffectModifierMagnitude &Magnitude, float &Value) {
        return MythicEffectTranslation::ReadAmount(Magnitude, Level, Supplied, Value) && Value > 0.f;
    };

    FMythicVitalEffect Result;
    if (!Read(Mod.ModifierMagnitude, Result.Amount)) return {};
    if (bTimed) {
        float Seconds = 0.f;
        if (!(Effect.MaxDurationMagnitude == FGameplayEffectModifierMagnitude{})
            || !Read(Effect.DurationMagnitude, Seconds) || !FMassAbilityAmount::ReadTime(Seconds, Result.Duration)
            || !FMassAbilityAmount::ReadTime(Effect.Period.GetValueAtLevel(Level), Result.Period)
            || Result.Period.IsZero() || Effect.Period.GetValueAtLevel(1.f) <= 0.f) return {};
    }
    if (Effect.GetGrantedTags().IsEmpty()) {
        if (!MythicEffectTranslation::UnsupportedBehavior(Effect, nullptr, true).IsEmpty()) return {};
    } else {
        FMassEffectSpec Grant;
        if (!MythicEffectTranslation::UnsupportedBehavior(Effect, &Grant, true).IsEmpty()
            || !Grant.Target.IsEmpty() || !Grant.Ongoing.IsEmpty() || !Grant.RemoveWhen.IsEmpty()) return {};
    }
    Result.Definition = &Effect;
    Result.Level = Level;
    Result.bHeal = bHeal;
    return Result;
}

bool FMythicVitalEffect::Give(UMythicCombatComponent &Target, const UGameplayEffect &Effect, float Level, float Amount,
        const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags) {
    const auto Grant = Bind(Effect, Level, [&](FGameplayTag Tag) { return Tag == GAS_SETBYCALLER_GENERIC ? &Amount : nullptr; });
    return Grant && Grant->TryApply(Target, Context, SourceTags);
}

bool FMythicVitalEffect::TryApply(UMythicCombatComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags) const {
    auto *Life = Target.IsOwnerActorAuthoritative() ? UMythicLifeComponent::FindHealthComponent(Target.GetAvatarActor()) : nullptr;
    if (!IsValid(Life) || !Life->IsInitialized()) return false;
    if (!IsTimed()) return Deliver(&Target, Life, Context, SourceTags);
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Life->GetWorld());
    return Living && FMythicGameplayEffectContext::FindSource(Context) == &Target
        && Living->VitalEffects()->Apply(*Life, Target, *this, Context, SourceTags);
}

bool FMythicVitalEffect::Deliver(UMythicCombatComponent *System, UMythicLifeComponent *Life,
        FGameplayEffectContextHandle Context, const FGameplayTagContainer &SourceTags) const {
    auto *Avatar = System->GetAvatarActor();
    FGameplayEventData Event;
    if (bHeal || !Definition->GameplayCues.IsEmpty()) {
        Event.InstigatorTags = SourceTags;
        Event.TargetTags = UMythicTagComponent::Read(System);
    }
    if (bHeal) {
        Event.ContextHandle = Context;
        Event.EventMagnitude = Amount;
        Event.Instigator = Context.GetOriginalInstigator();
        Event.Target = Avatar;
        Event.OptionalObject = Definition;
        Event.EventTag = GAS_EVENT_HEAL_DELIVERED;
        UMythicAttributeSet_Life::AppendHitTags(Context, Event.InstigatorTags);
        if (!Life->ReceiveHealing(Event)) return false;
    } else if (!Life->AdjustNeeds({Amount})) {
        return false;
    }

    if (Definition->GameplayCues.IsEmpty() || !IsValid(System) || System->GetAvatarActor() != Avatar) return true;
    FGameplayCueParameters Params(Context);
    Params.AggregatedSourceTags = MoveTemp(Event.InstigatorTags);
    Params.AggregatedTargetTags = MoveTemp(Event.TargetTags);
    System->ExecuteEffectCues(*Definition, Params, Level, Definition->Modifiers[0].Attribute, Amount);
    return true;
}
