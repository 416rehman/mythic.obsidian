#include "Misc/AutomationTest.h"

#include "Stats/MythicStatDefinition.h"
#include "UI/ViewModels/MythicStatDisplay.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicLocalStatTest,
    "Mythic.Arch.UI.LocalisedItemNumbers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMythicLocalStatTest::RunTest(const FString &) {
    FMythicStatNumberPresentation Rate;
    Rate.Format = EMythicStatFormat::Percent;
    Rate.DecimalPlaces = 2;
    FNumberFormattingOptions Format;
    Format.SetMaximumFractionalDigits(Rate.DecimalPlaces);
    const auto Percent = FText::AsPercent(.125, &Format);
    TestEqual(TEXT("An item uses the local percent pattern"), MythicStatDisplay::FormatValue(.125f, Rate).ToString(), Percent.ToString());
    TestEqual(TEXT("Both limits share the local unit"), MythicStatDisplay::FormatRollRange(.0625f, .125f, true, Rate).ToString(),
        FText::Format(NSLOCTEXT("MythicStats", "RollRange", "[{0}–{1}]"), FText::AsNumber(6.25, &Format), Percent).ToString());
    Rate.Format = EMythicStatFormat::Multiplier;
    TestEqual(TEXT("A multiplier around one reads as a percent"), MythicStatDisplay::FormatValue(1.125f, Rate).ToString(), Percent.ToString());
    Format.SetAlwaysSign(true);
    for (const float Change : {-.125f, .125f}) {
        TestEqual(TEXT("Comparison follows the locale's sign and percent placement"),
            MythicStatDisplay::FormatBonus(Change, Rate).ToString(), FText::AsPercent(Change, &Format).ToString());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatDisplayFormatsTest,
    "Mythic.UI.StatDisplayFormats",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatDisplayFormatsTest::RunTest(const FString& Parameters) {
    TestEqual(TEXT("the migrated enum keeps Flat's serialized value"),
              static_cast<uint8>(EMythicStatFormat::Flat), static_cast<uint8>(0));
    TestEqual(TEXT("the migrated enum keeps Bipolar's serialized value"),
              static_cast<uint8>(EMythicStatFormat::Bipolar), static_cast<uint8>(5));

    FNumberFormattingOptions Signed;
    Signed.SetAlwaysSign(true).SetMaximumFractionalDigits(3);
    const auto Rate = [&Signed](double Change) {
        return FText::Format(NSLOCTEXT("MythicStats", "NumberWithSuffix", "{0}{1}{2}"),
            FText::AsNumber(Change, &Signed), NSLOCTEXT("MythicStats", "PerSecondSuffix", "/s"), FText()).ToString();
    };
    FMythicStatNumberPresentation Percent;
    Percent.Format = EMythicStatFormat::Percent;
    Percent.DecimalPlaces = 1;
    TestEqual(TEXT("a fraction is displayed as a percentage"),
              MythicStatDisplay::FormatValue(0.6f, Percent).ToString(), FText::AsPercent(.6).ToString());
    TestEqual(TEXT("default movement scale reads as 100 percent"),
              MythicStatDisplay::FormatValue(1.0f, Percent).ToString(), FText::AsPercent(1.).ToString());

    FMythicStatNumberPresentation Multiplier = Percent;
    Multiplier.Format = EMythicStatFormat::Multiplier;
    TestEqual(TEXT("canonical 0.97 incoming-damage multiplier reads as a three percent reduction"),
              MythicStatDisplay::FormatValue(0.97f, Multiplier).ToString(), FText::AsPercent(-.03).ToString());
    TestEqual(TEXT("a +0.06 additive contribution to a multiplier formats as six percentage points"),
              MythicStatDisplay::FormatBonus(0.06f, Percent).ToString(), FText::AsPercent(.06, &Signed).ToString());

    FMythicStatNumberPresentation Recovery;
    Recovery.Format = EMythicStatFormat::PerSecond;
    Recovery.DecimalPlaces = 2;
    TestEqual(TEXT("a small gain keeps its rate"),
              MythicStatDisplay::FormatBonus(0.05f, Recovery).ToString(), Rate(.05));
    TestEqual(TEXT("a small penalty keeps its sign"),
              MythicStatDisplay::FormatBonus(-0.05f, Recovery).ToString(), Rate(-.05));
    TestTrue(TEXT("noise is quiet during comparison"), MythicStatDisplay::FormatBonus(.002f, Recovery).IsEmpty());
    TestEqual(TEXT("a small real grant keeps its sign, first significant digit and rate"),
              MythicStatDisplay::FormatAward(.002f, Recovery).ToString(), Rate(.002));
    TestEqual(TEXT("a small real penalty keeps its display units"),
              MythicStatDisplay::FormatAward(-.00004f, Percent).ToString(), FText::AsPercent(-.00004, &Signed).ToString());
    TestEqual(TEXT("tiny variable rolls show both limits and one rate"),
              MythicStatDisplay::FormatRollRange(.002f, .004f, true, Recovery).ToString(),
              FText::Format(NSLOCTEXT("MythicStats", "RollRange", "[{0}–{1}]"), FText::AsNumber(.002),
                  FText::Format(NSLOCTEXT("MythicStats", "NumberWithSuffix", "{0}{1}{2}"), FText::AsNumber(.004),
                      NSLOCTEXT("MythicStats", "PerSecondSuffix", "/s"), FText())).ToString());
    TestTrue(TEXT("no change adds no rate"), MythicStatDisplay::FormatBonus(0.f, Recovery).IsEmpty());

    FMythicStatNumberPresentation Integer;
    Integer.Format = EMythicStatFormat::Integer;
    Integer.DecimalPlaces = 4;
    TestEqual(TEXT("integer comparison precision follows its forced zero-decimal rendering"),
              MythicStatPresentation::GetComparisonEpsilon(Integer), 0.5f);
    TestTrue(TEXT("a sub-half integer delta cannot render as a misleading plus zero chip"),
             MythicStatDisplay::FormatBonus(0.1f, Integer).IsEmpty());

    UMythicStatDefinition* Definition = NewObject<UMythicStatDefinition>(GetTransientPackage());
    Definition->NumberPresentation = Multiplier;
    const FMythicStatNumberPresentation Additive = MythicStatDisplay::ResolveModifierPresentation(
        *Definition, EMassAbilityOperation::AddBase);
    TestEqual(TEXT("additive modifiers on multiplier stats use percent presentation"),
              Additive.Format, EMythicStatFormat::Percent);

    const FMythicStatNumberPresentation Compound = MythicStatDisplay::ResolveModifierPresentation(
        *Definition, EMassAbilityOperation::MultiplyCompound);
    TestEqual(TEXT("compound multipliers retain one-based multiplier presentation"),
              Compound.Format, EMythicStatFormat::Multiplier);
    TestEqual(TEXT("an additive contribution has zero identity even when the final stat is one-neutral"),
              MythicStatDisplay::GetModifierContributionIdentity(EMassAbilityOperation::AddBase, 1.0f), 0.0f);
    TestEqual(TEXT("a compound contribution has one identity even when the final stat is zero-neutral"),
              MythicStatDisplay::GetModifierContributionIdentity(EMassAbilityOperation::MultiplyCompound, 0.0f), 1.0f);

    Definition->NeutralValue = 1.0f;
    Definition->SheetVisibility = EMythicStatSheetVisibility::WhenModifiedOrNonNeutral;
    TestFalse(TEXT("a neutral unmodified stat stays hidden"),
              MythicStatDisplay::ShouldRender(*Definition, 1.0f, 1.0f));
    TestTrue(TEXT("a difference between base and final makes the row visible"),
             MythicStatDisplay::ShouldRender(*Definition, 1.0f, 0.97f));
    Definition->SheetVisibility = EMythicStatSheetVisibility::Hidden;
    TestFalse(TEXT("Hidden is absolute even for a modified stat"),
              MythicStatDisplay::ShouldRender(*Definition, 1.0f, 0.97f));

    return true;
}
