
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "World/Hunting/MythicSkinningRules.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSkinningTest,
    "Mythic.Hunting.Skinning",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSkinningTest::RunTest(const FString &Parameters) {
    using Rules = FMythicSkinningRules;

    {
        TestEqual(TEXT("no cap → pays base at low level"), Rules::ComputeSkinXpReward(15.0f, 0, 0), 15.0f);
        TestEqual(TEXT("no cap → pays base at high level"), Rules::ComputeSkinXpReward(15.0f, 999, 0), 15.0f);

        TestEqual(TEXT("below cap → pays base"), Rules::ComputeSkinXpReward(15.0f, 9, 10), 15.0f);
        TestEqual(TEXT("exactly at cap → pays 0"), Rules::ComputeSkinXpReward(15.0f, 10, 10), 0.0f);
        TestEqual(TEXT("above cap → pays 0"), Rules::ComputeSkinXpReward(15.0f, 25, 10), 0.0f);

        TestEqual(TEXT("zero base → 0"), Rules::ComputeSkinXpReward(0.0f, 0, 0), 0.0f);
        TestEqual(TEXT("negative base → 0"), Rules::ComputeSkinXpReward(-5.0f, 0, 0), 0.0f);
    }

    {
        const int32 LevelsPerUnit = 2;
        const int32 UnitsPerTier = 1;

        TestEqual(TEXT("base yield at lvl0 tier1"), Rules::ComputeYieldCount(1, 0, 1, LevelsPerUnit, UnitsPerTier), int64{1});
        TestEqual(TEXT("+level bonus (floored)"), Rules::ComputeYieldCount(1, 2, 1, LevelsPerUnit, UnitsPerTier), int64{2});
        TestEqual(TEXT("fractional level bonus floors"), Rules::ComputeYieldCount(1, 1, 1, LevelsPerUnit, UnitsPerTier), int64{1});
        TestEqual(TEXT("+tier bonus"), Rules::ComputeYieldCount(1, 0, 3, LevelsPerUnit, UnitsPerTier), int64{3});
        TestEqual(TEXT("boss + level stack"), Rules::ComputeYieldCount(1, 4, 5, LevelsPerUnit, UnitsPerTier), int64{7});

        TestEqual(TEXT("tier 0 (unknown) == tier 1"),
                  Rules::ComputeYieldCount(1, 3, 0, LevelsPerUnit, UnitsPerTier), Rules::ComputeYieldCount(1, 3, 1, LevelsPerUnit, UnitsPerTier));

        TestEqual(TEXT("negative base clamps"), Rules::ComputeYieldCount(-5, 0, 1, LevelsPerUnit, UnitsPerTier), int64{0});
        TestEqual(TEXT("negative level clamps"), Rules::ComputeYieldCount(1, -9, 1, LevelsPerUnit, UnitsPerTier), int64{1});

        int64 PrevL = Rules::ComputeYieldCount(1, 0, 2, LevelsPerUnit, UnitsPerTier);
        for (int32 L = 0; L <= 40; ++L) {
            const int64 Cur = Rules::ComputeYieldCount(1, L, 2, LevelsPerUnit, UnitsPerTier);
            TestTrue(*FString::Printf(TEXT("yield non-decreasing @lvl %d"), L), Cur >= PrevL);
            PrevL = Cur;
        }
        int64 PrevT = Rules::ComputeYieldCount(1, 5, 1, LevelsPerUnit, UnitsPerTier);
        for (int32 T = 1; T <= 5; ++T) {
            const int64 Cur = Rules::ComputeYieldCount(1, 5, T, LevelsPerUnit, UnitsPerTier);
            TestTrue(*FString::Printf(TEXT("yield non-decreasing @tier %d"), T), Cur >= PrevT);
            PrevT = Cur;
        }
        TestEqual(TEXT("Zero omits both bonuses"), Rules::ComputeYieldCount(7, 10, 5, 0, 0), int64{7});
        TestTrue(TEXT("A large row preserves the bonuses"), Rules::ComputeYieldCount(MAX_int32, 10, 5, 1, 1) > MAX_int32);
    }

    {
        FMythicSkinningProgress Pending;
        Pending.HuntingLevel = 10;
        Pending.Quality = EMythicYieldQuality::Fine;
        const int64 Units = Rules::ComputeYieldCount(80, Pending.HuntingLevel, 3, 2, 1);
        TestEqual(TEXT("The first stack fits the item"), Pending.TakeStack(Units, 50), 50);
        TestEqual(TEXT("No second row until this one is empty"), Pending.Row, 0);
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        FObjectAndNameAsStringProxyArchive Save(Writer, false);
        Save.ArIsSaveGame = true;
        FMythicSkinningProgress::StaticStruct()->SerializeItem(Save, &Pending, nullptr);
        FMemoryReader Reader(Bytes);
        FObjectAndNameAsStringProxyArchive Load(Reader, false);
        Load.ArIsSaveGame = true;
        FMythicSkinningProgress Restored;
        FMythicSkinningProgress::StaticStruct()->SerializeItem(Load, &Restored, nullptr);
        TestTrue(TEXT("Resuming keeps the original hunter's grade and level"),
            !Save.IsError() && !Load.IsError() && Restored.Quality == Pending.Quality && Restored.HuntingLevel == Pending.HuntingLevel);
        TestEqual(TEXT("A second batch takes only the balance"), Restored.TakeStack(Units, 50), 37);
        TestEqual(TEXT("A complete row advances once"), Restored.Row, 1);
        TestEqual(TEXT("The next material has its own quantity"), Restored.TakeStack(3, 12), 3);
    }

    {
        {
            FRandomStream R(1);
            TestEqual(TEXT("0 available → empty"), Rules::RollYield(0, 3, R).Num(), 0);
            TestEqual(TEXT("0 count → empty"), Rules::RollYield(5, 0, R).Num(), 0);
            TestEqual(TEXT("negative count → empty"), Rules::RollYield(5, -2, R).Num(), 0);
        }

        {
            FRandomStream R(7);
            const TArray<int32> Picks = Rules::RollYield(4, 10, R);
            TestEqual(TEXT("count clamps to available"), Picks.Num(), 4);
        }

        {
            FRandomStream R(42);
            const int32 N = 8;
            const TArray<int32> Picks = Rules::RollYield(N, 5, R);
            TestEqual(TEXT("partial draw size"), Picks.Num(), 5);
            TSet<int32> Seen;
            for (const int32 Idx : Picks) {
                TestTrue(TEXT("index in range"), Idx >= 0 && Idx < N);
                TestFalse(TEXT("index is unique"), Seen.Contains(Idx));
                Seen.Add(Idx);
            }
        }

        {
            FRandomStream A(12345);
            FRandomStream B(12345);
            const TArray<int32> PA = Rules::RollYield(10, 6, A);
            const TArray<int32> PB = Rules::RollYield(10, 6, B);
            TestTrue(TEXT("same seed → identical roll"), PA == PB);
        }

        {
            FRandomStream R(99);
            const int32 N = 6;
            const TArray<int32> Full = Rules::RollYield(N, N, R);
            TestEqual(TEXT("full draw size == N"), Full.Num(), N);
            TSet<int32> Seen(Full);
            TestEqual(TEXT("full draw is a permutation (all unique)"), Seen.Num(), N);
            for (int32 i = 0; i < N; ++i) {
                TestTrue(*FString::Printf(TEXT("permutation contains %d"), i), Seen.Contains(i));
            }
        }
    }

    return true;
}
