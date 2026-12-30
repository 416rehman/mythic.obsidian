// Copyright Stellar Games. All Rights Reserved.

#include "MythicEffectDescriber.h"

#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Stats/MythicStatDefinition.h"

namespace {
bool IsEffectDescriberMultiplyOperation(const EMassAbilityOperation Op) {
    return Op == EMassAbilityOperation::MultiplyAdditive || Op == EMassAbilityOperation::MultiplyCompound;
}

bool IsBeneficial(const UMythicStatDefinition& Definition, float Magnitude,
                  EMassAbilityOperation Op) {
    if (Definition.ComparisonDirection == EMythicStatComparisonDirection::Neutral) {
        return false;
    }

    const float Change = IsEffectDescriberMultiplyOperation(Op)
        ? Magnitude - 1.0f
        : Op == EMassAbilityOperation::Override
            ? Magnitude - Definition.NeutralValue
            : Magnitude;
    return Definition.ComparisonDirection == EMythicStatComparisonDirection::HigherIsBetter
        ? Change >= 0.0f
        : Change <= 0.0f;
}

void BuildRichText(FMythicEffectLine &Line) {
    Line.RichText = Line.Range.IsEmpty()
        ? FText::Format(NSLOCTEXT("MythicEffect", "Stat", "<Roll>{0}</> {1}"), Line.Value, Line.Label)
        : FText::Format(NSLOCTEXT("MythicEffect", "RolledStat", "<Roll>{0}</><Context>{1}</> {2}"),
            Line.Value, Line.Range, Line.Label);
}
}

namespace MythicEffectDescriber {
FMythicEffectLine DescribeModifier(const FMythicStat &Attribute, float Magnitude,
                                   EMassAbilityOperation Op) {
    FMythicEffectLine Line;
    if (!Attribute.IsValid()) {
        return Line;
    }

    const UMythicStatDefinition* Definition = MythicStatDisplay::FindResidentDefinition(Attribute);
    if (!Definition) {
        Line.Label = MythicStatDisplay::GetUnknownStatDiagnostic();
        return Line;
    }
    const FMythicStatNumberPresentation Presentation =
        MythicStatDisplay::ResolveModifierPresentation(*Definition, Op);

    Line.Label = Definition->DisplayName;
    Line.RawMagnitude = Magnitude;
    Line.Format = Presentation.Format;
    Line.bPositive = IsBeneficial(*Definition, Magnitude, Op);

    if (IsEffectDescriberMultiplyOperation(Op)) {
        Line.Value = MythicStatDisplay::FormatValue(Magnitude, Presentation);
    }
    else if (Op == EMassAbilityOperation::Override) {
        Line.Value = MythicStatDisplay::FormatValue(Magnitude, Presentation);
    }
    else {
        Line.Value = MythicStatDisplay::FormatBonus(Magnitude, Presentation);
    }

    BuildRichText(Line);
    return Line;
}

FMythicEffectLine DescribeRolledModifier(const FMythicStat &Attribute, float Value, const FRollDefinition &Roll,
                                         int32 ItemLevel) {
    FMythicEffectLine Line = DescribeModifier(Attribute, Value, Roll.Modifier);

    const UMythicStatDefinition* Definition = MythicStatDisplay::FindResidentDefinition(Attribute);
    if (!Definition) {
        return Line;
    }
    const FMythicStatNumberPresentation Presentation = MythicStatDisplay::ResolveModifierPresentation(
        *Definition, Roll.Modifier);
    if (Presentation.Format != Line.Format) {
        Line.Format = Presentation.Format;
        Line.Value = Roll.Modifier == EMassAbilityOperation::Override
            ? MythicStatDisplay::FormatValue(Value, Presentation)
            : MythicStatDisplay::FormatBonus(Value, Presentation);
    }

    const float ScaledMin = Roll.GetScaledMin(ItemLevel);
    const float ScaledMax = Roll.GetScaledMax(ItemLevel);
    if (!FMath::IsNearlyEqual(ScaledMin, ScaledMax, 0.0001f)) {
        const FText MinText = MythicStatDisplay::FormatValue(ScaledMin, Presentation);
        const FText MaxText = MythicStatDisplay::FormatValue(ScaledMax, Presentation);
        Line.Range = FText::Format(NSLOCTEXT("MythicEffect", "RollRange", "[{0}-{1}]"), MinText, MaxText);
    }

    // A roll may invert the stat's own polarity: a cooldown authored -10%..-2% is a reduction, and on a
    // lower-is-better roll the reduction is the good outcome the player wants to read as a gain.
    if (Roll.bLowerIsBetter) {
        Line.bPositive = IsEffectDescriberMultiplyOperation(Roll.Modifier) ? Value < 1.0f : Value < 0.0f;
    }

    BuildRichText(Line);
    return Line;
}

TArray<FMythicEffectLine> DescribeEffect(TSubclassOf<UMythicEffect> EffectClass) {
    TArray<FMythicEffectLine> Lines;
    if (!EffectClass) {
        return Lines;
    }

    const UMythicEffect *Effect = EffectClass->GetDefaultObject<UMythicEffect>();
    if (!Effect) {
        return Lines;
    }

    for (const FMythicEffectModifier &Mod : Effect->Modifiers) {
        if (!Mod.Stat.IsValid()) {
            continue;
        }

        float Magnitude = 0.0f;
        if (!Mod.Amount.ReadNumber(1.0f, Magnitude)) {
            continue;
        }
        if (FMath::IsNearlyZero(Magnitude, 0.0001f) && Mod.Operation != EMassAbilityOperation::Override) {
            continue;
        }

        Lines.Add(DescribeModifier(Mod.Stat, Magnitude, Mod.Operation));
    }

    return Lines;
}

FText SummariseEffect(TSubclassOf<UMythicEffect> EffectClass) {
    const TArray<FMythicEffectLine> Lines = DescribeEffect(EffectClass);
    TArray<FText> Parts;
    Parts.Reserve(Lines.Num());
    for (const FMythicEffectLine &Line : Lines) {
        Parts.Add(Line.RichText);
    }
    return FText::Join(INVTEXT("  "), Parts);
}
}
