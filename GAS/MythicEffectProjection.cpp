#include "GAS/MythicEffectProjection.h"

#include "Algo/BinarySearch.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicMMC_PrimaryFromLevel.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagRequirementsGameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "MassAbilities/ModifierPlan.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicStatRegistry.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "MythicEffectProjection"

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

const FMythicTriggerSpec* FMythicReactionProjection::SingleRule(const UTalentDefinition& Talent, FText& Error) {
    if (Talent.Triggers.Num() != 1) {
        Error = LOCTEXT("SingleStatus", "Choose a triggered talent with one status rule. Review other abilities and multiple rules separately.");
        return nullptr;
    }
    return &Talent.Triggers[0];
}

void FMythicReactionProjection::ExampleFacing(const FMythicTriggerSpec& Rule, TMap<FGameplayTag, float>& Measurements) {
    if (const auto Arc = Rule.Condition.RequiredFacing; Arc != EMythicTriggerFacing::Any) {
        const float Facing = Arc == EMythicTriggerFacing::Front ? 1.f : Arc == EMythicTriggerFacing::Behind ? -1.f : 0.f;
        Measurements.Add(GAS_MEASURE_OTHER_FACING_OWNER, Facing);
    }
}

bool FMythicReactionProjection::ReadRolls(const FAbilityDefinition& Grant, const FAbilityRollSpec& Copy,
        FMassAbilityGrantRolls& Out, FText& Error) const {
    if (Copy.RolledAttributes.Num() != Grant.ParameterRolls.Num()) {
        Error = LOCTEXT("MissingRoll", "Each item needs one value for every rolled parameter.");
        return false;
    }
    FMassAbilityGrantRolls Next;
    for (const auto& [Key, Def] : Grant.ParameterRolls) {
        const auto* Roll = Copy.RolledAttributes.FindByPredicate([Key](const auto& Field) { return Field.Tag == Key; });
        const bool bChance = Key == Reaction.Chance.Value;
        if (!Key.IsValid() || !Roll || !(Def.Min >= 0.f && Def.Min <= Roll->Value && Roll->Value <= Def.Max)
            || !FMath::IsFinite(Def.Max) || (bChance && Def.Max > 1.f)
            || (!bChance && Key != Reaction.Magnitude.Value && Key != Reaction.Duration.Value && Key != Reaction.Targeting.Radius.Value)) {
            Error = FText::Format(LOCTEXT("RolledInput", "Check the value, range and binding of {0} on this item."),
                FText::FromName(Key.GetTagName()));
            return false;
        }
        Next.Values.Add(Key, Roll->Value);
    }
    Out = MoveTemp(Next);
    return true;
}

