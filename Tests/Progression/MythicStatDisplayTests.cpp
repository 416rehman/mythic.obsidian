#include "Misc/AutomationTest.h"

#include "Stats/MythicStatDefinition.h"
#include "UI/ViewModels/MythicStatDisplay.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatDisplayFormatsTest,
    "Mythic.UI.StatDisplayFormats",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatDisplayFormatsTest::RunTest(const FString& Parameters) {
    TestEqual(TEXT("the migrated enum keeps Flat's serialized value"),
              static_cast<uint8>(EMythicStatFormat::Flat), static_cast<uint8>(0));
    TestEqual(TEXT("the migrated enum keeps Bipolar's serialized value"),
              static_cast<uint8>(EMythicStatFormat::Bipolar), static_cast<uint8>(5));

    FMythicStatNumberPresentation Percent;
    Percent.Format = EMythicStatFormat::Percent;
    Percent.DecimalPlaces = 1;
    TestEqual(TEXT("a fraction is displayed as a percentage"),
              MythicStatDisplay::FormatValue(0.6f, Percent).ToString(), FString(TEXT("60%")));
    TestEqual(TEXT("default movement scale reads as 100 percent"),
              MythicStatDisplay::FormatValue(1.0f, Percent).ToString(), FString(TEXT("100%")));

    FMythicStatNumberPresentation Multiplier = Percent;
    Multiplier.Format = EMythicStatFormat::Multiplier;
    TestEqual(TEXT("canonical 0.97 incoming-damage multiplier reads as a three percent reduction"),
              MythicStatDisplay::FormatValue(0.97f, Multiplier).ToString(), FString(TEXT("-3%")));
    TestEqual(TEXT("a +0.06 additive contribution to a multiplier formats as six percentage points"),
              MythicStatDisplay::FormatBonus(0.06f, Percent).ToString(), FString(TEXT("+6%")));

    FMythicStatNumberPresentation Recovery;
    Recovery.Format = EMythicStatFormat::PerSecond;
    Recovery.DecimalPlaces = 2;
    TestEqual(TEXT("a small gain keeps its rate"),
              MythicStatDisplay::FormatBonus(0.05f, Recovery).ToString(), FString(TEXT("+0.05/s")));
    TestEqual(TEXT("a small penalty keeps its sign"),
              MythicStatDisplay::FormatBonus(-0.05f, Recovery).ToString(), FString(TEXT("-0.05/s")));
    TestTrue(TEXT("noise is quiet during comparison"), MythicStatDisplay::FormatBonus(.002f, Recovery).IsEmpty());
    TestEqual(TEXT("a small real grant keeps its sign, first significant digit and rate"),
              MythicStatDisplay::FormatAward(.002f, Recovery).ToString(), FString(TEXT("+0.002/s")));
    TestEqual(TEXT("a small real penalty keeps its display units"),
              MythicStatDisplay::FormatAward(-.00004f, Percent).ToString(), FString(TEXT("-0.004%")));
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
