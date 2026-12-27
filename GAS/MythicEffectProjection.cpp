#include "GAS/MythicEffectProjection.h"

#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Stats/MythicStatRules.h"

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
    Spec.Target = Rule.Target == EMythicTriggerTarget::Self ? EMassReactionParticipant::Owner : EMassReactionParticipant::Other;
    Spec.EveryNth = Rule.EveryNthEvent;
    Spec.Cooldown.Fixed = Rule.InternalCooldown;
    Spec.Targeting.MaxTargets = Rule.MaxTargets;
    Spec.Owner = Gate.SourceQuery;
    Spec.TargetTags = Gate.TargetQuery;
    if (Gate.RequiredWorldTag.IsValid()) Spec.World = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredWorldTag);
    if (Gate.RequiredEventTag.IsValid()) Spec.Action = FGameplayTagQuery::MakeQuery_MatchTag(Gate.RequiredEventTag);
    Spec.Ranges = {{EMassReactionParticipant::Owner, GAS_MEASURE_HEALTH_FRACTION, Gate.SourceHealthMin, Gate.SourceHealthMax},
        {Spec.Target, GAS_MEASURE_HEALTH_FRACTION, Gate.TargetHealthMin, Gate.TargetHealthMax}};
    if (!Spec.Validate(Error)) return false;
    *this = MoveTemp(Next);
    return true;
}

#endif