bool FMythicReactionProjection::Translate(const FMythicTriggerSpec& Rule, FText& Error) {
    const auto& Gate = Rule.Condition;
    if (!Rule.CanApplyToMass() || Gate.RequiredFacing > EMythicTriggerFacing::Flank
        || (Rule.Target != EMythicTriggerTarget::Self && Rule.Target != EMythicTriggerTarget::Other)) {
        Error = LOCTEXT("StatusOnly", "Choose an event, a status and a valid facing option.");
        return false;
    }
    if (Gate.SourceHealthMin < 0.f || Gate.SourceHealthMax > 1.f || Gate.TargetHealthMin < 0.f || Gate.TargetHealthMax > 1.f
        || !(Rule.Chance >= 0.f && Rule.Chance <= 1.f)) {
        Error = LOCTEXT("Fractions", "Chance and health fractions must be between zero and one.");
        return false;
    }

    FMythicReactionProjection Next;
    auto& Health = Next.Parameters.Add_GetRef({GAS_MEASURE_HEALTH_FRACTION, 1.f});
    Health.Minimum.Mode = Health.Maximum.Mode = EMassAbilityLimitMode::Fixed;
    Health.Maximum.Fixed = 1.f;
    const auto Value = [&](FMassAbilityAmount& Amount, FGameplayTag Tag, float Default) {
        if (!FMath::IsFinite(Default) || Default < 0.f || Tag == GAS_MEASURE_HEALTH_FRACTION) return false;
        Amount = {Tag, Default};
        if (!Tag.IsValid()) return true;
        const auto* Existing = Next.Parameters.FindByPredicate([Tag](const auto& Row) { return Row.Key == Tag; });
        if (Existing) return Existing->Base == Default;
        Next.Parameters.Add({Tag, Default});
        return true;
    };
    auto& Spec = Next.Reaction;
    if (!Value(Spec.Chance, Rule.ChanceParameter, Rule.Chance)
        || !Value(Spec.Duration, Rule.DurationParameter, Rule.Duration)
        || !Value(Spec.Targeting.Radius, Rule.RadiusParameter, Rule.Radius)) {
        Error = LOCTEXT("Defaults", "Use finite nonnegative amounts and one default per parameter. Keep health fraction separate.");
        return false;
    }
    if (Gate.RequiredFacing != EMythicTriggerFacing::Any) {
        if (!FMath::IsFinite(Gate.FacingThreshold)) {
            Error = LOCTEXT("Facing", "Choose a finite facing threshold from zero to one.");
            return false;
        }
        const float Limit = FMath::Clamp(Gate.FacingThreshold, 0.f, 1.f);
        using ETest = EMassMeasureComparison;
        if (Gate.RequiredFacing == EMythicTriggerFacing::Front) {
            Spec.Tests.Add({GAS_MEASURE_OTHER_FACING_OWNER, ETest::AtLeast, {}, Limit});
        } else if (Gate.RequiredFacing == EMythicTriggerFacing::Behind) {
            // At zero the front check already owns the perpendicular direction.
            Spec.Tests.Add({GAS_MEASURE_OTHER_FACING_OWNER, Limit > 0.f ? ETest::AtMost : ETest::Below, {}, -Limit});
        } else {
            Spec.Tests.Add({GAS_MEASURE_OTHER_FACING_OWNER, ETest::Above, {}, -Limit});
            Spec.Tests.Add({GAS_MEASURE_OTHER_FACING_OWNER, ETest::Below, {}, Limit});
        }
    }
    Spec.Listen = Rule.TriggerEvent;
    Spec.Response = Rule.StatusToApply;
    Spec.Target = Rule.Target == EMythicTriggerTarget::Self ? EMassReactionSubject::Owner : EMassReactionSubject::Other;
    Spec.EveryNth = Rule.EveryNthEvent;
    Spec.Cooldown.Fixed = Rule.InternalCooldown;
    Spec.Targeting.MaxTargets = Rule.MaxTargets;
    Spec.Owner = Gate.SourceQuery;
    Spec.TargetTags = Gate.TargetQuery;
    if (Gate.RequiredWorldTag.IsValid()) Spec.World = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredWorldTag);
    if (Gate.RequiredEventTag.IsValid()) Spec.Action = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredEventTag);
    Spec.Ranges = {{EMassReactionSubject::Owner, GAS_MEASURE_HEALTH_FRACTION, Gate.SourceHealthMin, Gate.SourceHealthMax},
        {Spec.Target, GAS_MEASURE_HEALTH_FRACTION, Gate.TargetHealthMin, Gate.TargetHealthMax}};
    if (!Spec.Validate(Error)) return false;
    *this = MoveTemp(Next);
    return true;
}

#endif

