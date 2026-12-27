
#include "Misc/AutomationTest.h"

#include "GAS/MythicCombatComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatRules.h"
#include "Stats/MythicTags_Stats.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMovementSpeedAttributeTest,
    "Mythic.Combat.MovementSpeedAttribute",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMovementSpeedAttributeTest::RunTest(const FString &Parameters) {
    const auto *Rule = FMythicStatRules::Get().Find(STAT_MOVEMENT_SPEED_MULTIPLIER);
    if (!TestNotNull(TEXT("the speed multiplier is a stat"), Rule)) {
        return false;
    }
    TestEqual(TEXT("defaults to 1.0, which the sheet reads as 100%"), Rule->Default, 1.0f);
    TestFalse(TEXT("no second speed stat exists for sprinting"), FMythicStat::Find(TEXT("BonusSprintSpeed")).IsValid());

    const auto Clamped = [Rule](float Value) { return Rule->Limit(Value, MAX_flt); };
    TestEqual(TEXT("a buff passes through untouched"), Clamped(1.5f), 1.5f);
    TestEqual(TEXT("a heavy slow passes through untouched"), Clamped(0.25f), 0.25f);
    TestEqual(TEXT("a deep slow retains its own magnitude"), Clamped(.025f), .025f);
    TestEqual(TEXT("a complete stop remains zero"), Clamped(0.f), 0.f);
    TestEqual(TEXT("an over-stacked slow cannot invert movement"), Clamped(-2.0f), 0.f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSpeedCompositionTest,
    "Mythic.Combat.SpeedComposition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpeedCompositionTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!TestNotNull(TEXT("combat settings resolve"), Settings)) {
        return false;
    }

    const float Sprint = Settings->SprintSpeedMultiplier;

    TestTrue(TEXT("sprinting is authored as faster than walking"), Sprint > 1.0f);

    TestEqual(TEXT("an unmodified character walks at base speed"),
              MythicCombat::ComposeSpeedScale(1.0f, 1.0f, false), 1.0f);
    TestEqual(TEXT("sprinting pays the authored multiplier with no gear at all"),
              MythicCombat::ComposeSpeedScale(1.0f, 1.0f, true), Sprint);
    TestEqual(TEXT("the speed attribute scales the sprint as well as the walk"),
              MythicCombat::ComposeSpeedScale(2.0f, 1.0f, true), 2.0f * Sprint);
    TestEqual(TEXT("situational scales compose multiplicatively"),
              MythicCombat::ComposeSpeedScale(1.2f, 0.5f, false), 0.6f);
    TestEqual(TEXT("a partial slow scales the current stride"), MythicCombat::ComposeSpeedScale(.05f, .25f, false), .0125f);
    TestEqual(TEXT("a complete stop stays still"),
              MythicCombat::ComposeSpeedScale(0.0f, 0.0f, false), 0.f);
    TestEqual(TEXT("no stack of penalties inverts movement"),
              MythicCombat::ComposeSpeedScale(-3.0f, 2.0f, true), 0.f);

    return true;
}