namespace MythicEffectTranslation {
UE::MassAbilities::FEffectPolicy LifetimeOf(const UMythicEffect& Effect) {
    // The plugin keeps its asset and runtime enums in the same order.
    using namespace UE::MassAbilities;
    FEffectPolicy Policy;
    Policy.Lifetime = ELifetime(Effect.Lifetime);
    if (Effect.Lifetime == EMassEffectLifetime::Instant) return Policy;
    if (Effect.Period > 0.f) {
        Policy.bExecuteOnApply = Effect.bPulseOnStart;
        Policy.Resume = EResume(Effect.Resume);
    }
    if (Effect.Stacking == EMassEffectGrouping::Independent) return Policy;
    Policy.Group = EGroupBy(Effect.Stacking);
    Policy.Limit = Effect.StackLimit;
    Policy.Overflow = EOverflow(Effect.Overflow);
    Policy.bResetPeriod = Effect.bRestartPeriod;
    if (Effect.Lifetime == EMassEffectLifetime::Timed) {
        Policy.Reapply = EReapply(Effect.Reapply);
        Policy.Expiry = EExpiry(Effect.Expiry);
    }
    return Policy;
}

FText UnsupportedBehavior(const UMythicEffect& Effect, bool bPlaysCues) {
    if (Effect.Damage != EMythicEffectDamage::None) {
        return LOCTEXT("Damage", "Set Damage to None. Only a status, a fall or a rune's price deals damage this way.");
    }
    if (!bPlaysCues && !Effect.Cues.IsEmpty()) {
        return LOCTEXT("Cue", "Clear its cues. They only play when an effect heals or feeds.");
    }
    if (!Effect.RequiredTags.IsEmpty() || !Effect.RefusedTags.IsEmpty()) {
        return LOCTEXT("Recipients", "Clear its required and refused tags. Whatever applies it decides who receives it.");
    }
    return {};
}

FText UnsupportedStart(const UMythicEffect& Effect) {
    if (Effect.Lifetime == EMassEffectLifetime::Timed || Effect.Period != 0.f
        || Effect.Stacking != EMassEffectGrouping::Independent) {
        return LOCTEXT("StartTime", "Use an instant effect for starting values or an infinite one for derived stats, without a period or stacking.");
    }
    if (UnsupportedBehavior(Effect).IsEmpty() && Effect.GrantedTags.IsEmpty()) return {};
    return LOCTEXT("StartParts", "Remove its tags, cues and damage. A default effect can only change stats.");
}

FText UnsupportedModifier(const FMythicEffectModifier& Mod) {
    return FMythicStatRules::Get().Find(Mod.Stat) ? FText::GetEmpty()
        : LOCTEXT("Stat", "Choose a stat that has a stat definition and is not a balance.");
}

bool ReadAmount(const FMythicEffectAmount& Amount, float Level, FSuppliedAmounts Supplied, float& Out) {
    if (const auto Tag = Amount.GetSuppliedTag(); Tag.IsValid()) {
        const auto* Value = Supplied(Tag);
        if (!Value) return false;
        Out = *Value;
    } else if (!Amount.ReadNumber(Level, Out)) {
        return false;
    }
    return FMath::IsFinite(Out);
}

bool ReadAmounts(const UMythicEffect& Effect, float Level, FSuppliedAmounts Supplied, TArray<float, TInlineAllocator<4>>& Out) {
    Out.SetNumUninitialized(Effect.Modifiers.Num());
    for (int32 I = 0; I < Out.Num(); ++I) {
        if (!ReadAmount(Effect.Modifiers[I].Amount, Level, Supplied, Out[I])) return false;
    }
    return true;
}

FText UnsupportedAmount(const FMythicEffectModifier& Mod) {
    float Value = 0.f;
    return Mod.Amount.ReadNumber(1.f, Value) && FMath::IsFinite(Value) ? FText::GetEmpty()
        : LOCTEXT("Amount", "Set its amount to Number. A curve can make it grow with level.");
}

FText UnsupportedModifiers(const UMythicEffect& Effect, TFunctionRef<FText(const FMythicEffectModifier&)> Check) {
    for (int32 I = 0; I < Effect.Modifiers.Num(); ++I) {
        const auto& Mod = Effect.Modifiers[I];
        auto Error = UnsupportedModifier(Mod);
        if (Error.IsEmpty() && UMythicCombatComponent::IsNeed(Mod.Stat)) {
            Error = LOCTEXT("Gauge", "Choose a stat other than food, water, warmth or wetness.");
        }
        if (Error.IsEmpty()) Error = Check(Mod);
        if (!Error.IsEmpty()) {
            return FText::Format(LOCTEXT("ModifierEntry", "Modifier {0} ({1}): {2}"), I, FText::FromString(Mod.Stat.GetName()), Error);
        }
    }
    return {};
}

FText UnsupportedAdditions(const UMythicEffect& Effect) {
    return UnsupportedModifiers(Effect, [](const FMythicEffectModifier& Mod) {
        auto Error = UnsupportedAmount(Mod);
        if (Error.IsEmpty() && Mod.Operation != EMassAbilityOperation::AddBase) {
            Error = LOCTEXT("Addition", "Set its operation to Add Base, so recovery can be planned while the character is away.");
        }
        return Error;
    });
}

FText UnsupportedStatus(const UMythicEffect& Effect) {
    if (Effect.Lifetime != EMassEffectLifetime::Timed) return LOCTEXT("StatusTime", "Set Lifetime to Timed.");
    const bool bBySource = Effect.Stacking == EMassEffectGrouping::Source;
    if (Effect.Stacking == EMassEffectGrouping::Independent || Effect.Expiry != EMassEffectExpiry::Clear) {
        return LOCTEXT("StatusStack", "Set Stacking to Source or Target, and Expiry to Clear.");
    }
    if (bBySource && Effect.bScaleWithStacks) {
        return LOCTEXT("StatusFactor", "Turn off Scale With Stacks. The status already adds up what each application rolled.");
    }
    const bool bPulse = Effect.Damage == EMythicEffectDamage::Status;
    if (bPulse != (Effect.Period > 0.f) || Effect.Damage == EMythicEffectDamage::Fixed) {
        return LOCTEXT("StatusPulse", "For damage over time, set a Period and set Damage to Status Tick. Otherwise clear both.");
    }
    if (bPulse) {
        if (!bBySource || !Effect.Modifiers.IsEmpty()) {
            return LOCTEXT("StatusPayment", "Damage over time stacks by Source and changes no stats. Clear its modifiers.");
        }
        if (Effect.bPulseOnStart || Effect.bRestartPeriod || Effect.Resume != EMassEffectResume::KeepPhase) {
            return LOCTEXT("StatusRhythm", "Turn off Pulse On Start and Restart Period, and set Resume to Keep Phase.");
        }
    }
    if (!Effect.Cues.IsEmpty()) return LOCTEXT("StatusCue", "Clear its cues. The status plays its own Onset Cue Tag.");
    if (Effect.GrantedTags.IsEmpty()) return LOCTEXT("StatusTags", "Grant the target a state tag, such as GAS.Status.Slow.");
    return UnsupportedModifiers(Effect, &UnsupportedAmount);
}

FText UnsupportedExposure(const UMythicEffect& Effect) {
    if (Effect.Lifetime != EMassEffectLifetime::Timed || Effect.Period != 0.f
        || Effect.Duration.GetSuppliedTag() != GAS_SETBYCALLER_STATUS_DURATION) {
        return LOCTEXT("ExposureTime", "Set Lifetime to Timed without a period, and its duration to Supplied by the Source with SetByCaller.Status.Duration.");
    }
    if (Effect.Stacking != EMassEffectGrouping::Target || Effect.StackLimit != 1) {
        return LOCTEXT("ExposureStack", "Set Stacking to Target with a limit of 1.");
    }
    if (Effect.GrantedTags.IsEmpty()) return LOCTEXT("ExposureTags", "Grant the target a state tag.");
    const auto Error = UnsupportedBehavior(Effect);
    return Error.IsEmpty() ? UnsupportedAdditions(Effect) : Error;
}

FText UnsupportedNeed(const UMythicEffect& Effect) {
    if (Effect.Lifetime != EMassEffectLifetime::Infinite || Effect.Period != 0.f
        || Effect.Stacking != EMassEffectGrouping::Independent) {
        return LOCTEXT("NeedTime", "Make it infinite with no period or stacking. It ends when the need recovers.");
    }
    if (!Effect.GrantedTags.IsEmpty()) return LOCTEXT("NeedTags", "Clear its granted tags. A need only changes stats.");
    const auto Error = UnsupportedBehavior(Effect);
    return Error.IsEmpty() ? UnsupportedAdditions(Effect) : Error;
}

FText UnsupportedHold(const UMythicEffect& Effect, bool bOwnCopy) {
    if (Effect.Lifetime == EMassEffectLifetime::Instant || Effect.Period != 0.f) {
        return LOCTEXT("HoldTime", "Make it infinite or give it a duration, and clear its period.");
    }
    if (bOwnCopy && Effect.Stacking != EMassEffectGrouping::Independent) {
        return LOCTEXT("HoldStack", "Set Stacking to Independent. Each source keeps its own copy and the copies add up.");
    }
    const auto Error = UnsupportedBehavior(Effect);
    if (!Error.IsEmpty()) return Error;
    const auto Reads = [](const FMythicEffectAmount& Amount) {
        float Value;
        return ReadAmount(Amount, 1.f, [Any = 0.f](FGameplayTag) { return &Any; }, Value);
    };
    if (Effect.Lifetime == EMassEffectLifetime::Timed && !Reads(Effect.Duration)) {
        return LOCTEXT("HoldLength", "Set its duration to a number, or to Supplied by the Source with a tag such as SetByCaller.Duration.");
    }
    return UnsupportedModifiers(Effect, [&](const FMythicEffectModifier& Mod) {
        return Reads(Mod.Amount) ? FText::GetEmpty()
            : LOCTEXT("HoldAmount", "Set its amount to a number, or to Supplied by the Source with a tag such as SetByCaller.Generic.");
    });
}
}

#undef LOCTEXT_NAMESPACE