UE::MassAbilities::FEffectPolicy MythicEffectTranslation::LifetimeOf(const UGameplayEffect& Def) {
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

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
namespace MythicEffectTranslation {
void BindLifetime(const UGameplayEffect& Effect, FMassEffectSpec& Buff) {
    const auto Policy = LifetimeOf(Effect);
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
}

}
#endif

namespace MythicEffectTranslation {
FGameplayTagQuery RequirementQuery(const FGameplayTagRequirements& Rules) {
    const auto Filter = Rules.ConvertTagFieldsToTagQuery();
    if (Filter.IsEmpty()) return Rules.TagQuery;
    if (Rules.TagQuery.IsEmpty()) return Filter;
    FGameplayTagQueryExpression Simple, Advanced, Both;
    Filter.GetQueryExpr(Simple);
    Rules.TagQuery.GetQueryExpr(Advanced);
    Both.AllExprMatch().AddExpr(Simple).AddExpr(Advanced);
    return FGameplayTagQuery::BuildQuery(Both);
}

bool ReadTagGrant(const UGameplayEffect& Effect, FMassEffectSpec& Buff) {
    // FindComponent returns just the first match. Any further component can change what happens.
    for (TFieldIterator<FArrayProperty> Field(UGameplayEffect::StaticClass()); Field; ++Field) {
        const auto* Item = CastField<FObjectPropertyBase>(Field->Inner);
        if (!Item || Item->PropertyClass != UGameplayEffectComponent::StaticClass()) continue;
        FScriptArrayHelper Components(*Field, Field->ContainerPtrToValuePtr<void>(&Effect));
        bool bGrant = false;
        const UTargetTagRequirementsGameplayEffectComponent* Requirements = nullptr;
        for (int32 I = 0; I < Components.Num(); ++I) {
            const auto* Component = Item->GetObjectPropertyValue(Components.GetRawPtr(I));
            if (!Component) return false;
            if (!bGrant && Component->GetClass() == UTargetTagsGameplayEffectComponent::StaticClass()) {
                bGrant = true;
            } else if (!Requirements && Component->GetClass() == UTargetTagRequirementsGameplayEffectComponent::StaticClass()) {
                Requirements = CastChecked<UTargetTagRequirementsGameplayEffectComponent>(Component);
            } else {
                return false;
            }
        }
        if (!bGrant || Effect.GetGrantedTags().IsEmpty()) return false;
        if (Requirements) {
            Buff.Target = RequirementQuery(Requirements->ApplicationTagRequirements);
            Buff.Ongoing = RequirementQuery(Requirements->OngoingTagRequirements);
            Buff.RemoveWhen = RequirementQuery(Requirements->RemovalTagRequirements);
        }
        return true;
    }
    return false;
}

FText UnsupportedParts(const UGameplayEffect& Effect, FMassEffectSpec* Grant, bool bHandlesCues) {
    if (!Effect.Executions.IsEmpty()) return LOCTEXT("Execution", "Port the execution calculations and their captures first.");
    if (!bHandlesCues && !Effect.GameplayCues.IsEmpty()) return LOCTEXT("Cue", "Review cue tags and magnitudes with the presentation bindings.");
    if (Grant ? !ReadTagGrant(Effect, *Grant) : Effect.FindComponent<UGameplayEffectComponent>() != nullptr) {
        return LOCTEXT("Component", "Review the effect components and their rules.");
    }
    if (!Effect.OverflowEffects.IsEmpty()) return LOCTEXT("Chained", "Review triggered effects on overflow.");
    if (!Effect.GetAssetTags().IsEmpty() || !Effect.GetBlockedAbilityTags().IsEmpty()) {
        return LOCTEXT("Blocked", "Review asset tags and blocked abilities.");
    }
    return {};
}

FText UnsupportedBehavior(const UGameplayEffect& Effect, FMassEffectSpec* Grant, bool bHandlesCues) {
    if (Effect.GetClass()->GetSuperClass() != UGameplayEffect::StaticClass()) {
        return LOCTEXT("Parent", "Review the parent effect for inherited gameplay before converting.");
    }
    return UnsupportedParts(Effect, Grant, bHandlesCues);
}

FText UnsupportedStart(const UGameplayEffect& Effect) {
    if (Effect.GetClass()->GetSuperClass() != UGameplayEffect::StaticClass()) {
        return LOCTEXT("StartParent", "Create it as a direct child of Gameplay Effect.");
    }
    if ((Effect.DurationPolicy != EGameplayEffectDurationType::Instant && Effect.DurationPolicy != EGameplayEffectDurationType::Infinite)
        || Effect.Period.GetValueAtLevel(1.f) != 0.f || Effect.GetStackingType() != EGameplayEffectStackingType::None) {
        return LOCTEXT("StartTime", "Use an instant effect for starting values or an infinite one for derived stats, without a period or stacking.");
    }
    const auto Error = UnsupportedParts(Effect, nullptr, false);
    if (Error.IsEmpty()) return {};
    return LOCTEXT("StartParts", "Remove its tags, cues, executions and components. A default effect can only change stats.");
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

bool ReadAmount(const FGameplayEffectModifierMagnitude& Magnitude, float Level, FSuppliedAmounts Supplied, float& Out) {
    if (Magnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller) {
        const auto Tag = Magnitude.GetSetByCallerFloat().DataTag;
        const auto* Value = Tag.IsValid() ? Supplied(Tag) : nullptr;
        if (!Value) return false;
        Out = *Value;
    } else if (!Magnitude.GetStaticMagnitudeIfPossible(Level, Out)) {
        return false;
    }
    return FMath::IsFinite(Out);
}

bool ReadAmounts(const UGameplayEffect& Effect, float Level, FSuppliedAmounts Supplied, TArray<float, TInlineAllocator<4>>& Out) {
    Out.SetNumUninitialized(Effect.Modifiers.Num());
    for (int32 I = 0; I < Out.Num(); ++I) {
        if (!ReadAmount(Effect.Modifiers[I].ModifierMagnitude, Level, Supplied, Out[I])) return false;
    }
    return true;
}

FText UnsupportedAmount(const FGameplayModifierInfo& Mod) {
    const auto Error = UnsupportedModifier(Mod);
    if (!Error.IsEmpty()) return Error;
    float Value = 0.f;
    return Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Value) && FMath::IsFinite(Value) ? FText::GetEmpty()
        : LOCTEXT("Amount", "Set its magnitude to a Scalable Float with a number or a curve by level.");
}

FText UnsupportedModifiers(const UGameplayEffect& Effect, TFunctionRef<FText(const FGameplayModifierInfo&)> Check) {
    for (int32 I = 0; I < Effect.Modifiers.Num(); ++I) {
        const auto& Mod = Effect.Modifiers[I];
        auto Error = Check(Mod);
        if (Error.IsEmpty() && Mod.Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet_Survival::StaticClass())) {
            Error = LOCTEXT("Gauge", "Choose a stat other than food, water, warmth or wetness.");
        }
        if (!Error.IsEmpty()) {
            return FText::Format(LOCTEXT("ModifierEntry", "Modifier {0} ({1}): {2}"), I, FText::FromString(Mod.Attribute.GetName()), Error);
        }
    }
    return {};
}

FText UnsupportedAdditions(const UGameplayEffect& Effect) {
    return UnsupportedModifiers(Effect, [](const FGameplayModifierInfo& Mod) {
        auto Error = UnsupportedAmount(Mod);
        if (Error.IsEmpty() && Mod.ModifierOp != EGameplayModOp::AddBase) {
            Error = LOCTEXT("Addition", "Set its operation to Add (Base), so recovery can be planned while the character is away.");
        }
        return Error;
    });
}

bool PaysStatusDamage(const UGameplayEffect& Effect) {
    return Effect.Executions.Num() == 1 && Effect.Executions[0].CalculationClass == UMythicStatusDamage::StaticClass();
}

FText UnsupportedStatus(const UGameplayEffect& Effect, FGameplayTagQuery& Recipients) {
    if (Effect.GetClass()->GetSuperClass() != UGameplayEffect::StaticClass()) {
        return LOCTEXT("StatusParent", "Create it as a direct child of Gameplay Effect.");
    }
    if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || !(Effect.MaxDurationMagnitude == FGameplayEffectModifierMagnitude{})) {
        return LOCTEXT("StatusTime", "Give it a duration and clear its maximum duration.");
    }
    const auto Stacking = Effect.GetStackingType();
    const bool bBySource = Stacking == EGameplayEffectStackingType::AggregateBySource;
    if ((!bBySource && Stacking != EGameplayEffectStackingType::AggregateByTarget)
        || Effect.GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack) {
        return LOCTEXT("StatusStack", "Set stacking to Aggregate by Source or Aggregate by Target, and its expiration to Clear Entire Stack.");
    }
    if (bBySource && Effect.bFactorInStackCount) {
        return LOCTEXT("StatusFactor", "Turn off Factor in Stack Count. The status already adds up what each application rolled.");
    }
    const bool bPulse = PaysStatusDamage(Effect);
    if (bPulse != (Effect.Period.GetValueAtLevel(1.f) != UGameplayEffect::NO_PERIOD) || (!bPulse && !Effect.Executions.IsEmpty())) {
        return LOCTEXT("StatusPulse", "For damage over time, set a period and one Mythic Status Damage execution. Otherwise clear both.");
    }
    if (bPulse) {
        const auto& Execution = Effect.Executions[0];
        if (!bBySource || !Effect.Modifiers.IsEmpty() || !Execution.CalculationModifiers.IsEmpty()
            || !Execution.ConditionalGameplayEffects.IsEmpty() || !Execution.PassedInTags.IsEmpty()) {
            return LOCTEXT("StatusPayment", "Damage over time stacks by source. Clear its modifiers and everything under the execution except the calculation.");
        }
        if (Effect.bExecutePeriodicEffectOnApplication
            || Effect.StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::NeverReset
            || Effect.PeriodicInhibitionPolicy != EGameplayEffectPeriodInhibitionRemovedPolicy::NeverReset) {
            return LOCTEXT("StatusRhythm", "Turn off Execute Periodic Effect on Application, and set both period reset policies to Never Reset.");
        }
    }
    if (!Effect.GameplayCues.IsEmpty()) return LOCTEXT("StatusCue", "Clear its cues. The status plays its own Onset Cue Tag.");
    if (!Effect.OverflowEffects.IsEmpty() || !Effect.GetBlockedAbilityTags().IsEmpty()) {
        return LOCTEXT("StatusExtras", "Clear its overflow effects and blocked ability tags.");
    }
    FMassEffectSpec Grant;
    if (!ReadTagGrant(Effect, Grant)) {
        return LOCTEXT("StatusTags", "Grant a state tag to the target. Only tag requirements may sit beside it.");
    }
    if (!Grant.Ongoing.IsEmpty() || !Grant.RemoveWhen.IsEmpty()) {
        return LOCTEXT("StatusRules", "Clear its ongoing and removal tag requirements. A status lasts until its time is up or something removes it.");
    }
    Recipients = Grant.Target;
    return UnsupportedModifiers(Effect, &UnsupportedAmount);
}

