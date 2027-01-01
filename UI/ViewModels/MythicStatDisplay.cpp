// Copyright Stellar Games. All Rights Reserved.

#include "UI/ViewModels/MythicStatDisplay.h"

#include "Engine/AssetManager.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/MythicAttributeProvenance.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Stats/MythicStatDefinition.h"
#include "System/MythicAssetManager.h"

namespace {
struct FBreakdownOpLabel {
    EMassAbilityOperation Op;
    const TCHAR* Label;
};

constexpr FBreakdownOpLabel BreakdownEngineOrder[] = {
    {EMassAbilityOperation::AddBase, TEXT("add")},
    {EMassAbilityOperation::MultiplyAdditive, TEXT("increased")},
    {EMassAbilityOperation::DivideAdditive, TEXT("divide")},
    {EMassAbilityOperation::MultiplyCompound, TEXT("more")},
    {EMassAbilityOperation::AddFinal, TEXT("add final")},
    {EMassAbilityOperation::Override, TEXT("override")},
};

bool IsStatDisplayMultiplyOperation(const EMassAbilityOperation ModifierOp) {
    return ModifierOp == EMassAbilityOperation::MultiplyAdditive
        || ModifierOp == EMassAbilityOperation::MultiplyCompound
        || ModifierOp == EMassAbilityOperation::DivideAdditive;
}

int32 EffectiveDecimalPlaces(const FMythicStatNumberPresentation& Presentation) {
    if (Presentation.Format == EMythicStatFormat::Integer
        || Presentation.Format == EMythicStatFormat::Bipolar) {
        return 0;
    }
    return FMath::Clamp(Presentation.DecimalPlaces, 0, 4);
}

double ToDisplayNumber(float Value, EMythicStatFormat Format) {
    switch (Format) {
    case EMythicStatFormat::Percent:
        return static_cast<double>(Value) * 100.0;
    case EMythicStatFormat::Multiplier:
        return (static_cast<double>(Value) - 1.0) * 100.0;
    default:
        return static_cast<double>(Value);
    }
}

double ToDisplayDelta(float Delta, EMythicStatFormat Format) {
    return Format == EMythicStatFormat::Percent || Format == EMythicStatFormat::Multiplier
        ? static_cast<double>(Delta) * 100.0
        : static_cast<double>(Delta);
}

int32 GrantPrecision(double DisplayValue, const FMythicStatNumberPresentation &Presentation) {
    const int32 Places = EffectiveDecimalPlaces(Presentation);
    const double Size = FMath::Abs(DisplayValue);
    // A long track or fine roll can grant less than the normal display increment.
    return Size > 0. && Size < 1. ? FMath::Max(Places, -FMath::FloorToInt(FMath::LogX(10., Size))) : Places;
}

FText FormatReading(double DisplayValue, const FMythicStatNumberPresentation &Presentation, int32 Precision,
                    bool bSigned = false, bool bWithUnit = true) {
    FNumberFormattingOptions Options;
    Options.SetMinimumFractionalDigits(0).SetMaximumFractionalDigits(Precision).SetAlwaysSign(bSigned);
    // The two bounds share a unit. Let the locale place the sign, percent symbol and surrounding spaces.
    if (!bWithUnit) return FText::AsNumber(DisplayValue, &Options);
    const bool bPercent = Presentation.Format == EMythicStatFormat::Percent || Presentation.Format == EMythicStatFormat::Multiplier;
    const FText Number = bPercent ? FText::AsPercent(DisplayValue / 100., &Options) : FText::AsNumber(DisplayValue, &Options);
    const FText Rate = Presentation.Format == EMythicStatFormat::PerSecond
        ? NSLOCTEXT("MythicStats", "PerSecondSuffix", "/s") : FText();
    if (Rate.IsEmpty() && Presentation.UnitSuffix.IsEmpty()) return Number;
    return FText::Format(NSLOCTEXT("MythicStats", "NumberWithSuffix", "{0}{1}{2}"), Number, Rate, Presentation.UnitSuffix);
}

FMythicStatNumberPresentation DefaultPresentationForFormat(EMythicStatFormat Format) {
    FMythicStatNumberPresentation Presentation;
    Presentation.Format = Format;
    switch (Format) {
    case EMythicStatFormat::Integer:
    case EMythicStatFormat::Bipolar:
        Presentation.DecimalPlaces = 0;
        break;
    default:
        Presentation.DecimalPlaces = 1;
        break;
    }
    return Presentation;
}

FString BreakdownClassName(const UClass* Class) {
    if (!Class) {
        return FString();
    }
    FString Name = Class->GetName();
    Name.RemoveFromEnd(TEXT("_C"));
    return Name;
}

FString BreakdownObjectName(const UObject* Object) {
    if (!Object) {
        return FString();
    }
    return Object->HasAnyFlags(RF_ClassDefaultObject) ? BreakdownClassName(Object->GetClass()) : Object->GetName();
}

FString BreakdownItemName(const UMythicItemInstance* Item) {
    const UItemDefinition* Definition = Item ? Item->GetItemDefinition() : nullptr;
    if (!Definition) {
        return BreakdownObjectName(Item);
    }
    return Definition->Name.IsEmpty() ? BreakdownObjectName(Definition) : Definition->Name.ToString();
}

FString BreakdownNumber(const float Value) {
    return FString::Printf(TEXT("%.3f"), Value);
}

FString BreakdownMagnitude(const EMassAbilityOperation Op, const float Magnitude) {
    switch (Op) {
    case EMassAbilityOperation::AddBase:
    case EMassAbilityOperation::AddFinal:
        return (Magnitude < 0.0f ? FString() : FString(TEXT("+"))) + BreakdownNumber(Magnitude);
    case EMassAbilityOperation::DivideAdditive:
        return TEXT("/") + BreakdownNumber(Magnitude);
    case EMassAbilityOperation::Override:
        return TEXT("=") + BreakdownNumber(Magnitude);
    default:
        return TEXT("x") + BreakdownNumber(Magnitude);
    }
}

const TCHAR* BreakdownTermState(const FMythicAttributeTerm& Term) {
    if (Term.bOverrideWinner) {
        return TEXT("wins");
    }
    return Term.bCounts ? nullptr : TEXT("off: overridden");
}

const TCHAR* BreakdownBaseOrigin(const EMythicAttributeBaseOrigin Origin) {
    switch (Origin) {
    case EMythicAttributeBaseOrigin::SetDefault:
        return TEXT("set default");
    case EMythicAttributeBaseOrigin::State:
        return TEXT("state");
    case EMythicAttributeBaseOrigin::Character:
        return TEXT("with rewards and gear");
    default:
        return TEXT("not explained");
    }
}

bool IsSameBreakdownGroup(const FMythicAttributeTerm& A, const FMythicAttributeTerm& B) {
    return A.Definition == B.Definition
        && A.ModifierIndex == B.ModifierIndex
        && A.Op == B.Op
        && A.Context.GetSourceObject() == B.Context.GetSourceObject()
        && A.PerStackMagnitude == B.PerStackMagnitude
        && A.StackCount == B.StackCount
        && A.Magnitude == B.Magnitude
        && A.bCounts == B.bCounts
        && A.bOverrideWinner == B.bOverrideWinner
        && (A.TimeRemaining < 0.0f) == (B.TimeRemaining < 0.0f);
}

FString BreakdownGroupLine(const TCHAR* Label, const FMythicAttributeTerm& Term, const FMythicAttributeTermGroup& Group) {
    FString Line = FString::Printf(TEXT("  %-10s %10s"), Label, *BreakdownMagnitude(Term.Op, Term.Magnitude));
    if (Group.Count > 1) {
        Line += FString::Printf(TEXT(" x%d"), Group.Count);
    }
    const FString Source = MythicStatDisplay::DescribeEffectSource(Term.Context);
    if (!Source.IsEmpty()) {
        Line += TEXT("  ") + Source;
    }
    Line += TEXT("  | ");
    Line += Term.Definition ? MythicStatDisplay::DescribeEffectName(Term.Definition) : FString(TEXT("no active effect"));
    if (Term.ModifierIndex != INDEX_NONE) {
        Line += FString::Printf(TEXT(" #%d"), Term.ModifierIndex);
    }
    const FString Factor = MythicStatDisplay::DescribeModifierFactor(Term.Definition, Term.ModifierIndex);
    if (!Factor.IsEmpty()) {
        Line += TEXT(" ") + Factor;
    }
    if (Term.StackCount > 1) {
        Line += FString::Printf(TEXT(" | %d stacks of %s"), Term.StackCount,
                                *BreakdownMagnitude(Term.Op, Term.PerStackMagnitude));
    }
    Line += TEXT(" | ") + MythicStatDisplay::DescribeTimeRemaining(Group.MinTimeRemaining, Group.MaxTimeRemaining);
    if (const TCHAR* State = BreakdownTermState(Term)) {
        Line += FString::Printf(TEXT(" [%s]"), State);
    }
    return Line;
}

FString BreakdownAttributeLabel(const FMythicStat& Attribute) {
    const FString PropertyName = Attribute.GetName();
    const FString StatName = MythicStatDisplay::GetAttributeName(Attribute);
    return StatName == PropertyName ? PropertyName : FString::Printf(TEXT("%s [%s]"), *StatName, *PropertyName);
}
}

