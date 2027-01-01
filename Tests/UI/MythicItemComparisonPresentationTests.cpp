// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Internationalization/BreakIterator.h"

#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Inventory/ViewModels/MythicTags_ItemMetrics.h"
#include "Stats/MythicStatDefinition.h"
#include "System/MythicAssetManager.h"
#include "UI/ViewModels/MythicAffixViewData.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/MythicUIStyle.h"
#include "Player/MythicLocalPlayer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMenuFrameTest, "Mythic.UI.Gear.ViewportField",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMenuFrameTest::RunTest(const FString &) {
    constexpr double Height = 1080.;
    const double Anchor = FMythicUIStyle::Get().PackSubjectX;
    for (const double Ratio : {4./3., 16./10., 16./9., 21./9., 32./9.}) {
        const double Fraction = FMythicUIStyle::ReadingFraction(Ratio);
        TestTrue(TEXT("The inner portrait and the controls reserve the same margin"),
            FMath::IsNearlyEqual(FMythicUIStyle::ReadingFraction(Ratio, .9), Fraction * .9));
        const double Width = Ratio * Height;
        const double Field = FMath::Min(1920., Width);
        TestTrue(TEXT("Menus use the smaller of 16:9 and the local display"),
                 FMath::IsNearlyEqual(Fraction * Width, Field, .01));
        const double Projected = Width * (1. - (1. - 2. * Anchor) * Fraction) * .5;
        TestTrue(TEXT("The optical centre stays in the same gap"), FMath::IsNearlyEqual(Projected,
            (Width - Field) * .5 + Field * Anchor, .01));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicComparisonChoiceTest, "Mythic.UI.Gear.ComparisonPreference",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicComparisonChoiceTest::RunTest(const FString &)
{
    FMythicComparisonChoice First, Second;
    const int32 Rings[] = {8, 12};
    const int32 Blade[] = {1};
    TestEqual(TEXT("Starts with a single card"), First.Resolve(Rings), INDEX_NONE);
    First.Advance(Rings);
    TestEqual(TEXT("First occupied position"), First.Resolve(Rings), 8);
    First.Advance(Rings);
    TestEqual(TEXT("Other ring"), First.Resolve(Rings), 12);
    TestEqual(TEXT("Other player is unaffected"), Second.Resolve(Rings), INDEX_NONE);
    First.Advance({});
    TestEqual(TEXT("No unrelated baseline for a potion"), First.Resolve({}), INDEX_NONE);
    TestEqual(TEXT("Automatically compares the sword"), First.Resolve(Blade), 1);
    TestEqual(TEXT("Returns to the preferred ring"), First.Resolve(Rings), 12);
    First.Advance(Blade);
    TestFalse(TEXT("Toggle off from a different family"), First.IsEnabled());
    First.Advance(Rings);
    First.Advance(Rings);
    First.Advance(Rings);
    TestFalse(TEXT("Cycling past the final position turns comparison off"), First.IsEnabled());
    return true;
}

namespace {

FAttributeDiff MakeVisibleDiff(
    const FString &Delta,
    const EMythicStatValueMovement Movement,
    const EMythicComparisonVerdict Verdict) {
    FAttributeDiff Diff;
    Diff.ComparisonTag = ITEM_METRIC_WEAPON_DAMAGE_PER_SECOND.GetTag();
    Diff.FormattedDelta = FText::FromString(Delta);
    Diff.Movement = Movement;
    Diff.Verdict = Verdict;
    return Diff;
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCompactItemComparisonPresentationTest,
    "Mythic.UI.ItemComparison.CompactPresentation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCompactItemComparisonPresentationTest::RunTest(const FString &Parameters) {
    FAttributeDiff SharedIncrease = MakeVisibleDiff(
        TEXT("+6.8%"),
        EMythicStatValueMovement::Increase,
        EMythicComparisonVerdict::Better);
    TestEqual(
        TEXT("a shared stat renders only its canonical signed delta"),
        FMythicItemComparisonPresentation::BuildDeltaToken(SharedIncrease).ToString(),
        FString(TEXT("+6.8%")));
    TestTrue(
        TEXT("a signed shared delta needs no redundant direction glyph"),
        FMythicItemComparisonPresentation::BuildMovementGlyph(SharedIncrease).IsEmpty());

    FAttributeDiff CandidateOnly = SharedIncrease;
    CandidateOnly.bCandidateOnly = true;
    TestEqual(
        TEXT("a candidate-only affix retains its signed numeric value"),
        FMythicItemComparisonPresentation::BuildDeltaToken(CandidateOnly).ToString(),
        FString(TEXT("+6.8%")));
    TestTrue(
        TEXT("a candidate-only number needs no redundant direction glyph"),
        FMythicItemComparisonPresentation::BuildMovementGlyph(CandidateOnly).IsEmpty());

    FAttributeDiff BaselineOnly = MakeVisibleDiff(
        TEXT("-61.3%"),
        EMythicStatValueMovement::Decrease,
        EMythicComparisonVerdict::Worse);
    BaselineOnly.bBaselineOnly = true;
    TestEqual(
        TEXT("a removed equipped affix renders as a signed numeric decrease"),
        FMythicItemComparisonPresentation::BuildDeltaToken(BaselineOnly).ToString(),
        FString(TEXT("-61.3%")));
    TestTrue(
        TEXT("a baseline-only decrease needs no redundant direction glyph"),
        FMythicItemComparisonPresentation::BuildMovementGlyph(BaselineOnly).IsEmpty());

    FAttributeDiff Equal = SharedIncrease;
    Equal.Movement = EMythicStatValueMovement::Equal;
    Equal.FormattedDelta = FText::GetEmpty();
    TestFalse(
        TEXT("an equal stat emits no comparison chrome"),
        FMythicItemComparisonPresentation::HasVisibleDelta(Equal));
    TestTrue(
        TEXT("an equal stat has no token"),
        FMythicItemComparisonPresentation::BuildDeltaToken(Equal).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicItemComparisonColorSemanticsTest,
    "Mythic.UI.ItemComparison.ColorSemantics",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicItemComparisonColorSemanticsTest::RunTest(const FString &Parameters) {
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    const FLinearColor Better = FMythicItemComparisonPresentation::ResolveOutcomeColor(
        EMythicComparisonVerdict::Better);
    const FLinearColor Worse = FMythicItemComparisonPresentation::ResolveOutcomeColor(
        EMythicComparisonVerdict::Worse);
    const FLinearColor Neutral = FMythicItemComparisonPresentation::ResolveOutcomeColor(
        EMythicComparisonVerdict::Neutral);

    TestEqual(TEXT("better uses the comparison-specific green"), Better, Style.ComparisonBetter);
    TestEqual(TEXT("worse uses the comparison-specific red"), Worse, Style.ComparisonWorse);
    TestEqual(TEXT("neutral uses the comparison-specific neutral"), Neutral, Style.ComparisonNeutral);
    TestTrue(TEXT("the improvement color is visibly green"), Better.G > Better.R && Better.G > Better.B);
    TestTrue(TEXT("the downgrade color is visibly red"), Worse.R > Worse.G && Worse.R > Worse.B);

    FAttributeDiff LowerIsBetterDecrease = MakeVisibleDiff(
        TEXT("-4.8%"),
        EMythicStatValueMovement::Decrease,
        EMythicComparisonVerdict::Better);
    TestEqual(
        TEXT("a lower-is-better decrease remains green even though its direction glyph points down"),
        FMythicItemComparisonPresentation::ResolveOutcomeColor(LowerIsBetterDecrease.Verdict),
        Style.ComparisonBetter);
    TestTrue(
        TEXT("the signed lower-is-better delta needs no redundant direction glyph"),
        FMythicItemComparisonPresentation::BuildMovementGlyph(LowerIsBetterDecrease).IsEmpty());

    FAttributeDiff BetterDiff = MakeVisibleDiff(
        TEXT("+1"),
        EMythicStatValueMovement::Increase,
        EMythicComparisonVerdict::Better);
    FAttributeDiff WorseDiff = MakeVisibleDiff(
        TEXT("-1"),
        EMythicStatValueMovement::Decrease,
        EMythicComparisonVerdict::Worse);
    const TArray<const FAttributeDiff *> Mixed = {&BetterDiff, &WorseDiff};
    TestEqual(
        TEXT("a mixed multi-channel row cannot lie with a single green or red color"),
        FMythicItemComparisonPresentation::ResolveCombinedOutcomeColor(Mixed),
        Style.ComparisonNeutral);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSideBySideComparisonTest,
    "Mythic.Arch.UI.ItemComparison.BothValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSideBySideComparisonTest::RunTest(const FString &) {
    FMythicWeaponAttackViewData Selected;
    Selected.bIsValid = true;
    Selected.DamagePerSecond = 84.8f;
    Selected.DamagePerSecondText = FText::FromString(TEXT("84.8"));
    Selected.DamagePerHitText = FText::FromString(TEXT("43 - 64.5"));
    Selected.AttacksPerSecondText = FText::FromString(TEXT("1.58"));
    FMythicWeaponAttackViewData Worn = Selected;
    Worn.DamagePerSecond = 72.f;
    Worn.DamagePerSecondText = FText::FromString(TEXT("72.0"));
    Worn.DamagePerHitText = FText::FromString(TEXT("37 - 50"));
    TArray<FMythicItemFact> Rows;
    FMythicItemFacts::AppendAttacks(Selected, Worn, Rows);
    if (!TestEqual(TEXT("damage, range and rate"), Rows.Num(), 3)) return false;
    TestTrue(TEXT("inspected and worn damage are both absolute values"),
        Rows[0].Inspected.EqualTo(Selected.DamagePerSecondText) && Rows[0].Equipped.EqualTo(Worn.DamagePerSecondText));
    TestTrue(TEXT("a change in the mean cannot replace either range"),
        Rows[1].Inspected.EqualTo(Selected.DamagePerHitText) && Rows[1].Equipped.EqualTo(Worn.DamagePerHitText)
        && Rows[1].Difference.IsEmpty());
    TestTrue(TEXT("unchanged values retained"), Rows[2].Inspected.EqualTo(Rows[2].Equipped) && !Rows[2].Inspected.IsEmpty());

    auto MakeAffix = [](FGameplayTag Key, const TCHAR *Amount) {
        FAffixDisplayData Result;
        auto &Value = Result.ViewData.Values.AddDefaulted_GetRef();
        Value.StatTag = Key;
        Value.FormattedValue = FText::FromString(Amount);
        Value.ComparisonValue = FCString::Atof(Amount);
        Value.FormattedRange = FText::FromString(TEXT("0 - 10"));
        return Result;
    };
    const auto A = ITEM_METRIC_DURABILITY.GetTag();
    const auto B = ITEM_METRIC_WEAPON_ATTACKS_PER_SECOND.GetTag();
    const auto C = ITEM_METRIC_WEAPON_AVERAGE_DAMAGE_PER_HIT.GetTag();
    TArray<FAffixDisplayData> Left = {MakeAffix(A, TEXT("0")), MakeAffix(B, TEXT("5")), MakeAffix(B, TEXT("7"))};
    TArray<FAffixDisplayData> Right = {MakeAffix(B, TEXT("2")), MakeAffix(C, TEXT("9"))};
    Left[1].ViewData.Values[0].bPerfectRoll = true;
    Right[1].ViewData.Values[0].bPerfectRoll = true;
    Rows.Reset();
    FMythicItemFacts::AppendAffixes(Left, Right, true, true, Rows);
    if (!TestEqual(TEXT("multiset union preserves repeated contributions"), Rows.Num(), 4)) return false;
    TestTrue(TEXT("a genuine zero differs from an absent value"), Rows[0].Inspected.ToString() == TEXT("0") && Rows[0].Equipped.IsEmpty());
    TestTrue(TEXT("like tags align across different source orders"), Rows[1].Equipped.ToString() == TEXT("2"));
    TestTrue(TEXT("a single equipped contribution cannot be matched twice"), Rows[2].Equipped.IsEmpty());
    TestTrue(TEXT("worn-only value retained with range"), Rows[3].Inspected.IsEmpty()
        && Rows[3].Equipped.ToString() == TEXT("9") && !Rows[3].EquippedNote.IsEmpty());

    TestTrue(TEXT("the mark belongs to the actual roll"), Rows[1].bInspectedPerfect
        && !Rows[1].bEquippedPerfect && !Rows[2].bInspectedPerfect && Rows[3].bEquippedPerfect);
    Right[0].ViewData.ApplicationScope = EMythicAffixApplicationScope::Action;
    Rows.Reset();
    FMythicItemFacts::AppendAffixes(Left, Right, false, false, Rows);
    if (!TestEqual(TEXT("conditional and permanent effects remain separate"), Rows.Num(), 5)) return false;
    TestTrue(TEXT("a perfect roll survives hidden ranges"), Rows[1].bInspectedPerfect);
    TestTrue(TEXT("turning off ranges and one-sided deltas preserves the full list"),
        !Rows.ContainsByPredicate([](const FMythicItemFact &Row) {
            return !Row.InspectedNote.IsEmpty() || !Row.EquippedNote.IsEmpty() || !Row.Difference.IsEmpty();
        }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAuthoredRollTest, "Mythic.UI.Items.AuthoredRolls",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAuthoredRollTest::RunTest(const FString &) {
    using EOp = EMassAbilityOperation;
    auto &Assets = UAssetManager::Get();
    const auto Read = [&Assets](FName Tag) {
        const auto Path = Assets.GetPrimaryAssetPath(FPrimaryAssetId(UMythicAssetManager::StatDefinitionType, Tag));
        return Cast<UMythicStatDefinition>(Path.TryLoad());
    };
    const auto *Armor = Read(TEXT("Stat.Attribute.Armor"));
    const auto *Crit = Read(TEXT("Stat.Attribute.CriticalHitChance"));
    const auto *Power = Read(TEXT("Stat.Attribute.Power"));
    const auto *Duration = Read(TEXT("Stat.Attribute.BurnDurationMultiplier"));
    const auto *Damage = Read(TEXT("Stat.Attribute.DamagePerHit"));
    if (!TestTrue(TEXT("the card has authored stats"), Armor && Crit && Power && Duration && Damage)) return false;

    const auto Range = [](int32 From, FText To) {
        return FText::Format(NSLOCTEXT("MythicStats", "RollRange", "[{0}–{1}]"), FText::AsNumber(From), To).ToString();
    };
    FNumberFormattingOptions Signed;
    Signed.SetAlwaysSign(true);
    FMythicAffixValueViewData Roll;
    TestTrue(TEXT("armour roll"), Roll.SetModifier(*Armor, EOp::AddBase, 12.f));
    TestTrue(TEXT("authored name"), !Roll.StatLabel.IsEmpty() && Roll.StatLabel.IdenticalTo(Armor->DisplayName));
    TestEqual(TEXT("a gain reads as good"), Roll.ComparisonDirection, EMythicStatComparisonDirection::HigherIsBetter);
    TestEqual(TEXT("signed points"), Roll.FormattedValue.ToString(), FText::AsNumber(12, &Signed).ToString());
    TestTrue(TEXT("chance roll"), Roll.SetModifier(*Crit, EOp::AddBase, .15f));
    TestEqual(TEXT("percentage"), Roll.FormattedValue.ToString(), FText::AsPercent(.15, &Signed).ToString());
    const auto Benefit = Roll.FormatContribution().ToString();
    TestTrue(TEXT("Chance uses the same displayed percent on a remedy"),
        Benefit.Contains(Crit->DisplayName.ToString()) && Benefit.Contains(Roll.FormattedValue.ToString()));
    Roll.SetRollBand(.1f, .25f);
    TestEqual(TEXT("chance uses one local unit"), Roll.FormattedRange.ToString(), Range(10, FText::AsPercent(.25)));
    TArray<FHistoricTextFormatData> History;
    FTextInspector::GetHistoricFormatData(Roll.FormattedRange, History);
    TestFalse(TEXT("limits keep their format history"), History.IsEmpty());
    TestTrue(TEXT("power roll"), Roll.SetModifier(*Power, EOp::AddBase, 8.f));
    TestTrue(TEXT("a new roll starts without the previous range"), Roll.FormattedRange.IsEmpty());
    Roll.SetRollBand(4.f, 9.f);
    TestEqual(TEXT("whole points"), Roll.FormattedValue.ToString(), FText::AsNumber(8, &Signed).ToString());
    TestEqual(TEXT("power range"), Roll.FormattedRange.ToString(), Range(4, FText::AsNumber(9)));
    TestTrue(TEXT("burn duration"), Roll.SetModifier(*Duration, EOp::AddBase, .1f));
    Roll.SetRollBand(.06f, .16f);
    TestEqual(TEXT("adding percentage points"), Roll.FormattedValue.ToString(), FText::AsPercent(.1, &Signed).ToString());
    TestEqual(TEXT("matching units"), Roll.FormattedRange.ToString(), Range(6, FText::AsPercent(.16)));

    TestTrue(TEXT("division"), Roll.SetModifier(*Duration, EOp::DivideAdditive, 2.f));
    Roll.SetRollBand(1.f, 2.f);
    TestEqual(TEXT("a larger divisor reduces the result"), Roll.FormattedValue.ToString(), FText::AsPercent(-.5, &Signed).ToString());
    TestEqual(TEXT("range in target space"), Roll.FormattedRange.ToString(), Range(-50, FText::AsPercent(0.)));
    Roll.ComparisonDirection = EMythicStatComparisonDirection::LowerIsBetter;
    TestTrue(TEXT("Halving a harmful duration is a benefit"), Roll.FormatContribution().ToString().Contains(TEXT("<Pos>")));
    Roll.ComparisonDirection = EMythicStatComparisonDirection::HigherIsBetter;
    TestTrue(TEXT("Halving a beneficial duration is a loss"), Roll.FormatContribution().ToString().Contains(TEXT("<Neg>")));
    Roll.ComparisonDirection = EMythicStatComparisonDirection::Neutral;
    TestTrue(TEXT("An unordered change stays neutral"), Roll.FormatContribution().ToString().Contains(TEXT("<Val>")));
    TestTrue(TEXT("An override states the target without predicting the change"),
        Roll.SetModifier(*Power, EOp::Override, 5.f) && Roll.FormatContribution().ToString().Contains(TEXT("<Val>")));
    TestFalse(TEXT("no divide by zero"), Roll.SetModifier(*Duration, EOp::DivideAdditive, 0.f));
    TestTrue(TEXT("An invalid divisor leaves no offer"), Roll.FormatContribution().IsEmpty());
    TestTrue(TEXT("invalid rolls leave nothing behind"), Roll.StatLabel.IsEmpty() && Roll.FormattedRange.IsEmpty());

    FMythicAffixMagnitudeBand Band;
    Band.Min = 6.f;
    Band.Max = 11.f;
    Band.ScaleMode = EMythicAffixScaleMode::Linear;
    Band.LinearPerItemLevel = 1.f;
    float Minimum = 0.f;
    float Maximum = 0.f;
    TestTrue(TEXT("item level"), UMythicAffixDefinition::ResolveMagnitudeBand(Band, 50, Minimum, Maximum));
    TestTrue(TEXT("damage roll"), Roll.SetModifier(*Damage, EOp::AddBase, 60.f));
    Roll.SetRollBand(Minimum, Maximum);
    TestEqual(TEXT("scaled limits"), Roll.FormattedRange.ToString(), Range(56, FText::AsNumber(61)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPerfectRollTest, "Mythic.UI.Items.PerfectRoll",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPerfectRollTest::RunTest(const FString &) {
    using EDirection = EMythicStatComparisonDirection;
    FMythicAffixValueViewData Value;
    Value.ComparisonDirection = EDirection::HigherIsBetter;
    Value.RawValue = 2.f;
    Value.SetRollBand(1.f, 2.f);
    TestTrue(TEXT("perfect top endpoint"), Value.bPerfectRoll && !Value.FormattedRange.IsEmpty());
    Value.NumberPresentation.Format = EMythicStatFormat::Percent;
    Value.SetRollBand(.05f, .12f);
    TestEqual(TEXT("one unit per range"), Value.FormattedRange.ToString(),
              FText::Format(NSLOCTEXT("MythicStats", "RollRange", "[{0}–{1}]"), FText::AsNumber(5), FText::AsPercent(.12)).ToString());
    Value.RawValue = 1.99999f;
    Value.SetRollBand(1.f, 2.f);
    TestFalse(TEXT("rounded near miss"), Value.bPerfectRoll);
    Value.ComparisonDirection = EDirection::LowerIsBetter;
    Value.RawValue = 1.f;
    Value.SetRollBand(1.f, 2.f);
    TestTrue(TEXT("lower cooldown"), Value.bPerfectRoll);
    Value.SetRollBand(1.f, 1.f);
    TestTrue(TEXT("fixed roll has no seal or range"), !Value.bPerfectRoll && Value.FormattedRange.IsEmpty());
    Value.ModifierOp = EMassAbilityOperation::DivideAdditive;
    Value.RawValue = 2.f;
    Value.SetRollBand(1.f, 2.f);
    TestTrue(TEXT("larger divisor means smaller contribution"), Value.bPerfectRoll);
    Value.ComparisonDirection = EDirection::Neutral;
    Value.SetRollBand(1.f, 2.f);
    TestFalse(TEXT("ambiguous direction"), Value.bPerfectRoll);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicItemReadingTest, "Mythic.UI.Items.CompleteComparison",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicItemReadingTest::RunTest(const FString &) {
    using ELine = EMythicItemLine;
    TArray<FMythicItemFact> Facts;
    for (const ELine Kind : {ELine::Description, ELine::Modifier, ELine::Socket, ELine::Modifier, ELine::Talent,
                             ELine::Talent, ELine::Power, ELine::Measure, ELine::Attack, ELine::Socket}) {
        Facts.AddDefaulted_GetRef().Kind = Kind;
    }
    Facts[3].Inspected = FText::AsNumber(3);
    Facts[3].Equipped = FText::AsNumber(4);
    const int32 Total = Facts.Num();
    FMythicItemFacts::OrderForComparison(Facts);
    TestEqual(TEXT("Every item line survives comparison"), Facts.Num(), Total);
    TestEqual(TEXT("Each talent survives independently"),
              Facts.FilterByPredicate([](const auto &Fact) { return Fact.Kind == ELine::Talent; }).Num(), 2);
    const auto *First = Facts.FindByPredicate([](const auto &Fact) { return Fact.Kind == ELine::Modifier; });
    TestTrue(TEXT("The pair comes before one-sided rolls"), First && !First->Equipped.IsEmpty());

    TArray<FMythicItemFact> Sparse;
    for (const auto Kind : {ELine::Modifier, ELine::Modifier, ELine::Modifier, ELine::Talent, ELine::Talent, ELine::Socket}) {
        Sparse.AddDefaulted_GetRef().Kind = Kind;
    }
    Sparse[0].Inspected = Sparse[1].Equipped = Sparse[2].Inspected = FText::AsNumber(10);
    Sparse[3].Label = FText::FromString(TEXT("Left"));
    Sparse[4].EquippedLabel = FText::FromString(TEXT("Right"));
    Sparse[5].Inspected = Sparse[5].Equipped = FText::AsNumber(1);
    FMythicItemFacts::OrderForComparison(Sparse);
    TestEqual(TEXT("Two unrelated properties can share one visual row"), Sparse[0].ComparisonRow, Sparse[1].ComparisonRow);
    TestEqual(TEXT("The third property stays in its column"), Sparse[2].ComparisonRow, 1);
    TestEqual(TEXT("Talents clear both columns"), Sparse[3].ComparisonRow, 2);
    TestEqual(TEXT("Talent names alone are valid"), Sparse[4].ComparisonRow, 2);
    TestEqual(TEXT("Socket section realigns after distinct talents"), Sparse[5].ComparisonRow, 3);
    const auto Description = FText::FromString(TEXT("Adds <Roll>5</> <Context>[3–6]</> in <Roll>9 s</><Context>[6-12 s]</>."));
    TestEqual(TEXT("Shown ranges keep their style with one space, even with adjacent tags"),
              FMythicItemFacts::FormatEffect(Description, true).ToString(),
              FString(TEXT("Adds <Roll>5</>\u00a0<Context>[3\u22126]</> in <Roll>9\u00a0s</>\u00a0<Context>[6\u221212\u00a0s]</>.")));
    const auto Timed = FText::Format(INVTEXT("<Roll>{0} s</> <Context>[1-4]</>"), FText::AsNumber(2.5));
    const FText TimedReading = FMythicItemFacts::FormatEffect(Timed, false);
    TestEqual(TEXT("A rolled duration uses the local decimal separator"),
        TimedReading.ToString(), FString(TEXT("<Roll>")) + FText::AsNumber(2.5).ToString() + TEXT("\u00a0s</>"));
    TestEqual(TEXT("A different display language cannot replace the source wording"),
        TimedReading.BuildSourceString(), FString(TEXT("<Roll>")) + FText::AsNumber(2.5).BuildSourceString() + TEXT("\u00a0s</>"));
    const auto Unrolled = FText::FromString(TEXT("Restore <Roll>10–20%</> within <Roll>4–6 s</>."));
    TestEqual(TEXT("unrolled endpoints stay with each other even when extra ranges are off"),
        FMythicItemFacts::FormatEffect(Unrolled, false).ToString(),
        FString(TEXT("Restore <Roll>10\u221220%</> within <Roll>4\u22126\u00a0s</>.")));
    const auto Both = FText::Join(FText::FromString(TEXT("\n")), Description, Unrolled);
    for (const bool bRanges : {true, false}) {
        TestEqual(TEXT("Reading several effects keeps the same lines as reading them separately"),
            FMythicItemFacts::FormatEffect(Both, bRanges).ToString(),
            FMythicItemFacts::FormatEffect(Description, bRanges).ToString() + TEXT("\n")
            + FMythicItemFacts::FormatEffect(Unrolled, bRanges).ToString());
    }
    const auto Breaks = FBreakIterator::CreateLineBreakIterator();
    for (const FString &Span : {FString(TEXT("10\u221220%")), FString(TEXT("4\u22126\u00a0s")), FString(TEXT("[6\u221212]"))}) {
        Breaks->SetString(Span);
        Breaks->ResetToBeginning();
        TestEqual(TEXT("no line break inside a displayed interval"), Breaks->MoveToNext(), Span.Len());
    }
    TestEqual(TEXT("Hidden ranges preserve emphasis and keep the unit with its number"),
              FMythicItemFacts::FormatEffect(Description, false).ToString(), FString(TEXT("Adds <Roll>5</> in <Roll>9\u00a0s</>.")));
    return true;
}