FText UnsupportedExposure(const UGameplayEffect& Effect) {
    if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || Effect.Period.GetValueAtLevel(1.f) != 0.f
        || Effect.DurationMagnitude.GetSetByCallerFloat().DataTag != GAS_SETBYCALLER_STATUS_DURATION) {
        return LOCTEXT("ExposureTime", "Give it a duration set by caller with SetByCaller.Status.Duration and no period.");
    }
    if (Effect.GetStackingType() != EGameplayEffectStackingType::AggregateByTarget || Effect.GetStackLimitCount() != 1) {
        return LOCTEXT("ExposureStack", "Set stacking to Aggregate by Target with a limit of 1.");
    }
    FMassEffectSpec Grant;
    const auto Error = UnsupportedBehavior(Effect, &Grant);
    if (!Error.IsEmpty()) return Error;
    if (!Grant.Target.IsEmpty() || !Grant.Ongoing.IsEmpty() || !Grant.RemoveWhen.IsEmpty()) {
        return LOCTEXT("ExposureTags", "Clear its tag requirements. The hazard decides who is exposed.");
    }
    return UnsupportedAdditions(Effect);
}

FText UnsupportedNeed(const UGameplayEffect& Effect) {
    if (Effect.DurationPolicy != EGameplayEffectDurationType::Infinite || Effect.Period.GetValueAtLevel(1.f) != 0.f
        || Effect.GetStackingType() != EGameplayEffectStackingType::None) {
        return LOCTEXT("NeedTime", "Make it infinite with no period or stacking. It ends when the need recovers.");
    }
    const auto Error = UnsupportedBehavior(Effect);
    return Error.IsEmpty() ? UnsupportedAdditions(Effect) : Error;
}

