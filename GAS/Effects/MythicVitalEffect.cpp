#include "MythicVitalEffect.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

TOptional<FMythicVitalEffect> FMythicVitalEffect::Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> ReadAmount) {
    const bool bTimed = Effect.DurationPolicy == EGameplayEffectDurationType::HasDuration;
    if (!bTimed && (Effect.DurationPolicy != EGameplayEffectDurationType::Instant
        || Effect.GetStackingType() != EGameplayEffectStackingType::None || !Effect.GetGrantedTags().IsEmpty())) return {};
    if (Effect.Modifiers.Num() != 1 || !FMath::IsFinite(Level) || Level <= 0.f) return {};
    const auto &Mod = Effect.Modifiers[0];
    const bool bHeal = Mod.Attribute == UMythicAttributeSet_Life::GetHealingAttribute();
    if (!bHeal && Mod.Attribute != UMythicAttributeSet_Survival::GetNourishmentChangeAttribute()) return {};
    if (Mod.ModifierOp != EGameplayModOp::AddBase || !MythicEffectTranslation::UnsupportedModifier(Mod).IsEmpty()) return {};

    const auto Read = [&](const FGameplayEffectModifierMagnitude &Magnitude, float &Value) {
        if (Magnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller) {
            const auto Tag = Magnitude.GetSetByCallerFloat().DataTag;
            const auto *Input = Tag.IsValid() ? ReadAmount(Tag) : nullptr;
            if (!Input) return false;
            Value = *Input;
        } else if (!Magnitude.GetStaticMagnitudeIfPossible(Level, Value)) {
            return false;
        }
        return FMath::IsFinite(Value) && Value > 0.f;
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

TOptional<bool> FMythicVitalEffect::TryApplySkill(UAbilitySystemComponent &Target, const FGameplayEffectSpec &Spec) {
    // Read the final spec so a Blueprint or equipped item can change the offer.
    if (!Spec.Def || Spec.GetStackCount() != 1 || !Spec.DynamicGrantedTags.IsEmpty()
        || !Spec.GetDynamicAssetTags().IsEmpty() || !Spec.CapturedTargetTags.GetSpecTags().IsEmpty()) return {};
    const auto Grant = Bind(*Spec.Def, Spec.GetLevel(), [&](FGameplayTag Tag) { return Spec.SetByCallerTagMagnitudes.Find(Tag); });
    FTimespan Period, Duration;
    if (!Grant || !FMassAbilityAmount::ReadTime(Spec.GetPeriod(), Period) || Period != Grant->Period
        || !FMassAbilityAmount::ReadTime(Spec.GetDuration(), Duration) || Duration != Grant->Duration) return {};
    return Grant->TryApply(Target, Spec.GetContext(), *Spec.CapturedSourceTags.GetAggregatedTags(), &Spec);
}

TOptional<bool> FMythicVitalEffect::TryApply(UAbilitySystemComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags, const FGameplayEffectSpec *QuerySpec) const {
    auto *Sender = Context.GetOriginalInstigatorAbilitySystemComponent();
    auto *System = Cast<UMythicAbilitySystemComponent>(&Target);
    if (!System || !System->IsOwnerActorAuthoritative() || !IsValid(Sender)
        || (!System->GameplayEffectApplicationQueries.IsEmpty() && (!IsTimed() || !QuerySpec))
        || System->OnGameplayEffectAppliedDelegateToSelf.IsBound()
        || Sender->OnGameplayEffectAppliedDelegateToTarget.IsBound()) return {};
    auto *Life = UMythicLifeComponent::FindHealthComponent(System->GetAvatarActor());
    if (!IsValid(Life) || !Life->IsInitialized()) return {};
    if (!IsTimed()) return Deliver(System, Life, Context, SourceTags);

    if (System != Sender || System->OnPeriodicGameplayEffectExecuteDelegateOnSelf.IsBound()
        || Sender->OnPeriodicGameplayEffectExecuteDelegateOnTarget.IsBound()
        || System->GetGameplayEffectCount(Definition->GetClass(), nullptr, false)) return {};
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Life->GetWorld());
    if (!Living) return {};
    return Living->VitalEffects()->Apply(*Life, *System, *this, Context, SourceTags, QuerySpec);
}

bool FMythicVitalEffect::Deliver(UMythicAbilitySystemComponent *System, UMythicLifeComponent *Life,
        FGameplayEffectContextHandle Context, const FGameplayTagContainer &SourceTags) const {
    auto *Avatar = System->GetAvatarActor();
    FGameplayEventData Event;
    if (bHeal || !Definition->GameplayCues.IsEmpty()) {
        Event.InstigatorTags = SourceTags;
        Event.TargetTags = System->GetOwnedGameplayTags();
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
    Params.GameplayEffectLevel = static_cast<int32>(Level);
    Params.AbilityLevel = Context.GetAbilityLevel();
    Params.bGameplayEffectActive = true;
    for (auto Cue : Definition->GameplayCues) {
        Params.RawMagnitude = Cue.MagnitudeAttribute == Definition->Modifiers[0].Attribute ? Amount : 0.f;
        Params.NormalizedMagnitude = Cue.NormalizeLevel(Level);
        for (const auto Tag : Cue.GameplayCueTags) System->ExecuteGameplayCueMulticast(Tag, Params);
    }
    return true;
}
