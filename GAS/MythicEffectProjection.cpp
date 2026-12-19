#include "GAS/MythicEffectProjection.h"

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponent.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicStatRegistry.h"

#define LOCTEXT_NAMESPACE "MythicEffectProjection"

UE::MassAbilities::FEffectPolicy FMythicEffectProjection::LifetimeOf(const UGameplayEffect& Def) {
    using namespace UE::MassAbilities;
    FEffectPolicy Policy;
    switch (Def.DurationPolicy) {
    case EGameplayEffectDurationType::Instant: return Policy;
    case EGameplayEffectDurationType::Infinite: Policy.Lifetime = ELifetime::Infinite; break;
    case EGameplayEffectDurationType::HasDuration: Policy.Lifetime = ELifetime::Timed; break;
    }
    if (Def.Period.GetValueAtLevel(1.f) > 0.f) {
        Policy.bExecuteOnApply = Def.bExecutePeriodicEffectOnApplication;
        switch (Def.PeriodicInhibitionPolicy) {
        case EGameplayEffectPeriodInhibitionRemovedPolicy::NeverReset: break;
        case EGameplayEffectPeriodInhibitionRemovedPolicy::ResetPeriod: Policy.Resume = EResume::Restart; break;
        case EGameplayEffectPeriodInhibitionRemovedPolicy::ExecuteAndResetPeriod: Policy.Resume = EResume::Execute; break;
        }
    }
    if (Def.GetStackingType() == EGameplayEffectStackingType::None) return Policy;
    Policy.Group = Def.GetStackingType() == EGameplayEffectStackingType::AggregateBySource ? EGroupBy::Source : EGroupBy::Target;
    Policy.Limit = Def.GetStackLimitCount();
    if (Def.bDenyOverflowApplication) Policy.Overflow = Def.bClearStackOnOverflow ? EOverflow::Clear : EOverflow::Deny;
    Policy.bResetPeriod = Def.StackPeriodResetPolicy == EGameplayEffectStackingPeriodPolicy::ResetOnSuccessfulApplication;
    if (Policy.Lifetime == ELifetime::Timed) {
        switch (Def.StackDurationRefreshPolicy) {
        case EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication: break;
        case EGameplayEffectStackingDurationPolicy::NeverRefresh: Policy.Reapply = EReapply::Keep; break;
        case EGameplayEffectStackingDurationPolicy::ExtendDuration: Policy.Reapply = EReapply::Extend; break;
        }
        switch (Def.GetStackExpirationPolicy()) {
        case EGameplayEffectStackingExpirationPolicy::ClearEntireStack: break;
        case EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration: Policy.Expiry = EExpiry::LoseStack; break;
        case EGameplayEffectStackingExpirationPolicy::RefreshDuration: Policy.Expiry = EExpiry::Renew; break;
        }
    }
    return Policy;
}

namespace MythicEffectTranslation {
FText UnsupportedBehavior(const UGameplayEffect& Effect) {
    if (!Effect.GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint)
        || Effect.GetClass()->GetSuperClass() != UGameplayEffect::StaticClass()) {
        return LOCTEXT("Parent", "Review the parent effect for inherited gameplay before converting.");
    }
    if (!Effect.Executions.IsEmpty()) return LOCTEXT("Execution", "Port the execution calculations and their captures first.");
    if (!Effect.GameplayCues.IsEmpty()) return LOCTEXT("Cue", "Review cue tags and magnitudes with the presentation bindings.");
    if (Effect.FindComponent<UGameplayEffectComponent>()) return LOCTEXT("Component", "Review the effect components and their rules.");
    if (!Effect.OverflowEffects.IsEmpty()) return LOCTEXT("Chained", "Review triggered effects on overflow.");
    if (!Effect.GetAssetTags().IsEmpty() || !Effect.GetBlockedAbilityTags().IsEmpty()) {
        return LOCTEXT("Blocked", "Review asset tags and blocked abilities.");
    }
    return {};
}