FText UnsupportedHold(const UGameplayEffect& Effect, bool bOwnCopy) {
    if (Effect.DurationPolicy == EGameplayEffectDurationType::Instant || Effect.Period.GetValueAtLevel(1.f) != 0.f) {
        return LOCTEXT("HoldTime", "Make it infinite or give it a duration, and clear its period.");
    }
    if (bOwnCopy && Effect.GetStackingType() != EGameplayEffectStackingType::None) {
        return LOCTEXT("HoldStack", "Set stacking to None. Each source keeps its own copy and the copies add up.");
    }
    FMassEffectSpec Grant;
    const auto Error = UnsupportedBehavior(Effect, Effect.GetGrantedTags().IsEmpty() ? nullptr : &Grant);
    if (!Error.IsEmpty()) return Error;
    if (!Grant.Target.IsEmpty() || !Grant.Ongoing.IsEmpty() || !Grant.RemoveWhen.IsEmpty()) {
        return LOCTEXT("HoldTags", "Clear its tag requirements. Whoever grants it decides when it applies.");
    }
    const auto Reads = [](const FGameplayEffectModifierMagnitude& Magnitude) {
        float Value;
        return ReadAmount(Magnitude, 1.f, [Any = 0.f](FGameplayTag) { return &Any; }, Value);
    };
    if (Effect.DurationPolicy == EGameplayEffectDurationType::HasDuration && !Reads(Effect.DurationMagnitude)) {
        return LOCTEXT("HoldLength", "Set its duration to a Scalable Float, or to Set By Caller with a data tag such as SetByCaller.Duration.");
    }
    return UnsupportedModifiers(Effect, [&](const FGameplayModifierInfo& Mod) {
        const auto Problem = UnsupportedModifier(Mod);
        if (!Problem.IsEmpty() || Reads(Mod.ModifierMagnitude)) return Problem;
        return LOCTEXT("HoldAmount", "Set its magnitude to a Scalable Float, or to Set By Caller with a data tag such as SetByCaller.Generic.");
    });
}

