#include "MythicVitalEffect.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"

TOptional<FMythicVitalEffect> FMythicVitalEffect::Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> ReadAmount) {
    if (Effect.DurationPolicy != EGameplayEffectDurationType::Instant || Effect.Modifiers.Num() != 1
        || Effect.GetStackingType() != EGameplayEffectStackingType::None || !Effect.GetGrantedTags().IsEmpty()
        || !FMath::IsFinite(Level) || Level <= 0.f) return {};
    const auto &Mod = Effect.Modifiers[0];
    const bool bHeal = Mod.Attribute == UMythicAttributeSet_Life::GetHealingAttribute();
    if (!bHeal && Mod.Attribute != UMythicAttributeSet_Survival::GetNourishmentChangeAttribute()) return {};
    if (Mod.ModifierOp != EGameplayModOp::AddBase || !MythicEffectTranslation::UnsupportedModifier(Mod).IsEmpty()
        || !MythicEffectTranslation::UnsupportedBehavior(Effect, nullptr, true).IsEmpty()) return {};

    FMythicVitalEffect Result;
    const auto &Magnitude = Mod.ModifierMagnitude;
    if (Magnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller) {
        const auto Tag = Magnitude.GetSetByCallerFloat().DataTag;
        const auto *Value = Tag.IsValid() ? ReadAmount(Tag) : nullptr;
        if (!Value) return {};
        Result.Amount = *Value;
    } else if (!Magnitude.GetStaticMagnitudeIfPossible(Level, Result.Amount)) {
        return {};
    }
    if (!FMath::IsFinite(Result.Amount) || Result.Amount <= 0.f) return {};
    Result.Definition = &Effect;
    Result.Level = Level;
    Result.bHeal = bHeal;
    return Result;
}

TOptional<bool> FMythicVitalEffect::TryApplySkill(UAbilitySystemComponent &Target, const FGameplayEffectSpec &Spec) {
    // Read the final spec so a Blueprint or equipped item can change the offer.
    if (!Spec.Def || Spec.GetStackCount() != 1 || Spec.GetDuration() != 0.f || !Spec.DynamicGrantedTags.IsEmpty()
        || !Spec.GetDynamicAssetTags().IsEmpty() || !Spec.CapturedTargetTags.GetSpecTags().IsEmpty()) return {};
    const auto Grant = Bind(*Spec.Def, Spec.GetLevel(), [&](FGameplayTag Tag) { return Spec.SetByCallerTagMagnitudes.Find(Tag); });
    if (!Grant) return {};
    return Grant->TryApply(Target, Spec.GetContext(), *Spec.CapturedSourceTags.GetAggregatedTags());
}

TOptional<bool> FMythicVitalEffect::TryApply(UAbilitySystemComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags) const {
    auto *Sender = Context.GetOriginalInstigatorAbilitySystemComponent();
    auto *System = Cast<UMythicAbilitySystemComponent>(&Target);
    if (!System || !System->IsOwnerActorAuthoritative() || !IsValid(Sender)
        || !System->GameplayEffectApplicationQueries.IsEmpty() || System->OnGameplayEffectAppliedDelegateToSelf.IsBound()
        || Sender->OnGameplayEffectAppliedDelegateToTarget.IsBound()) return {};
    auto *Avatar = System->GetAvatarActor();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    if (!IsValid(Life) || !Life->IsInitialized()) return {};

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
