#include "Stats/MythicStat.h"
#include "Engine/AssetManager.h"
#include "Misc/AutomationTest.h"

#include "GAS/MythicCombatComponent.h"
#include "Stats/MythicStatCategoryDefinition.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicStatRegistry.h"
#include "Stats/MythicStatRules.h"
#include "System/MythicAssetManager.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace {
template <typename AssetType>
void LoadPrimaryAssetsForTest(FPrimaryAssetType Type, TArray<AssetType*>& Out) {
    UAssetManager& AssetManager = UAssetManager::Get();
    TArray<FPrimaryAssetId> Ids;
    AssetManager.GetPrimaryAssetIdList(Type, Ids);
    Ids.Sort([](const FPrimaryAssetId& Left, const FPrimaryAssetId& Right) {
        return Left.ToString() < Right.ToString();
    });
    for (const FPrimaryAssetId& Id : Ids) {
        if (AssetType* Asset = Cast<AssetType>(AssetManager.GetPrimaryAssetPath(Id).TryLoad())) {
            Out.Add(Asset);
        }
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatRosterTest,
                                 "Mythic.UI.StatRoster",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicStatRosterTest::RunTest(const FString& Parameters) {
    TArray<UMythicStatCategoryDefinition*> Categories;
    TArray<UMythicStatDefinition*> Stats;
    LoadPrimaryAssetsForTest(UMythicAssetManager::StatCategoryDefinitionType, Categories);
    LoadPrimaryAssetsForTest(UMythicAssetManager::StatDefinitionType, Stats);

    TestEqual(TEXT("the migrated semantic category roster is exact"), Categories.Num(), 7);

    FMythicStatRegistry Registry;
    TArray<FText> Errors;
    if (!Registry.Build(Categories, Stats, Errors)) {
        for (const FText& Error : Errors) {
            AddError(Error.ToString());
        }
        return false;
    }

    const FGameplayTag ProficiencyCategoryTag =
        FGameplayTag::RequestGameplayTag(TEXT("Stat.Category.Proficiency"));
    const UMythicStatCategoryDefinition* ProficiencyCategory =
        Registry.FindCategory(ProficiencyCategoryTag);
    if (TestNotNull(TEXT("the progression-only proficiency category remains canonical"),
                    ProficiencyCategory)) {
        int32 ProficiencyStatCount = 0;
        TArray<FString> VisibleProficiencyStats;
        for (const UMythicStatDefinition* Stat : Stats) {
            if (!Stat || Stat->Category.GetPrimaryAssetId()
                    != ProficiencyCategory->GetPrimaryAssetId()) {
                continue;
            }
            ++ProficiencyStatCount;
            if (Stat->SheetVisibility != EMythicStatSheetVisibility::Hidden) {
                VisibleProficiencyStats.Add(Stat->DeveloperName.ToString());
            }
        }
        VisibleProficiencyStats.Sort();
        TestEqual(TEXT("all proficiency and overall progression current/capacity definitions are covered"),
                  ProficiencyStatCount, 26);
        if (!VisibleProficiencyStats.IsEmpty()) {
            AddError(FString::Printf(
                TEXT("Proficiency progression definitions must not appear on the character stat sheet: %s"),
                *FString::Join(VisibleProficiencyStats, TEXT(", "))));
        }
    }

    const auto Rules = FMythicStatRules::Get().GetAll();
    if (!TestTrue(TEXT("the real roster is loaded"), Rules.Num() > 50)) {
        return false;
    }

    const FMythicStat Capacities[]{
        STAT_MAX_STAMINA,
        STAT_MAX_SHIELD,
        STAT_MAX_NOURISHMENT,
        STAT_MAX_HYDRATION,
        STAT_MAX_WARMTH,
        STAT_MAX_WETNESS,
        STAT_MAX_HEALTH
    };
    for (const auto &Capacity : Capacities) {
        const auto *Balance = Registry.FindBalance(Capacity);
        if (!TestTrue(TEXT("the balance keeps its tag and cannot roll as gear"),
                      Balance && Balance->IsResourceBalance() && !Balance->bCanBeAffixTarget
                          && Registry.FindStat(Balance->StatTag) == Balance)) return false;
    }
    TestEqual(TEXT("each stat has a rule and each balance has a definition"), Stats.Num(), Rules.Num() + int32(UE_ARRAY_COUNT(Capacities)));
    const auto CheckInternalStat = [&](const FMythicStat& Attribute) {
        const auto* Stat = Registry.FindStat(Attribute);
        if (TestNotNull(*Attribute.GetName(), Stat)) {
            TestTrue(*FString::Printf(TEXT("%s stays off the sheet"), *Attribute.GetName()),
                     Stat->SheetVisibility == EMythicStatSheetVisibility::Hidden);
            TestFalse(*FString::Printf(TEXT("equipment cannot roll %s"), *Attribute.GetName()),
                      Stat->bCanBeAffixTarget);
        }
    };
    CheckInternalStat(STAT_NOURISHMENT_DECAY_RATE);
    CheckInternalStat(STAT_HYDRATION_DECAY_RATE);
    CheckInternalStat(STAT_HEALING);
    CheckInternalStat(STAT_NOURISHMENT_CHANGE);

    for (const auto &Rule : Rules) TestNotNull(Rule.Stat.GetName() + TEXT(" has a definition"), Registry.FindStat(Rule.Stat));

    TestNull(TEXT("an invalid attribute cannot acquire invented semantics"), Registry.FindStat(FMythicStat()));
    return true;
}

#endif