bool Contribution(float& Factor, TConstArrayView<float> Args, TConstArrayView<float> Params) {
    float Sum = 0.f;
    int32 I = 0;
    for (float Value : Args) {
        Sum += FMythicStatContributionRules::ResolveBonus(Value, Params[I], Params[I + 1], Params[I + 2]);
        I += 3;
    }
    Factor = UMythicMMC_StatContribution::MakeMultiplicativeFactor(Sum);
    return true;
}

/** The first half of Params holds the XP where each level begins. The second half holds what each level adds. */
bool LevelGrowth(float& Amount, TConstArrayView<float> Args, TConstArrayView<float> Params) {
    const int32 Levels = Params.Num() / 2;
    Amount = Params[Levels + FMath::Max(0, Algo::UpperBound(Params.Left(Levels), Args[0]) - 1)];
    return true;
}

bool BindGrowth(const FGameplayModifierInfo& Mod, const UMythicMMC_PrimaryFromLevel& Growth, TArray<FGameplayAttribute>& Keys,
                UE::MassAbilities::FModifierCalculation& Out) {
    const auto& Xp = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    const auto* Combat = UProficiencyDefinition::FindByProgressAttribute(Xp);
    if (!Combat || Mod.ModifierOp != EGameplayModOp::AddBase) return false;
    const int32 Levels = FMath::Max(1, Combat->MaxLevel);
    Out.Compute = LevelGrowth;
    Out.Reads = {Keys.AddUnique(Xp)};
    Out.Parameters.Reserve(Levels * 2);
    for (int32 Level = 1; Level <= Levels; ++Level) Out.Parameters.Add(UProficiencyDefinition::CalcCumulativeXPForLevel(Level, Combat));
    for (int32 Level = 1; Level <= Levels; ++Level) Out.Parameters.Add(Growth.GrowthAtLevel(Level));
    return true;
}

