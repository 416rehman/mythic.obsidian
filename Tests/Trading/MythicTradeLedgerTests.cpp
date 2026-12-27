
#include "Misc/AutomationTest.h"
#include "World/Trading/MythicTradeLedger.h"

namespace {
    FMythicTradeLedgerEntry MakeEntry(int32 SettlementId, float FoodPrice) {
        FMythicTradeLedgerEntry E;
        E.SettlementId = SettlementId;
        E.GoverningFactionIndex = static_cast<uint8>(SettlementId % 4);
        E.Prices.Food = FoodPrice;
        return E;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTradingLedgerMathTest,
    "Mythic.Trading.Ledger.Math",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTradingLedgerMathTest::RunTest(const FString &Parameters) {
    using namespace MythicTradeLedger;

    TestEqual(TEXT("Differential is To - From"), PriceDifferential(1.0f, 1.6f), 0.6f);
    TestEqual(TEXT("Inverted market is negative"), PriceDifferential(1.6f, 1.0f), -0.6f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTradingLedgerArbitrageTest,
    "Mythic.Trading.Ledger.Arbitrage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTradingLedgerArbitrageTest::RunTest(const FString &Parameters) {
    using namespace MythicTradeLedger;

    TArray<FMythicTradeLedgerEntry> Entries;
    Entries.Add(MakeEntry(1, 1.0f));
    Entries.Add(MakeEntry(2, 1.8f));
    Entries.Add(MakeEntry(3, 0.6f));

    int32 FromIdx = INDEX_NONE, ToIdx = INDEX_NONE;
    float Diff = 0.0f;
    TestTrue(TEXT("Arbitrage found"), FindBestArbitrage(Entries, EMythicResourceType::Food, FromIdx, ToIdx, Diff));
    TestEqual(TEXT("Buys at the cheapest market"), Entries[FromIdx].SettlementId, 3);
    TestEqual(TEXT("Sells at the dearest market"), Entries[ToIdx].SettlementId, 2);
    TestTrue(TEXT("Differential = dearest - cheapest"), FMath::IsNearlyEqual(Diff, 1.2f, 1e-4f));

    TArray<FMythicTradeLedgerEntry> Flat;
    Flat.Add(MakeEntry(1, 1.0f));
    Flat.Add(MakeEntry(2, 1.0f));
    TestFalse(TEXT("Flat market → none"), FindBestArbitrage(Flat, EMythicResourceType::Food, FromIdx, ToIdx, Diff));
    TArray<FMythicTradeLedgerEntry> Single;
    Single.Add(MakeEntry(1, 1.0f));
    TestFalse(TEXT("One market → none"), FindBestArbitrage(Single, EMythicResourceType::Food, FromIdx, ToIdx, Diff));

    TArray<FMythicTradeLedgerEntry> WithInvalid;
    WithInvalid.Add(MakeEntry(INDEX_NONE, 99.0f));
    WithInvalid.Add(MakeEntry(1, 1.0f));
    WithInvalid.Add(MakeEntry(2, 1.5f));
    TestTrue(TEXT("Invalid entries skipped"), FindBestArbitrage(WithInvalid, EMythicResourceType::Food, FromIdx, ToIdx, Diff));
    TestEqual(TEXT("Cheapest skips invalid"), WithInvalid[FromIdx].SettlementId, 1);

    return true;
}