FText UnsupportedModifier(const FGameplayModifierInfo& Mod) {
    if (!Mod.Attribute.IsValid() || !Mod.Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet::StaticClass())) {
        return LOCTEXT("Attribute", "Choose an attribute owned by a Mythic attribute set.");
    }
    if (Mod.EvaluationChannelSettings.GetEvaluationChannel() != EGameplayModEvaluationChannel::Channel0) {
        return LOCTEXT("Channel", "Review the modifier evaluation order before converting.");
    }
    if (!Mod.SourceTags.IsEmpty() || !Mod.TargetTags.IsEmpty()) return LOCTEXT("Tags", "Review modifier tag requirements.");
    return {};
}

bool ReadStat(const FGameplayAttribute& Attribute, const FMythicStatRegistry& Registry,
              FMassAbilityParameter& Stat, FMassAbilityParameter& Capacity, FText& Error) {
    const auto* Definition = Attribute.IsValid() ? Registry.FindStat(Attribute) : nullptr;
    if (!Definition || !Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet::StaticClass())) {
        Error = LOCTEXT("Stat", "Choose a registered Mythic stat.");
        return false;
    }
    const auto Fixed = [](float Value, bool bDiscard) {
        return FMassAbilityLimit{EMassAbilityLimitMode::Fixed, Value, {}, bDiscard};
    };
    const auto* Set = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
    Stat = {Definition->StatTag, Attribute.GetNumericValue(Set)};
    if (const auto* Pair = Set->FindBoundedPairByCurrent(Attribute)) {
        const auto* Cap = Registry.FindStat(Pair->MaximumAttribute);
        if (!Cap) {
            Error = FText::Format(LOCTEXT("MissingLimit", "Register the maximum stat for {0}."), FText::FromString(Attribute.GetName()));
            return false;
        }
        const auto Maximum = Cap->StatTag;
        Capacity = {Maximum, Pair->MaximumAttribute.GetNumericValue(Set)};
        Capacity.Minimum = Fixed(Pair->MaximumFloor, true);
        Stat.Minimum = Fixed(Pair->CurrentFloor, true);
        Stat.Maximum = {EMassAbilityLimitMode::Value, 0.f, Maximum,
            Pair->BaseOverflowPolicy == EMythicAttributeBaseOverflowPolicy::Discard};
    } else if (const auto* Upper = Set->FindBoundedPairByMaximum(Attribute)) {
        Stat.Minimum = Fixed(Upper->MaximumFloor, true);
    } else if (const auto Limits = Set->GetFixedLimits(Attribute); Limits.Reason) {
        Stat.Minimum = Fixed(Limits.Minimum, Limits.bClampBase);
        if (Limits.Maximum < MAX_flt) Stat.Maximum = Fixed(Limits.Maximum, Limits.bClampBase);
    }
    return true;
}
}