bool BindCalculation(const FGameplayModifierInfo& Mod, TArray<FGameplayAttribute>& Keys, UE::MassAbilities::FModifierCalculation& Out) {
    const auto Class = Mod.ModifierMagnitude.GetCustomMagnitudeCalculationClass();
    if (!Class || Class->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UGameplayModMagnitudeCalculation, CalculateBaseMagnitude))) return false;
    FCustomCalculationBasedFloat Plain;
    Plain.CalculationClassMagnitude = Class;
    if (!(Mod.ModifierMagnitude == FGameplayEffectModifierMagnitude(Plain))) return false;
    if (const auto* Growth = Cast<UMythicMMC_PrimaryFromLevel>(Class->GetDefaultObject())) return BindGrowth(Mod, *Growth, Keys, Out);
    const auto* Derived = Cast<UMythicMMC_StatContribution>(Class->GetDefaultObject());
    if (!Derived || Mod.ModifierOp != EGameplayModOp::MultiplyAdditive || Derived->GetTargetAttribute() != Mod.Attribute) return false;
    const auto& Captures = Derived->GetAttributeCaptureDefinitions();
    const auto& Rows = GetDefault<UMythicCombatSettings>()->StatContributions.Contributions;
    UE::MassAbilities::FModifierCalculation Calc;
    Calc.Compute = Contribution;
    for (const auto& Row : Rows) {
        if (Row.TargetAttribute != Mod.Attribute || !FMythicStatContributionRules::IsRowLive(Row)) continue;
        if (!Captures.Contains(FGameplayEffectAttributeCaptureDefinition(Row.SourceStat, EGameplayEffectAttributeCaptureSource::Target, false))) return false;
        Calc.Reads.Add(Keys.AddUnique(Row.SourceStat));
        Calc.Parameters.Append({Row.PerPoint, Row.SoftCapBonus, Row.CeilingBonus});
    }
    if (Calc.Reads.IsEmpty()) return false;
    Out = MoveTemp(Calc);
    return true;
}

const FMythicBoundedAttributePair* BindLimits(const FGameplayAttribute& Attribute, UE::MassAbilities::FValueRange& Range) {
    const auto* Set = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
    if (const auto* Pair = Set->FindBoundedPairByCurrent(Attribute)) {
        Range.Minimum = {Pair->CurrentFloor, INDEX_NONE, true};
        Range.Maximum.bDiscard = Pair->BaseOverflowPolicy == EMythicAttributeBaseOverflowPolicy::Discard;
        return Pair;
    }
    if (const auto* Upper = Set->FindBoundedPairByMaximum(Attribute)) {
        Range.Minimum = {Upper->MaximumFloor, INDEX_NONE, true};
    } else if (const auto Limits = Set->GetFixedLimits(Attribute); Limits.Reason) {
        Range.Minimum = {Limits.Minimum, INDEX_NONE, Limits.bClampBase};
        Range.Maximum = {Limits.Maximum, INDEX_NONE, Limits.bClampBase};
    }
    return nullptr;
}

}

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
namespace MythicEffectTranslation {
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
    UE::MassAbilities::FValueRange Range{INDEX_NONE};
    const auto* Pair = BindLimits(Attribute, Range);
    if (Range.Minimum.Fixed > -MAX_flt) Stat.Minimum = Fixed(Range.Minimum.Fixed, Range.Minimum.bDiscard);
    if (Pair) {
        const auto* Cap = Registry.FindStat(Pair->MaximumAttribute);
        if (!Cap) {
            Error = FText::Format(LOCTEXT("MissingLimit", "Register the maximum stat for {0}."), FText::FromString(Attribute.GetName()));
            return false;
        }
        const auto Maximum = Cap->StatTag;
        Capacity = {Maximum, Pair->MaximumAttribute.GetNumericValue(Set)};
        Capacity.Minimum = Fixed(Pair->MaximumFloor, true);
        Stat.Maximum = {EMassAbilityLimitMode::Value, 0.f, Maximum, Range.Maximum.bDiscard};
    } else if (Range.Maximum.Fixed < MAX_flt) {
        Stat.Maximum = Fixed(Range.Maximum.Fixed, Range.Maximum.bDiscard);
    }
    return true;
}
}

