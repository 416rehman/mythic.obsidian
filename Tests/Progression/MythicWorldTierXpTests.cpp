
#include "Misc/AutomationTest.h"
#include "Player/Proficiency/MythicProficiencyLevels.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldTierXpTest,
    "Mythic.Progression.WorldTierXp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldTierXpTest::RunTest(const FString &Parameters) {

    TestEqual(TEXT("multiplier 1.0 is a no-op"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(100.0f, 1.0f), 100.0f);

    TestEqual(TEXT("1.5x world-tier rate scales up"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(100.0f, 1.5f), 150.0f);
    TestEqual(TEXT("2x world-tier rate doubles"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(80.0f, 2.0f), 160.0f);

    TestEqual(TEXT("0.5x rate halves"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(100.0f, 0.5f), 50.0f);

    TestEqual(TEXT("zero multiplier (uninitialized) does NOT zero XP"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(100.0f, 0.0f), 100.0f);
    TestEqual(TEXT("negative multiplier is treated as 1.0"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(100.0f, -3.0f), 100.0f);

    TestEqual(TEXT("no base XP stays zero"), MythicProficiencyLevels::ApplyWorldTierXpMultiplier(0.0f, 2.0f), 0.0f);

    return true;
}
