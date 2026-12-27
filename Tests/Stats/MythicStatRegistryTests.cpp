#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatComponent.h"
#include "Internationalization/StringTableRegistry.h"
#include "NativeGameplayTags.h"
#include "Stats/MythicStatCategoryDefinition.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicStatRegistry.h"
#include "Tests/Combat/MythicTestBody.h"
#include "UI/ViewModels/MythicStatSheetViewModel.h"

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_StatRegistryTestCategory, "Stat.Category.RegistryTest");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_StatRegistryTestCategoryB, "Stat.Category.RegistryTestB");

namespace {
const FName TestStringTableId(TEXT("MythicStatRegistryTests"));

class FScopedStatTestStringTable {
public:
    FScopedStatTestStringTable() {
        FStringTableRegistry::Get().UnregisterStringTable(TestStringTableId);
        FStringTableRegistry::Get().Internal_NewLocTable(TestStringTableId, TEXT("MythicStatRegistryTests"));
    }

    ~FScopedStatTestStringTable() {
        FStringTableRegistry::Get().UnregisterStringTable(TestStringTableId);
    }

    FText Add(const TCHAR* Key, const TCHAR* Source) const {
        FStringTableRegistry::Get().Internal_SetLocTableEntry(TestStringTableId, Key, Source);
        return FText::FromStringTable(TestStringTableId, Key);
    }
};

UMythicStatCategoryDefinition* MakeCategory(const FScopedStatTestStringTable& Texts,
                                            const TCHAR* ObjectName = TEXT("DA_TestStatCategory"),
                                            FGameplayTag CategoryTag = TAG_StatRegistryTestCategory,
                                            int32 SheetOrder = 10) {
    auto* Category = NewObject<UMythicStatCategoryDefinition>();
    Category->DeveloperName = FName(ObjectName);
    Category->DesignerPurpose = TEXT("Focused registry automation fixture.");
    Category->CategoryTag = CategoryTag;
    Category->DisplayName = Texts.Add(ObjectName, TEXT("Registry Test"));
    Category->SheetOrder = SheetOrder;
    return Category;
}

UMythicStatDefinition* MakeStat(const FScopedStatTestStringTable& Texts, const TCHAR* ObjectName,
                                const FMythicStat& StatTag, int32 SheetOrder,
                                UMythicStatCategoryDefinition* Category) {
    auto* Stat = NewObject<UMythicStatDefinition>();
    Stat->DeveloperName = FName(ObjectName);
    Stat->DesignerPurpose = TEXT("Focused registry automation fixture.");
    Stat->StatTag = StatTag;
    Stat->DisplayName = Texts.Add(ObjectName, ObjectName);
    Stat->Category.SetAsset(Category);
    Stat->SheetOrder = SheetOrder;
    Stat->NumberPresentation.Format = EMythicStatFormat::Integer;
    Stat->NumberPresentation.DecimalPlaces = 0;
    return Stat;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatRegistryResolutionTest,
    "Mythic.Stats.Registry.ResolutionAndPairs",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatRegistryResolutionTest::RunTest(const FString& Parameters) {
    FScopedStatTestStringTable Texts;
    UMythicStatCategoryDefinition* Category = MakeCategory(Texts);
    UMythicStatDefinition* Current = MakeStat(
        Texts, TEXT("Current"), STAT_HEALTH, 10, Category);
    UMythicStatDefinition* Capacity = MakeStat(
        Texts, TEXT("Capacity"), STAT_MAX_HEALTH, 20, Category);

    Current->PairRole = EMythicStatPairRole::Current;
    Current->PairedStat.SetAsset(Capacity);
    Capacity->PairRole = EMythicStatPairRole::Capacity;
    Capacity->PairedStat.SetAsset(Current);
    Capacity->SheetVisibility = EMythicStatSheetVisibility::Hidden;

    TArray<UMythicStatCategoryDefinition*> Categories{Category};
    TArray<UMythicStatDefinition*> Stats{Capacity, Current};
    TArray<FText> Errors;
    FMythicStatRegistry Registry;
    const bool bBuilt = Registry.Build(Categories, Stats, Errors);
    for (const FText& Error : Errors) {
        AddError(Error.ToString());
    }
    if (!TestTrue(TEXT("a complete reciprocal semantic closure builds"), bBuilt)) {
        return false;
    }

    TestTrue(TEXT("category resolves by logical tag"), Registry.FindCategory(Category->CategoryTag) == Category);
    TestTrue(TEXT("stat resolves by primary ID"), Registry.FindStat(Current->GetPrimaryAssetId()) == Current);
    TestTrue(TEXT("stat resolves by logical tag"), Registry.FindStat(Current->StatTag) == Current);
    TestTrue(TEXT("the capacity identifies its Mass balance"), Registry.FindBalance(Capacity->StatTag) == Current);
    TestTrue(TEXT("the capacity resolves by its tag"), Registry.FindStat(Capacity->StatTag) == Capacity);

    TArray<const UMythicStatDefinition*> Ordered;
    Registry.GetAllStatDefinitions(Ordered);
    TestTrue(TEXT("sheet order, not input/load order, is canonical"), Ordered[0] == Current);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatRegistryCategoryIndexTest,
    "Mythic.Stats.Registry.CategoryIndex",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatRegistryCategoryIndexTest::RunTest(const FString& Parameters) {
    FScopedStatTestStringTable Texts;
    UMythicStatCategoryDefinition* First = MakeCategory(Texts);
    UMythicStatCategoryDefinition* Second =
        MakeCategory(Texts, TEXT("DA_TestStatCategoryB"), TAG_StatRegistryTestCategoryB, 20);

    UMythicStatDefinition* Shield = MakeStat(
        Texts, TEXT("Shield"), STAT_SHIELD, 20, First);
    UMythicStatDefinition* MaxShield = MakeStat(
        Texts, TEXT("MaxShield"), STAT_MAX_SHIELD, 10, First);
    Shield->PairRole = EMythicStatPairRole::Current;
    Shield->PairedStat.SetAsset(MaxShield);
    MaxShield->PairRole = EMythicStatPairRole::Capacity;
    MaxShield->PairedStat.SetAsset(Shield);
    UMythicStatDefinition* Armor = MakeStat(
        Texts, TEXT("Armor"), STAT_ARMOR, 10, Second);

    TArray<UMythicStatCategoryDefinition*> Categories{First, Second};
    TArray<UMythicStatDefinition*> Stats{Shield, Armor, MaxShield};
    TArray<FText> Errors;
    FMythicStatRegistry Registry;
    if (!TestTrue(TEXT("the two-category closure builds"), Registry.Build(Categories, Stats, Errors))) {
        for (const FText& Error : Errors) {
            AddError(Error.ToString());
        }
        return false;
    }

    const TConstArrayView<const UMythicStatDefinition*> FirstStats =
        Registry.GetStatsInCategory(First->GetPrimaryAssetId());
    const TConstArrayView<const UMythicStatDefinition*> SecondStats =
        Registry.GetStatsInCategory(Second->GetPrimaryAssetId());

    TestEqual(TEXT("the index is category-scoped, not the whole roster"), FirstStats.Num(), 2);
    TestEqual(TEXT("the second category keeps only its own stat"), SecondStats.Num(), 1);
    if (FirstStats.Num() == 2) {
        TestTrue(TEXT("the index preserves sheet order within a category"),
                 FirstStats[0] == MaxShield && FirstStats[1] == Shield);
    }
    if (SecondStats.Num() == 1) {
        TestTrue(TEXT("armor belongs to the second category"), SecondStats[0] == Armor);
    }
    TestEqual(TEXT("an unknown category yields an empty view, never the full roster"),
              Registry.GetStatsInCategory(FPrimaryAssetId()).Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatRegistryRejectsDuplicateStatTest,
    "Mythic.Stats.Registry.RejectsDuplicateStat",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatRegistryRejectsDuplicateStatTest::RunTest(const FString& Parameters) {
    FScopedStatTestStringTable Texts;
    UMythicStatCategoryDefinition* Category = MakeCategory(Texts);
    UMythicStatDefinition* First = MakeStat(
        Texts, TEXT("First"), STAT_MAX_HEALTH, 10, Category);
    UMythicStatDefinition* Duplicate = MakeStat(
        Texts, TEXT("Duplicate"), STAT_MAX_HEALTH, 20, Category);

    TArray<UMythicStatCategoryDefinition*> Categories{Category};
    TArray<UMythicStatDefinition*> Stats{First, Duplicate};
    TArray<FText> Errors;
    FMythicStatRegistry Registry;
    TestFalse(TEXT("two rows for one stat fail together"), Registry.Build(Categories, Stats, Errors));
    TestFalse(TEXT("a failed build never publishes partial lookup state"), Registry.IsBuilt());
    TestTrue(TEXT("the failure is diagnostic"), Errors.ContainsByPredicate([](const FText& Error) {
        return Error.ToString().Contains(TEXT("Duplicate stat tag"));
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatSheetReadsGASAggregatesTest,
    "Mythic.Stats.SheetReadsGASBaseAndFinal",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatSheetReadsGASAggregatesTest::RunTest(const FString& Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld* World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        GameInstance->Shutdown();
        return false;
    }

    AActor* Owner = World->SpawnActor<AActor>();
    UMythicCombatComponent* ASC = FMythicTestBody::Give(*Owner);
    FMythicTestBody::Join(*ASC);

    const FMythicStat MaxHealthAttribute = STAT_MAX_HEALTH;
    const FMythicStat ArmorAttribute = STAT_ARMOR;
    UMythicCombatComponent::SeedHealth(*ASC, 75.0f);
    ASC->SetStatBase(MaxHealthAttribute, 100.0f);
    ASC->SetStatBase(ArmorAttribute, 10.0f);

    FMythicTestBody::ChangeStat(*ASC, ArmorAttribute, 5.0f);
    FMythicTestBody::ChangeStat(*ASC, MaxHealthAttribute, 25.0f);

    FScopedStatTestStringTable Texts;
    UMythicStatCategoryDefinition* Category = MakeCategory(Texts);
    UMythicStatDefinition* Health = MakeStat(
        Texts, TEXT("SheetHealth"), STAT_HEALTH, 10, Category);
    UMythicStatDefinition* MaxHealth = MakeStat(
        Texts, TEXT("SheetMaxHealth"), STAT_MAX_HEALTH, 20, Category);
    UMythicStatDefinition* Armor = MakeStat(
        Texts, TEXT("SheetArmor"), STAT_ARMOR, 30, Category);
    Health->Source = EMythicStatSource::Balance;
    Health->PairRole = EMythicStatPairRole::Current;
    Health->PairedStat.SetAsset(MaxHealth);
    MaxHealth->PairRole = EMythicStatPairRole::Capacity;
    MaxHealth->PairedStat.SetAsset(Health);
    MaxHealth->SheetVisibility = EMythicStatSheetVisibility::Hidden;

    TArray<UMythicStatCategoryDefinition*> Categories{Category};
    TArray<UMythicStatDefinition*> Stats{Health, MaxHealth, Armor};
    TArray<FText> Errors;
    FMythicStatRegistry Registry;
    const bool bBuilt = Registry.Build(Categories, Stats, Errors);
    for (const FText& Error : Errors) {
        AddError(Error.ToString());
    }

    UMythicStatSheetViewModel* ViewModel = NewObject<UMythicStatSheetViewModel>(GetTransientPackage());
    if (TestTrue(TEXT("the focused semantic closure builds"), bBuilt)) {
        ViewModel->InitializeForASCWithRegistry(ASC, Registry);
        TestEqual(TEXT("one authored category is rendered"), ViewModel->Sections.Num(), 1);
        if (ViewModel->Sections.Num() == 1) {
            const TArray<FMythicStatLine>& Lines = ViewModel->Sections[0].Lines;
            TestEqual(TEXT("the hidden capacity is folded into its current row"), Lines.Num(), 2);

            const FMythicStatLine* HealthLine = Lines.FindByPredicate([](const FMythicStatLine& Line) {
                return Line.StatTag == STAT_HEALTH;
            });
            const FMythicStatLine* ArmorLine = Lines.FindByPredicate([](const FMythicStatLine& Line) {
                return Line.StatTag == STAT_ARMOR;
            });
            TestTrue(TEXT("the current/capacity row resolves by canonical stat identity"), HealthLine != nullptr);
            TestTrue(TEXT("the aggregated stat row resolves by canonical stat identity"), ArmorLine != nullptr);
            if (HealthLine) {
                TestEqual(TEXT("the pair reads both live values"),
                          HealthLine->Value.ToString(), FString(TEXT("75 / 125")));
                TestEqual(TEXT("the folded capacity retains its canonical identity"),
                          HealthLine->PairedStatTag, STAT_MAX_HEALTH.GetTag());
                TestEqual(TEXT("the folded capacity base comes from the stat record"),
                          HealthLine->PairedBaseValue, 100.0f);
                TestEqual(TEXT("the folded capacity final includes the live aggregate"),
                          HealthLine->PairedCurrentValue, 125.0f);
                TestEqual(TEXT("the folded capacity exposes its own bonus"),
                          HealthLine->PairedBonusValue, 25.0f);
                TestTrue(TEXT("a capacity-only change marks the visible pair row modified"),
                         HealthLine->bPairedStatHasBonus && HealthLine->bHasBonus);
                TestEqual(TEXT("the compatibility bonus text names the capacity contribution"),
                          HealthLine->BonusText.ToString(), FString(TEXT("Max +25")));
            }
            if (ArmorLine) {
                TestEqual(TEXT("base value comes directly from the ASC"), ArmorLine->BaseValue, 10.0f);
                TestEqual(TEXT("final value includes the live change"), ArmorLine->CurrentValue, 15.0f);
                TestEqual(TEXT("the displayed bonus is final minus base"), ArmorLine->BonusValue, 5.0f);
                TestEqual(TEXT("the live aggregate is formatted from the StatDefinition"),
                          ArmorLine->BonusText.ToString(), FString(TEXT("+5")));
            }
            TestEqual(TEXT("modified rows include capacity and primary aggregates without double counting pairs"),
                      ViewModel->ModifiedStatCount, 2);
        }

        Health->SheetVisibility = EMythicStatSheetVisibility::Hidden;
        ViewModel->InitializeForASCWithRegistry(ASC, Registry);
        TestEqual(TEXT("an explicitly hidden current row cannot be resurrected by a modified capacity"),
                  ViewModel->Sections.Num(), 1);
        if (ViewModel->Sections.Num() == 1) {
            const TArray<FMythicStatLine>& HiddenCurrentLines = ViewModel->Sections[0].Lines;
            TestEqual(TEXT("only the unrelated visible stat remains"), HiddenCurrentLines.Num(), 1);
            if (HiddenCurrentLines.Num() == 1) {
                TestEqual(TEXT("the remaining row is the visible armor stat"),
                          HiddenCurrentLines[0].StatTag, STAT_ARMOR.GetTag());
            }
        }
    }

    ViewModel->Shutdown();
    GameInstance->Shutdown();
    return true;
}

#endif