bool FMythicTagProjection::Translate(const UGameplayEffect& Effect, float Level, float CallerSeconds, FText& Error) {
    FMythicTagProjection Next;
    Error = MythicEffectTranslation::UnsupportedBehavior(Effect, &Next.Buff);
    if (!Error.IsEmpty()) return false;
    if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || Effect.Period != FScalableFloat{}
        || !Effect.Modifiers.IsEmpty() || !(Effect.MaxDurationMagnitude == FGameplayEffectModifierMagnitude{})
        || (Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
            && (!FMath::IsFinite(Level) || Level <= 0.f))) {
        Error = LOCTEXT("TagOnly", "Choose a timed tag grant without a period, modifiers or extended duration cap. Set a positive level for a fixed duration.");
        return false;
    }

    MythicEffectTranslation::BindLifetime(Effect, Next.Buff);
    const auto& Magnitude = Effect.DurationMagnitude;
    float Seconds = CallerSeconds;
    if (Magnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller) {
        const auto Input = Magnitude.GetSetByCallerFloat().DataTag;
        if (!Input.IsValid()) {
            Error = LOCTEXT("DurationKey", "Choose a tag for the caller’s duration input.");
            return false;
        }
        Next.Duration = {Input, Seconds};
        Next.Buff.Duration.Value = Input;
    } else if (Magnitude.GetStaticMagnitudeIfPossible(Level, Seconds)) {
        Next.Buff.Duration.Fixed = Seconds;
    } else {
        Error = LOCTEXT("DynamicDuration", "Review the capture or calculation that determines this duration.");
        return false;
    }
    FTimespan Time;
    if (!FMassAbilityAmount::ReadTime(Seconds, Time) || Time.IsZero()) {
        Error = LOCTEXT("TagTime", "Provide a positive duration in seconds.");
        return false;
    }
    if (!Next.Buff.Validate(Error)) return false;
    *this = MoveTemp(Next);
    return true;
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

static FMassAbilityPreview PreviewTimedEffect(const FMassEffectSpec& Buff, TConstArrayView<FMassAbilityParameter> Inputs, float Seconds) {
    auto* Effect = NewObject<UMassAbilityEffect>();
    Effect->Effect = Buff;
    auto* Profile = NewObject<UMassAbilityProfile>();
    Profile->Parameters.Append(Inputs);
    FMassAbilityPreviewEffect Step;
    Step.Effect = Effect;
    Step.WaitSeconds = Seconds;
    return Profile->PreviewSequence({}, {}, {Step}, nullptr, {}, 0.f);
}

FMassAbilityPreview FMythicTagProjection::Preview(float Seconds) const {
    return PreviewTimedEffect(Buff, Layout(), Seconds);
}

FMassAbilityPreview FMythicEffectProjection::Preview(float Seconds) const {
    return PreviewTimedEffect(Buff, Layout(), Seconds);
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
    MythicEffectTranslation::BindLifetime(Effect, Buff);
    if (Buff.Period.Fixed > 0.f && Attribute == UMythicAttributeSet_Life::GetHealingAttribute()) {
        const auto &Maximum = UMythicAttributeSet_Life::GetMaxHealthAttribute();
        const auto *Health = Registry.FindBalance(Maximum);
        if (!Health || Magnitude < 0.f) {
            Error = LOCTEXT("Health", "Periodic healing needs a health balance and a non-negative amount.");
            return false;
        }
        FMassAbilityParameter Unused;
        if (!MythicEffectTranslation::ReadStat(Maximum, Registry, Values[Capacity], Unused, Error)) return false;
        auto &Balance = Values[Recipient];
        Balance = {Health->StatTag, GetDefault<UMythicAttributeSet_Life>()->GetHealth()};
        Balance.Minimum = {EMassAbilityLimitMode::Fixed, 0.f, {}, true};
        Balance.Maximum = {EMassAbilityLimitMode::Value, 0.f, Values[Capacity].Key, true};
    } else if (!MythicEffectTranslation::ReadStat(Attribute, Registry, Values[Recipient], Values[Capacity], Error)) {
        return false;
    }
    Buff.ApplicationTag = ApplicationTag;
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

#endif

#undef LOCTEXT_NAMESPACE