bool FMythicStatLine::IsAllBonus() const {
    return bPrimaryStatHasBonus && !PairedStatTag.IsValid() && FMath::IsNearlyZero(BaseValue);
}

EMythicStatTrend MythicStatDisplay::Trend(float Delta, EMythicStatComparisonDirection Direction) {
    if (Direction == EMythicStatComparisonDirection::Neutral || Delta == 0.f) return EMythicStatTrend::Neutral;
    const bool bImproves = (Delta > 0.f) == (Direction == EMythicStatComparisonDirection::HigherIsBetter);
    return bImproves ? EMythicStatTrend::Better : EMythicStatTrend::Worse;
}

EMythicStatTrend FMythicStatLine::BonusTrend() const {
    const auto Primary = bPrimaryStatHasBonus ? MythicStatDisplay::Trend(BonusValue, ComparisonDirection) : EMythicStatTrend::Neutral;
    if (!bPairedStatHasBonus) return Primary;
    const auto Capacity = MythicStatDisplay::Trend(PairedBonusValue, PairedComparisonDirection);
    return !bPrimaryStatHasBonus || Capacity == Primary ? Capacity : EMythicStatTrend::Neutral;
}

namespace MythicStatDisplay {
float QuantizeValueToDisplayPrecision(
    const float Value,
    const FMythicStatNumberPresentation& Presentation) {
    if (!FMath::IsFinite(Value)) {
        return Value;
    }

    const int32 DecimalPlaces = EffectiveDecimalPlaces(Presentation);
    const double PrecisionScale = FMath::Pow(10.0, static_cast<double>(DecimalPlaces));
    const double DisplayValue = ToDisplayNumber(Value, Presentation.Format);
    const double QuantizedDisplay = FMath::RoundHalfToEven(DisplayValue * PrecisionScale)
        / PrecisionScale;

    switch (Presentation.Format) {
    case EMythicStatFormat::Percent:
        return static_cast<float>(QuantizedDisplay / 100.0);
    case EMythicStatFormat::Multiplier:
        return static_cast<float>((QuantizedDisplay / 100.0) + 1.0);
    default:
        return static_cast<float>(QuantizedDisplay);
    }
}

FText FormatValue(float Value, const FMythicStatNumberPresentation& Presentation) {
    if (!FMath::IsFinite(Value)) {
        return FText::GetEmpty();
    }

    const double DisplayValue = ToDisplayNumber(Value, Presentation.Format);
    return FormatReading(DisplayValue, Presentation, EffectiveDecimalPlaces(Presentation));
}

FText FormatRollRange(float Lower, float Upper, bool bBonus, const FMythicStatNumberPresentation& Presentation) {
    if (!FMath::IsFinite(Lower) || !FMath::IsFinite(Upper)) return {};
    const auto Endpoint = [bBonus, &Presentation](float Limit, bool bWithUnit) {
        const double Display = bBonus ? ToDisplayDelta(Limit, Presentation.Format) : ToDisplayNumber(Limit, Presentation.Format);
        return FormatReading(Display, Presentation, GrantPrecision(Display, Presentation), false, bWithUnit);
    };
    return FText::Format(NSLOCTEXT("MythicStats", "RollRange", "[{0}–{1}]"),
        Endpoint(Lower, false), Endpoint(Upper, true));
}

FText FormatBonus(float Delta, const FMythicStatNumberPresentation& Presentation) {
    if (!FMath::IsFinite(Delta)
        || FMath::Abs(Delta) <= MythicStatPresentation::GetComparisonEpsilon(Presentation)) {
        return FText::GetEmpty();
    }

    return FormatReading(ToDisplayDelta(Delta, Presentation.Format), Presentation, EffectiveDecimalPlaces(Presentation), true);
}

FText FormatAward(float Delta, const FMythicStatNumberPresentation& Presentation) {
    if (!FMath::IsFinite(Delta) || Delta == 0.f) return FText::GetEmpty();

    const double Value = ToDisplayDelta(Delta, Presentation.Format);
    return FormatReading(Value, Presentation, GrantPrecision(Value, Presentation), true);
}

FText FormatValue(float Value, EMythicStatFormat Format) {
    return FormatValue(Value, DefaultPresentationForFormat(Format));
}

FText FormatBonus(float Delta, EMythicStatFormat Format) {
    return FormatBonus(Delta, DefaultPresentationForFormat(Format));
}

FMythicStatNumberPresentation ResolveModifierPresentation(
    const UMythicStatDefinition& Definition,
    EMassAbilityOperation ModifierOp) {
    FMythicStatNumberPresentation Presentation = Definition.NumberPresentation;
    if (IsStatDisplayMultiplyOperation(ModifierOp)) {
        Presentation.Format = EMythicStatFormat::Multiplier;
    }
    else if (Presentation.Format == EMythicStatFormat::Multiplier) {
        // An additive modifier on a multiplier-valued stat contributes percentage points.
        Presentation.Format = EMythicStatFormat::Percent;
    }
    return Presentation;
}

float GetModifierContributionIdentity(
    const EMassAbilityOperation ModifierOp,
    const float FinalStatNeutralValue) {
    switch (ModifierOp) {
    case EMassAbilityOperation::AddBase:
    case EMassAbilityOperation::AddFinal:
        return 0.0f;
    case EMassAbilityOperation::MultiplyAdditive:
    case EMassAbilityOperation::MultiplyCompound:
    case EMassAbilityOperation::DivideAdditive:
        return 1.0f;
    case EMassAbilityOperation::Override:
    default:
        return FinalStatNeutralValue;
    }
}

bool ShouldRender(const UMythicStatDefinition& Definition, float BaseValue, float CurrentValue) {
    switch (Definition.SheetVisibility) {
    case EMythicStatSheetVisibility::Hidden:
        return false;
    case EMythicStatSheetVisibility::Always:
        return true;
    case EMythicStatSheetVisibility::WhenModifiedOrNonNeutral: {
        if (!FMath::IsFinite(BaseValue) || !FMath::IsFinite(CurrentValue)) {
            return false;
        }
        const float Epsilon = MythicStatPresentation::GetComparisonEpsilon(Definition.NumberPresentation);
        return FMath::Abs(CurrentValue - BaseValue) > Epsilon
            || FMath::Abs(BaseValue - Definition.NeutralValue) > Epsilon
            || FMath::Abs(CurrentValue - Definition.NeutralValue) > Epsilon;
    }
    default:
        return false;
    }
}

const UMythicStatDefinition* FindResidentDefinition(const FMythicStat& Attribute) {
    if (!Attribute.IsValid() || !IsInGameThread()) {
        return nullptr;
    }

    UAssetManager* AssetManager = UAssetManager::GetIfInitialized();
    if (!AssetManager) {
        return nullptr;
    }

    TArray<FPrimaryAssetId> StatIds;
    AssetManager->GetPrimaryAssetIdList(UMythicAssetManager::StatDefinitionType, StatIds);

    const UMythicStatDefinition* Match = nullptr;
    for (const FPrimaryAssetId& StatId : StatIds) {
        const UMythicStatDefinition* Candidate =
            Cast<UMythicStatDefinition>(AssetManager->GetPrimaryAssetObject(StatId));
        if (!Candidate || Candidate->StatTag != Attribute) {
            continue;
        }
        if (Match && Match != Candidate) {
#if !UE_BUILD_SHIPPING
            UE_LOG(LogTemp, Error,
                   TEXT("Two loaded stat definitions share the stat '%s': %s and %s."),
                   *Attribute.GetName(), *GetNameSafe(Match), *GetNameSafe(Candidate));
#endif
            return nullptr;
        }
        Match = Candidate;
    }
    return Match;
}

FText GetUnknownStatDiagnostic() {
#if UE_BUILD_SHIPPING
    return FText::GetEmpty();
#else
    return NSLOCTEXT("MythicStats", "UnknownStatDiagnostic", "Unknown Stat");
#endif
}

FString GetAttributeName(const FMythicStat& Attribute) {
    const UMythicStatDefinition* Definition = FindResidentDefinition(Attribute);
    return Definition && !Definition->DisplayName.IsEmpty() ? Definition->DisplayName.ToString() : Attribute.GetName();
}

FString DescribeEffectName(const UMythicEffect* Definition) {
    return BreakdownObjectName(Definition);
}

FString DescribeEffectSource(const FMythicEffectContextHandle& Context) {
    const UObject* Source = Context.GetSourceObject();
    const UItemFragment* Fragment = Cast<UItemFragment>(Source);
    const UMythicItemInstance* Item = Fragment ? Fragment->GetOwningItemInstance() : Cast<UMythicItemInstance>(Source);

    if (const auto* Talent = Cast<UTalentDefinition>(Source)) {
        const FString Name = Talent->Name.IsEmpty() ? BreakdownObjectName(Talent) : Talent->Name.ToString();
        return FString::Printf(TEXT("talent %s"), *Name);
    }
    return Item ? BreakdownItemName(Item) : BreakdownObjectName(Source);
}

FString DescribeModifierFactor(const UMythicEffect* Definition, const int32 ModifierIndex) {
    if (!Definition || !Definition->Modifiers.IsValidIndex(ModifierIndex)) {
        return FString();
    }
    const auto& Amount = Definition->Modifiers[ModifierIndex].Amount;
    switch (Amount.Source) {
    case EMythicEffectAmountSource::Supplied:
        return Amount.Tag.GetTagLeafName().ToString();
    case EMythicEffectAmountSource::Calculated:
        return BreakdownClassName(Amount.Calculation.Get());
    default:
        return FString();
    }
}

FString DescribeTimeRemaining(const float MinSeconds, const float MaxSeconds) {
    if (MinSeconds < 0.0f) {
        return TEXT("permanent");
    }
    return FMath::IsNearlyEqual(MinSeconds, MaxSeconds, 0.05f)
        ? FString::Printf(TEXT("%.1f s left"), MinSeconds)
        : FString::Printf(TEXT("%.1f-%.1f s left"), MinSeconds, MaxSeconds);
}

void GroupAttributeTerms(const TArray<FMythicAttributeTerm>& Terms, TArray<FMythicAttributeTermGroup>& OutGroups) {
    OutGroups.Reset();
    for (int32 Index = 0; Index < Terms.Num(); ++Index) {
        const FMythicAttributeTerm& Term = Terms[Index];
        FMythicAttributeTermGroup* Group = OutGroups.FindByPredicate([&Terms, &Term](const FMythicAttributeTermGroup& Candidate) {
            return IsSameBreakdownGroup(Terms[Candidate.First], Term);
        });
        if (!Group) {
            Group = &OutGroups.AddDefaulted_GetRef();
            Group->First = Index;
            Group->MinTimeRemaining = Term.TimeRemaining;
            Group->MaxTimeRemaining = Term.TimeRemaining;
        }
        ++Group->Count;
        Group->MinTimeRemaining = FMath::Min(Group->MinTimeRemaining, Term.TimeRemaining);
        Group->MaxTimeRemaining = FMath::Max(Group->MaxTimeRemaining, Term.TimeRemaining);
    }
}

FString DescribeBreakdownSummary(const FMythicAttributeBreakdown& Breakdown, const float LiveValue) {
    TArray<FString> Notes;
    if (Breakdown.Evaluated != Breakdown.Stored) {
        Notes.Add(TEXT("evaluated ") + BreakdownNumber(Breakdown.Evaluated));
    }
    if (!Breakdown.ClampReason.IsNone()) {
        Notes.Add(TEXT("clamp: ") + Breakdown.ClampReason.ToString());
    }
    if (Breakdown.BaseOrigin == EMythicAttributeBaseOrigin::Unexplained) {
        Notes.Add(TEXT("base ") + BreakdownNumber(Breakdown.Base) + TEXT(" not explained"));
    }
    if (LiveValue != Breakdown.Stored) {
        Notes.Add(TEXT("live ") + BreakdownNumber(LiveValue));
    }
    FString Line = BreakdownAttributeLabel(Breakdown.Attribute) + TEXT("  ") + BreakdownNumber(Breakdown.Stored);
    if (!Notes.IsEmpty()) {
        Line += TEXT("  [") + FString::Join(Notes, TEXT(" | ")) + TEXT("]");
    }
    return Line;
}

void AppendBreakdownLines(const FMythicAttributeBreakdown& Breakdown, const float LiveValue, TArray<FString>& OutLines) {
    OutLines.Add(TEXT("-- ") + BreakdownAttributeLabel(Breakdown.Attribute));
    if (Breakdown.BaseOrigin == EMythicAttributeBaseOrigin::Character) {
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s"), TEXT("start"), *BreakdownNumber(Breakdown.Start)));
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s  before gear"), TEXT("rewards"), *BreakdownNumber(Breakdown.BeforeGear)));
    }
    OutLines.Add(FString::Printf(TEXT("  %-10s %10s  %s"), TEXT("base"), *BreakdownNumber(Breakdown.Base),
                                 BreakdownBaseOrigin(Breakdown.BaseOrigin)));

    TArray<FMythicAttributeTermGroup> Groups;
    GroupAttributeTerms(Breakdown.Terms, Groups);
    for (const FBreakdownOpLabel& Row : BreakdownEngineOrder) {
        for (const FMythicAttributeTermGroup& Group : Groups) {
            const FMythicAttributeTerm& Term = Breakdown.Terms[Group.First];
            if (Term.Op == Row.Op) OutLines.Add(BreakdownGroupLine(Row.Label, Term, Group));
        }
    }

    if (!Breakdown.Terms.IsEmpty()) {
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s  evaluated"), TEXT("="), *BreakdownNumber(Breakdown.Evaluated)));
    }
    if (!Breakdown.ClampReason.IsNone()) {
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s  %s"), TEXT("clamp"), *BreakdownNumber(Breakdown.Stored),
                                     *Breakdown.ClampReason.ToString()));
    } else if (Breakdown.Stored != Breakdown.Evaluated) {
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s  includes changes only the server holds"), TEXT("server"),
                                     *BreakdownNumber(Breakdown.Stored)));
    }
    if (LiveValue != Breakdown.Stored) {
        OutLines.Add(FString::Printf(TEXT("  %-10s %10s  differs from stored"), TEXT("live"), *BreakdownNumber(LiveValue)));
    }
}
}
