#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicDebugPopulation.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDebugPopulationTest, "Mythic.LivingWorld.Debugger.PopulationSampleAndPages",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDebugPopulationTest::RunTest(const FString&) {
    constexpr int32 Tiers = static_cast<int32>(EMythicSignificanceTier::COUNT);
    const auto Kinds = MythicNpcSpawner::GetKinds().KindRelations.GetTags();
    constexpr int32 SampleKinds = 4;
    if (!TestTrue(TEXT("Shipped kinds can fill the sample"), Kinds.Num() >= SampleKinds)) return false;
    constexpr int32 Combinations = Tiers * SampleKinds;
    constexpr int32 Limit = 12;
    constexpr int32 Total = 85;
    constexpr int32 NearCount = 74;
    FMythicPopulationPage Page;
    const auto Collect = [&](bool bReverseInput) {
        TMythicDebugPopulationSample<int32> Sample(Limit, Page);
        for (int32 Step = 0; Step < Total; ++Step) {
            const int32 Index = bReverseInput ? Total - Step - 1 : Step;
            const int32 Bucket = FMath::Clamp(Index - NearCount, 0, Combinations - 1);
            Sample.Add(Index, Index < NearCount ? 1. : 200., Index, Kinds[Bucket / Tiers], Bucket % Tiers, Index == Total - 1);
        }
        TArray<int32> Results;
        Sample.Finish(Results, &Page);
        TestEqual(TEXT("all matches counted before limiting"), Sample.NumMatches(), Total);
        return Results;
    };
    const auto Representative = Collect(false);
    TestEqual(TEXT("sample respects display limit"), Representative.Num(), Limit);
    for (int32 Bucket = 1; Bucket < Combinations; ++Bucket) {
        TestTrue(TEXT("rare kind and tier combinations get a representative"), Representative.Contains(NearCount + Bucket));
    }
    TestTrue(TEXT("the single live agent remains represented"), Representative.Contains(Total - 1));
    TestTrue(TEXT("ties and input order do not change the selected sample"), Collect(true) == Representative);
    TArray<int32> Paged;
    Page.Advance(true);
    while (Page.Order != EMythicPopulationOrder::Representative && Paged.Num() <= Total) {
        const auto Chunk = Collect(true);
        if (!TestTrue(TEXT("each nonempty page is bounded"), !Chunk.IsEmpty() && Chunk.Num() <= Limit)) break;
        TestEqual(TEXT("page starts where preceding one ended"), Page.Before, Paged.Num());
        Paged.Append(Chunk);
        Page.Advance(true);
    }
    TestEqual(TEXT("paging reaches every matching entity"), Paged.Num(), Total);
    for (int32 Index = 0; Index < Paged.Num(); ++Index) {
        TestEqual(TEXT("no skipped or duplicated entity"), Paged[Index], Index);
    }
    Page.Advance(false);
    const auto Last = Collect(false);
    TestEqual(TEXT("reverse browse starts at last entity"), Last.Last(), Total - 1);
    Page.Advance(false);
    const auto Previous = Collect(true);
    TestEqual(TEXT("backward page is contiguous"), Previous.Last() + 1, Last[0]);
    Page.Advance(true);
    TestTrue(TEXT("direction changes return to the same page"), Collect(false) == Last);
    return true;
}
#endif
