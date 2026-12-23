#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Curves/SimpleCurve.h"
#include "Engine/GameInstance.h"
#include "GameModes/GameState/MythicWorldTier.h"
#include "Misc/DataValidation.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldTierCurvesTest, "Mythic.World.Tier.ReadsTable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldTierCurvesTest::RunTest(const FString &) {
    auto *Table = NewObject<UCurveTable>();
    const auto AddRow = [Table](FName Name, float First, float Second) {
        auto &Curve = Table->AddSimpleCurve(Name);
        Curve.AddKey(1.f, First);
        Curve.AddKey(2.f, Second);
        FCurveTableRowHandle Row;
        Row.CurveTable = Table;
        Row.RowName = Name;
        return Row;
    };
    FMythicWorldTierCurves Curves;
    const auto Untouched = Curves.At(2);
    TestTrue(TEXT("an empty table leaves the game unchanged"), Untouched.EnemyHealth == 1.f && Untouched.EnemyDamage == 1.f
        && Untouched.Experience == 1.f && Untouched.Gold == 1.f && Untouched.LegendaryDrops == 1.f && Untouched.MythicDrops == 1.f
        && Untouched.ItemLevel == 1);

    Curves.EnemyHealth = AddRow(TEXT("Health"), 1.f, 2.5f);
    Curves.MythicDrops = AddRow(TEXT("Mythic"), 0.f, 1.f);
    Curves.ItemLevel = AddRow(TEXT("Level"), 1.f, 14.6f);
    TestEqual(TEXT("health comes from the current tier's column"), Curves.At(2).EnemyHealth, 2.5f);
    TestEqual(TEXT("a rate of zero stops those drops"), Curves.At(1).MythicDrops, 0.f);
    TestEqual(TEXT("item level is a whole number"), Curves.At(2).ItemLevel, 15);

    FDataValidationContext Good;
    TestTrue(TEXT("a complete table passes Validate Assets"), Curves.Validate(Good, 2) && Good.GetNumErrors() == 0);
    Curves.Gold.CurveTable = Table;
    Curves.Gold.RowName = TEXT("Misspelled");
    Curves.EnemyDamage = AddRow(TEXT("Damage"), 1.f, 0.f);
    FDataValidationContext Bad;
    TestFalse(TEXT("mistakes fail Validate Assets"), Curves.Validate(Bad, 2));
    TArray<FText> Warnings, Errors;
    Bad.SplitIssues(Warnings, Errors);
    if (!TestEqual(TEXT("each mistake gets its own error"), Errors.Num(), 2)) return false;
    TestTrue(TEXT("the error names the bad value's rate and tier"), Errors[0].ToString().Contains(TEXT("Enemy Damage"))
        && Errors[0].ToString().Contains(TEXT("world tier 2")));
    return TestTrue(TEXT("the error names the missing row"), Errors[1].ToString().Contains(TEXT("Misspelled")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldTierRatesTest, "Mythic.World.Tier.Advance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldTierRatesTest::RunTest(const FString &) {
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { Game->Shutdown(); };
    auto *State = MythicSessionFixture::Install(Game->GetWorld());
    if (!TestNotNull(TEXT("the shipped game state spawns"), State)) return false;
    const auto First = State->GetWorldTierRates();
    TestTrue(TEXT("the shipped game starts at normal strength"), State->WorldTier == 1 && First.EnemyHealth == 1.f && First.EnemyDamage == 1.f);
    for (int32 Tier = 2; Tier <= State->MaxWorldTier; ++Tier) {
        const auto Before = State->GetWorldTierRates();
        State->AdvanceWorldTier();
        const auto &After = State->GetWorldTierRates();
        TestTrue(FString::Printf(TEXT("tier %d makes enemies tougher and deadlier"), Tier), State->WorldTier == Tier
            && After.EnemyHealth > Before.EnemyHealth && After.EnemyDamage > Before.EnemyDamage);
    }
    const auto Top = State->GetWorldTierRates();
    State->AdvanceWorldTier();
    return TestTrue(TEXT("the last tier is the end of the ladder"), State->WorldTier == State->MaxWorldTier
        && State->HighestWorldTier == State->MaxWorldTier && State->GetWorldTierRates().EnemyHealth == Top.EnemyHealth);
}
#endif
