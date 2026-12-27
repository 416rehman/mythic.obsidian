
#include "Misc/AutomationTest.h"

#include "GAS/MythicCombatComponent.h"
#include "Player/Proficiency/MythicProficiencyLevels.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicXpScalingTest,
    "Mythic.Progression.XpScaling",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicXpScalingTest::RunTest(const FString &Parameters) {
    const auto Compose = &MythicProficiencyLevels::ComposeXpMultipliers;
    TestEqual(TEXT("nothing applied leaves xp alone"), Compose(0.0f, 0.0f), 1.0f);
    TestEqual(TEXT("the xp bonus stat adds"), Compose(0.25f, 0.0f), 1.25f);
    TestEqual(TEXT("enlighten adds"), Compose(0.0f, 0.5f), 1.5f);
    TestEqual(TEXT("the two stats add together rather than multiplying"), Compose(0.25f, 0.5f), 1.75f);
    TestEqual(TEXT("a negative stat cannot invert xp"), Compose(-5.0f, 0.0f), 0.0f);

    return true;
}
