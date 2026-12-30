#include "Misc/AutomationTest.h"
#include "Engine/AssetManager.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatContribution.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatCategoryDefinition.h"
#include "Stats/MythicStatDefinition.h"
#include "System/MythicAssetManager.h"
#include "Stats/MythicTags_Stats.h"
#include "UI/ViewModels/MythicStatDisplay.h"

namespace {
UMythicStatDefinition* LoadStatDefinition(const FMythicStat& Attribute) {
    if (!Attribute.IsValid()) {
        return nullptr;
    }

    UAssetManager& AssetManager = UAssetManager::Get();
    TArray<FPrimaryAssetId> StatIds;
    AssetManager.GetPrimaryAssetIdList(UMythicAssetManager::StatDefinitionType, StatIds);
    for (const FPrimaryAssetId& StatId : StatIds) {
        UMythicStatDefinition* Definition = Cast<UMythicStatDefinition>(
            AssetManager.GetPrimaryAssetPath(StatId).TryLoad());
        if (Definition && Definition->StatTag == Attribute) {
            return Definition;
        }
    }
    return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPrimaryStatTierTest,
    "Mythic.UI.PrimaryStatTier",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPrimaryStatTierTest::RunTest(const FString &Parameters) {
    const FPrimaryAssetId PrimaryCategoryId(
        UMythicAssetManager::StatCategoryDefinitionType, FName(TEXT("Stat.Category.Primary")));
    const UMythicStatDefinition* Power = LoadStatDefinition(STAT_POWER);
    const UMythicStatDefinition* Strength = LoadStatDefinition(STAT_STRENGTH);
    if (!TestNotNull(TEXT("Power has a canonical StatDefinition"), Power)
        || !TestNotNull(TEXT("Strength has a canonical StatDefinition"), Strength)) {
        return false;
    }

    TestEqual(TEXT("Power is in the authored Primary category"), Power->Category.GetPrimaryAssetId(), PrimaryCategoryId);
    TestEqual(TEXT("Strength is in the authored Primary category"), Strength->Category.GetPrimaryAssetId(), PrimaryCategoryId);

    // Things a primary derives must NOT themselves be primary, or the tier stops meaning anything.
    const UMythicStatDefinition* Damage = LoadStatDefinition(STAT_DAMAGE_PER_HIT);
    const UMythicStatDefinition* Armor = LoadStatDefinition(STAT_ARMOR);
    if (!TestNotNull(TEXT("DamagePerHit has a canonical StatDefinition"), Damage)
        || !TestNotNull(TEXT("Armor has a canonical StatDefinition"), Armor)) {
        return false;
    }
    TestNotEqual(TEXT("damage per hit is derived, not primary"), Damage->Category.GetPrimaryAssetId(), PrimaryCategoryId);
    TestNotEqual(TEXT("armor is derived, not primary"), Armor->Category.GetPrimaryAssetId(), PrimaryCategoryId);

    const UMythicStatCategoryDefinition* PrimaryCategory = Cast<UMythicStatCategoryDefinition>(
        UAssetManager::Get().GetPrimaryAssetPath(PrimaryCategoryId).TryLoad());
    TestNotNull(TEXT("the primary category is a real asset"), PrimaryCategory);
    if (PrimaryCategory) {
        TestFalse(TEXT("the primary category owns its localized heading"), PrimaryCategory->DisplayName.IsEmpty());
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTooltipMatchesGameplayTest,
    "Mythic.UI.TooltipMatchesGameplay",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTooltipMatchesGameplayTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings || Settings->StatContributions.Contributions.Num() == 0) {
        AddError(TEXT("the primary stat model is not authored"));
        return false;
    }
    const TArray<FMythicStatContribution> &Rows = Settings->StatContributions.Contributions;
    const FMythicStat Power = STAT_POWER;

    const float PowerValue = 42.0f;
    int32 Shown = 0;
    for (const FMythicStatContribution &Row : Rows) {
        if (Row.SourceStat != Power || !FMythicStatContributionRules::IsRowLive(Row)) {
            continue;
        }
        ++Shown;

        const float SheetFraction = FMythicStatContributionRules::ResolveRow(Row, PowerValue);
        const float GameplayFraction = FMythicStatContributionRules::ResolveTarget(
            Rows, Row.TargetAttribute,
            [PowerValue, &Power](const FMythicStat &Attr) -> float {
                return Attr == Power ? PowerValue : 0.0f;
            });
        TestEqual(TEXT("the sheet uses the combat contribution"), SheetFraction, GameplayFraction);

        // And it must be a real number a player can act on, not a silent zero.
        TestTrue(TEXT("a primary at 42 is contributing something"), SheetFraction > 0.0f);

        const UMythicStatDefinition* TargetDefinition = LoadStatDefinition(Row.TargetAttribute);
        TestNotNull(TEXT("every contribution target has a StatDefinition"), TargetDefinition);
        if (TargetDefinition) {
            TestFalse(TEXT("every contribution line uses its localized canonical label"),
                      TargetDefinition->DisplayName.IsEmpty());
        }
    }

    TestTrue(TEXT("Power has contributions to show at all"), Shown > 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatReadingTest,
    "Mythic.UI.Stats.CurrentAndCapacity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatReadingTest::RunTest(const FString &Parameters) {
    FMythicStatLine Line;
    TestTrue(TEXT("a base stat has no trend"), Line.BonusTrend() == EMythicStatTrend::Neutral);

    Line.bPrimaryStatHasBonus = true;
    Line.BonusValue = -2.f;
    Line.ComparisonDirection = EMythicStatComparisonDirection::LowerIsBetter;
    TestTrue(TEXT("a bonus from zero appears once"), Line.IsAllBonus());
    TestTrue(TEXT("a shorter delay is better"), Line.BonusTrend() == EMythicStatTrend::Better);
    Line.ComparisonDirection = EMythicStatComparisonDirection::Neutral;
    TestTrue(TEXT("neutral stats keep their ink"), Line.BonusTrend() == EMythicStatTrend::Neutral);

    Line.PairedStatTag = STAT_MAX_HEALTH.GetTag();
    Line.ComparisonDirection = EMythicStatComparisonDirection::HigherIsBetter;
    Line.PairedComparisonDirection = EMythicStatComparisonDirection::HigherIsBetter;
    Line.bPairedStatHasBonus = true;
    Line.PairedBonusValue = 25.f;
    TestFalse(TEXT("a resource at zero keeps its capacity change"), Line.IsAllBonus());
    TestTrue(TEXT("opposing changes have no shared direction"), Line.BonusTrend() == EMythicStatTrend::Neutral);
    Line.bPrimaryStatHasBonus = false;
    TestTrue(TEXT("a capacity gain stands on its own"), Line.BonusTrend() == EMythicStatTrend::Better);
    Line.PairedBonusValue = -25.f;
    TestTrue(TEXT("a capacity loss is a penalty"), Line.BonusTrend() == EMythicStatTrend::Worse);
    return true;
}
