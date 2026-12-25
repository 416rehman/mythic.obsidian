
#include "Misc/AutomationTest.h"
#include "World/Farming/MythicFarmingRules.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFarmingTest,
    "Mythic.World.Farming",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFarmingTest::RunTest(const FString &Parameters) {
    using Rules = FMythicFarmingRules;

    {
        TestEqual(TEXT("base 0 → 0"), Rules::ComputeHarvestYield(0, 10, 0.1f, 0.0f), 0);

        TestEqual(TEXT("base 2 lvl 0 → 2"), Rules::ComputeHarvestYield(2, 0, 0.1f, 0.99f), 2);

        TestEqual(TEXT("base 2 lvl 5 bonus .1 → 3 (roll low, snapped)"), Rules::ComputeHarvestYield(2, 5, 0.1f, 0.0f), 3);
        TestEqual(TEXT("base 2 lvl 5 bonus .1 → 3 (roll high)"), Rules::ComputeHarvestYield(2, 5, 0.1f, 1.0f), 3);

        TestEqual(TEXT("2.5 expected, roll 0.4 → 3"), Rules::ComputeHarvestYield(2, 1, 0.25f, 0.4f), 3);
        TestEqual(TEXT("2.5 expected, roll 0.9 → 2"), Rules::ComputeHarvestYield(2, 1, 0.25f, 0.9f), 2);
        TestEqual(TEXT("2.5 expected, roll exactly 0.5 → 2 (strict <)"), Rules::ComputeHarvestYield(2, 1, 0.25f, 0.5f), 2);

        TestEqual(TEXT("negative level clamps → base"), Rules::ComputeHarvestYield(3, -4, 0.1f, 0.0f), 3);

        int32 Prev = Rules::ComputeHarvestYield(4, 0, 0.05f, 0.0f);
        for (int32 Level = 1; Level <= 20; ++Level) {
            const int32 Cur = Rules::ComputeHarvestYield(4, Level, 0.05f, 0.0f);
            TestTrue(TEXT("yield is monotonic non-decreasing in level"), Cur >= Prev);
            Prev = Cur;
        }
        TestTrue(TEXT("high level out-yields base"), Rules::ComputeHarvestYield(4, 20, 0.05f, 0.0f) > Rules::ComputeHarvestYield(4, 0, 0.05f, 0.0f));
    }

    return true;
}
