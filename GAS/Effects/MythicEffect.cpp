#include "GAS/Effects/MythicEffect.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "Stats/MythicStatRules.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicEffect)

#define LOCTEXT_NAMESPACE "MythicEffect"

float FMythicScaledValue::GetValueAtLevel(float Level) const {
    if (Curve.IsNull()) return Value;
    const auto *Row = Curve.GetCurve(TEXT("Scaled value"));
    return Row ? Value * Row->Eval(Level) : Value;
}

FMythicEffectAmount FMythicEffectAmount::SuppliedBy(FGameplayTag Tag) {
    FMythicEffectAmount Amount;
    Amount.Source = EMythicEffectAmountSource::Supplied;
    Amount.Tag = Tag;
    return Amount;
}

FMythicEffectAmount FMythicEffectAmount::CalculatedBy(TSubclassOf<UMythicStatCalculation> Class) {
    FMythicEffectAmount Amount;
    Amount.Source = EMythicEffectAmountSource::Calculated;
    Amount.Calculation = Class;
    return Amount;
}

bool FMythicEffectAmount::ReadNumber(float Level, float &Out) const {
    if (Source != EMythicEffectAmountSource::Number) return false;
    Out = Number.GetValueAtLevel(Level);
    return true;
}

FGameplayTagQuery UMythicEffect::GetRecipients() const {
    if (RequiredTags.IsEmpty() && RefusedTags.IsEmpty()) return {};
    FGameplayTagQueryExpression Required, Refused, Both;
    Required.AllTagsMatch().AddTags(RequiredTags);
    Refused.NoTagsMatch().AddTags(RefusedTags);
    if (RefusedTags.IsEmpty()) return FGameplayTagQuery::BuildQuery(Required);
    if (RequiredTags.IsEmpty()) return FGameplayTagQuery::BuildQuery(Refused);
    Both.AllExprMatch().AddExpr(Required).AddExpr(Refused);
    return FGameplayTagQuery::BuildQuery(Both);
}

#if WITH_EDITOR
EDataValidationResult UMythicEffect::IsDataValid(FDataValidationContext &Context) const {
    const auto Check = [&](const FMythicEffectAmount &Amount, const FText &Where) {
        float Number = 0.f;
        if (Amount.Source == EMythicEffectAmountSource::Supplied && !Amount.Tag.IsValid()) {
            Context.AddError(FText::Format(LOCTEXT("NoTag", "{0}: choose the tag its source uses for the amount."), Where));
        } else if (Amount.Source == EMythicEffectAmountSource::Calculated && !Amount.Calculation) {
            Context.AddError(FText::Format(LOCTEXT("NoCalculation", "{0}: choose a calculation."), Where));
        } else if (Amount.ReadNumber(1.f, Number) && !FMath::IsFinite(Number)) {
            Context.AddError(FText::Format(LOCTEXT("NotFinite", "{0}: use an ordinary number."), Where));
        }
    };
    for (int32 I = 0; I < Modifiers.Num(); ++I) {
        const auto &Mod = Modifiers[I];
        const auto Where = FText::Format(LOCTEXT("Modifier", "Modifier {0} ({1})"), I, FText::FromString(Mod.Stat.GetName()));
        if (!FMythicStatRules::Get().Find(Mod.Stat)) {
            Context.AddError(FText::Format(LOCTEXT("NoStat", "{0}: choose a stat that has a stat definition."), Where));
        }
        Check(Mod.Amount, Where);
    }
    if (Lifetime == EMassEffectLifetime::Timed) {
        Check(Duration, LOCTEXT("Duration", "Duration"));
        float Seconds = 0.f;
        if (Duration.ReadNumber(1.f, Seconds) && !(Seconds > 0.f)) {
            Context.AddError(LOCTEXT("NoTime", "Duration: give a timed effect more than zero seconds."));
        }
    }
    if (!FMath::IsFinite(Period) || Period < 0.f) Context.AddError(LOCTEXT("BadPeriod", "Period: use zero or more seconds."));
    if (StackLimit < 0) Context.AddError(LOCTEXT("BadLimit", "Stack Limit: use zero for no limit, or a positive number."));
    const auto Result = Super::IsDataValid(Context);
    return Context.GetNumErrors() > 0 ? EDataValidationResult::Invalid : CombineDataValidationResults(Result, EDataValidationResult::Valid);
}
#endif

FMythicEffectSpec::FMythicEffectSpec(const UMythicEffect &Effect, const FMythicEffectContextHandle &From, float AtLevel)
    : Def(&Effect), Context(From), Level(AtLevel) {
    if (const auto *Source = FMythicEffectContext::FindSource(From)) SourceTags = UMythicTagComponent::Read(Source);
}

#undef LOCTEXT_NAMESPACE