bool FMythicPassiveProjection::Translate(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
                                        float Level, int32 Priority, FText& Error) {
    Error = MythicEffectTranslation::UnsupportedBehavior(Effect);
    if (!Error.IsEmpty()) return false;
    if (Effect.DurationPolicy != EGameplayEffectDurationType::Infinite || Effect.Period != FScalableFloat{}
        || Effect.GetStackingType() != EGameplayEffectStackingType::None || !Effect.GetGrantedTags().IsEmpty()
        || Effect.Modifiers.IsEmpty() || !FMath::IsFinite(Level) || Level <= 0.f) {
        Error = LOCTEXT("Passive", "Choose a permanent modifier without periodic work, granted tags or shared stacks. Set a positive level.");
        return false;
    }

    FMythicPassiveProjection Next;
    const auto Include = [&](const FMassAbilityParameter& Stat) {
        if (Stat.Key.IsValid() && !Next.Parameters.ContainsByPredicate([&](const auto& Row) { return Row.Key == Stat.Key; })) {
            Next.Parameters.Add(Stat);
        }
    };
    for (const auto& Modifier : Effect.Modifiers) {
        Error = MythicEffectTranslation::UnsupportedModifier(Modifier);
        if (!Error.IsEmpty()) return false;
        auto& Rule = Next.Modifiers.AddDefaulted_GetRef();
        switch (Modifier.ModifierOp) {
        case EGameplayModOp::AddBase: Rule.Operation = EMassAbilityOperation::AddBase; break;
        case EGameplayModOp::Override: Rule.Operation = EMassAbilityOperation::Override; break;
        case EGameplayModOp::MultiplyCompound: Rule.Operation = EMassAbilityOperation::MultiplyCompound; break;
        default:
            Error = LOCTEXT("Operation", "Use an addition, compound multiplier or replacement for a passive bonus.");
            return false;
        }
        if (!Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(Level, Rule.Magnitude) || !FMath::IsFinite(Rule.Magnitude)) {
            Error = LOCTEXT("PassiveMagnitude", "Use a finite value determined at the selected level.");
            return false;
        }
        FMassAbilityParameter Stat, Capacity;
        if (!MythicEffectTranslation::ReadStat(Modifier.Attribute, Registry, Stat, Capacity, Error)) return false;
        Include(Stat);
        Include(Capacity);
        Rule.Parameter = Stat.Key;
        Rule.Priority = Priority;
    }
    *this = MoveTemp(Next);
    return true;
}

FText FMythicEffectProjection::Unsupported(const UGameplayEffect& Effect) {
    auto Error = MythicEffectTranslation::UnsupportedBehavior(Effect);
    if (!Error.IsEmpty()) return Error;
    if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || Effect.Period != FScalableFloat{}
        || Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
        || Effect.DurationMagnitude.GetSetByCallerFloat().DataTag != GAS_SETBYCALLER_DURATION) {
        return LOCTEXT("Duration", "Choose a nonperiodic buff using the shared duration input.");
    }
    if (!(Effect.MaxDurationMagnitude == FGameplayEffectModifierMagnitude{})) {
        return LOCTEXT("Extension", "Review the maximum duration on a refreshed stack.");
    }
    const auto Stacking = Effect.GetStackingType();
    if (Stacking != EGameplayEffectStackingType::None && (Stacking != EGameplayEffectStackingType::AggregateByTarget
        || Effect.GetStackLimitCount() <= 0 || Effect.bDenyOverflowApplication)) {
        return LOCTEXT("Stack", "Choose independent copies or a limited stack per recipient that accepts reapplication.");
    }
    if (Effect.Modifiers.Num() != 1) return LOCTEXT("Modifier", "Choose a single additive modifier.");
    const auto& Mod = Effect.Modifiers[0];
    Error = MythicEffectTranslation::UnsupportedModifier(Mod);
    if (!Error.IsEmpty()) return Error;
    if (Mod.ModifierOp != EGameplayModOp::AddBase
        || Mod.ModifierMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
        || Mod.ModifierMagnitude.GetSetByCallerFloat().DataTag != GAS_SETBYCALLER_GENERIC) {
        return LOCTEXT("Amount", "Choose an additive modifier using the shared amount input.");
    }
    return {};
}

FMassAbilityPreview FMythicEffectProjection::Preview(float Seconds) const {
    auto* Effect = NewObject<UMassAbilityEffect>();
    Effect->Effect = Buff;
    auto* Profile = NewObject<UMassAbilityProfile>();
    const auto Inputs = Layout();
    Profile->Parameters.Append(Inputs.GetData(), Inputs.Num());
    FMassAbilityPreviewEffect Step;
    Step.Effect = Effect;
    Step.WaitSeconds = Seconds;
    return Profile->PreviewSequence({}, {}, {Step}, nullptr, {}, 0.f);
}

