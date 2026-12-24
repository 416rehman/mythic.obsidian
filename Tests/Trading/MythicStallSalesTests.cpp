#include "Misc/AutomationTest.h"
#include "World/Trading/MythicStallSales.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTradingStallSaleChanceTest,
    "Mythic.Trading.Stall.SaleChance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTradingStallSaleChanceTest::RunTest(const FString &Parameters) {
    using MythicStallSales::ComputeSaleChance;
    constexpr float Base = 0.25f;
    constexpr float Ceiling = 2.f;

    TestEqual(TEXT("goods at their worth sell at the base chance"), ComputeSaleChance(1.f, Base, Ceiling), Base);
    TestEqual(TEXT("half price sells half as often again"), ComputeSaleChance(0.5f, Base, Ceiling), 1.5f * Base);
    TestTrue(TEXT("a bargain sells at most twice as often"), ComputeSaleChance(0.01f, Base, 1.5f) <= 2.f * Base);
    TestEqual(TEXT("the chance never passes one"), ComputeSaleChance(0.5f, 0.9f, Ceiling), 1.f);
    TestTrue(TEXT("a lower price sells more often"), ComputeSaleChance(0.8f, Base, Ceiling) > ComputeSaleChance(1.2f, Base, Ceiling));
    TestEqual(TEXT("nobody buys at the ceiling"), ComputeSaleChance(2.f, Base, Ceiling), 0.f);
    TestEqual(TEXT("nobody buys above the ceiling"), ComputeSaleChance(3.f, Base, Ceiling), 0.f);
    TestEqual(TEXT("goods without a price do not sell"), ComputeSaleChance(0.f, Base, Ceiling), 0.f);
    TestEqual(TEXT("a chance of zero sells nothing"), ComputeSaleChance(1.f, 0.f, Ceiling), 0.f);
    return true;
}