bool FMythicEffectProjection::Translate(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
                                       float Magnitude, float Duration, FText& Error) {
    Error = Unsupported(Effect);
    if (!Error.IsEmpty()) return false;
    FMythicEffectProjection Compiled;
    if (!Compiled.Bind(Effect, Registry, Magnitude, Duration, Error, {}, false) || !Compiled.Buff.Validate(Error)) return false;
    *this = MoveTemp(Compiled);
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
bool FMythicEffectProjection::CompareValues(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
                                           float Magnitude, float Duration, FText& Error,
                                           FGameplayTag ApplicationTag, bool bFromEvent) {
    if (!bFromEvent && !ApplicationTag.IsValid() && Effect.Period.GetValueAtLevel(1.f) == 0.f) {
        return Translate(Effect, Registry, Magnitude, Duration, Error);
    }
    return Bind(Effect, Registry, Magnitude, Duration, Error, ApplicationTag, bFromEvent);
}
#endif

bool FMythicEffectProjection::Bind(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
                                  float Magnitude, float Duration, FText& Error,
                                  FGameplayTag ApplicationTag, bool bFromEvent) {
    if (Effect.Modifiers.Num() != 1 || Effect.Modifiers[0].ModifierOp != EGameplayModOp::AddBase
        || Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
        || Effect.Modifiers[0].ModifierMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller) {
        Error = LOCTEXT("Shape", "The effect needs one additive change with a caller amount and duration.");
        return false;
    }
    const auto& Attribute = Effect.Modifiers[0].Attribute;
    const auto Caller = Effect.Modifiers[0].ModifierMagnitude.GetSetByCallerFloat().DataTag;
    const auto Time = Effect.DurationMagnitude.GetSetByCallerFloat().DataTag;
    FTimespan Seconds;
    if (!Caller.IsValid() || !Time.IsValid() || !FMath::IsFinite(Magnitude)
        || !FMassAbilityAmount::ReadTime(Duration, Seconds) || Seconds.IsZero()) {
        Error = LOCTEXT("Inputs", "Supply a finite amount and a positive duration for the two caller tags.");
        return false;
    }
    *this = {};
    if (!MythicEffectTranslation::ReadStat(Attribute, Registry, Values[Recipient], Values[Capacity], Error)) return false;
    const auto Policy = LifetimeOf(Effect);
    Buff.ApplicationTag = ApplicationTag;
    Buff.Lifetime = EMassEffectLifetime(Policy.Lifetime);
    Buff.Group = EMassEffectGrouping(Policy.Group);
    Buff.Limit = Policy.Limit;
    Buff.Overflow = EMassEffectOverflow(Policy.Overflow);
    Buff.Reapply = EMassEffectReapply(Policy.Reapply);
    Buff.Expiry = EMassEffectExpiry(Policy.Expiry);
    Buff.bResetPeriod = Policy.bResetPeriod;
    Buff.bScaleWithStacks = Effect.bFactorInStackCount;
    Buff.bExecuteOnApply = Policy.bExecuteOnApply;
    Buff.Resume = EMassEffectResume(Policy.Resume);
    Buff.Period.Fixed = Effect.Period.GetValueAtLevel(1.f);
    Buff.GrantedTags = Effect.GetGrantedTags();
    Buff.Duration.Value = Time;
    const FGameplayTag Capture = bFromEvent ? FGameplayTag{} : Caller;
    if (Buff.Period.Fixed > 0.f) {
        Buff.Outputs.Add({Values[Recipient].Key, EMassAbilityOperation::AddBase, 1.f, {}, Capture, bFromEvent});
    } else {
        auto& Change = Buff.Modifiers.Add_GetRef({Values[Recipient].Key, EMassAbilityOperation::AddBase, 1.f, Capture});
        Change.bScaleByEvent = bFromEvent;
    }
    Values[Amount] = {Caller, Magnitude};
    Values[Lifetime] = {Time, Duration};
    return true;
}

#undef LOCTEXT_NAMESPACE

#endif
