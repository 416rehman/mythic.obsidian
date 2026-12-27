#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tasks/Task.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/LivingWorld/Simulation/MythicWeatherCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeatherCatalogTest,
    "Mythic.LivingWorld.Weather.SeasonalSelection",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherCatalogTest::RunTest(const FString &Parameters) {
    FMythicWeatherCatalog Catalog;
    if (!TestTrue(TEXT("the shipped weather table loads without a placed sky"), Catalog.Initialize())) {
        return false;
    }
    const auto &Rows = GetDefault<UMythicWorldSimulationSettings>()->WeatherTypes;
    TestEqual(TEXT("each configured asset has its own weather entry"), Catalog.Num(), Rows.Num());
    const int32 Clear = Catalog.FindTag(Environment_Weather_Clear);
    const int32 Rain = Catalog.FindTag(Environment_Weather_Rain);
    const int32 Snow = Catalog.FindTag(Environment_Weather_Snow);
    int32 Cloudy = INDEX_NONE;
    int32 Overcast = INDEX_NONE;
    for (int32 Index = 0; Index < Catalog.Num(); ++Index) {
        const UWeatherType *Asset = Catalog.GetAsset(Index);
        TestEqual(TEXT("asset identity survives compilation"), Catalog.FindAsset(Asset), Index);
        TestTrue(TEXT("sight and hearing come from the asset"), Catalog.GetEntry(Index).Haze == Asset->Haze && Catalog.GetEntry(Index).Drowns == Asset->Drowns);
        if (Asset->Tag == Environment_Weather_Overcast) {
            if (Asset->OnlyAllowTransitionToWeather.IsValid()) {
                Cloudy = Index;
            } else {
                Overcast = Index;
            }
        }
    }
    if (!TestTrue(TEXT("the weather table retains both fronts sharing the overcast tag"),
                  Clear != INDEX_NONE && Rain != INDEX_NONE && Snow != INDEX_NONE && Cloudy != INDEX_NONE && Overcast != INDEX_NONE)) {
        return false;
    }
    TestEqual(TEXT("clouds must thicken before rain"), Catalog.NextToward(Cloudy, Rain), Overcast);
    TestEqual(TEXT("overcast skies permit rain"), Catalog.NextToward(Overcast, Rain), Rain);
    TestEqual(TEXT("the route back to clear skies respects the cloud lock"), Catalog.NextToward(Cloudy, Clear), Overcast);
    TestEqual(TEXT("an invalid target has no route"), Catalog.NextToward(Overcast, INDEX_NONE), INDEX_NONE);

    const int32 Seasons = UMythicClockSettings::SeasonCount;
    const int32 Draws = Catalog.Num() * Catalog.Num() * Seasons;
    const int32 Seed = GetTypeHash(GetDefault<UMythicClockSettings>()->CalendarStart.GetTicks());
    auto Selection = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Catalog, Seasons, Draws, Seed] {
        FRandomStream Stream(Seed);
        TArray<int32> Results;
        Results.Reserve(Seasons * (Catalog.Num() + 1) * Draws);
        for (int32 Season = 0; Season < Seasons; ++Season) {
            for (int32 From = INDEX_NONE; From < Catalog.Num(); ++From) {
                for (int32 Draw = 0; Draw < Draws; ++Draw) {
                    Results.Add(Catalog.Choose(From, static_cast<ESeason>(Season), Stream));
                }
            }
        }
        return Results;
    });
    const auto &Results = Selection.GetResult();
    FRandomStream Replay(Seed);
    int32 Cursor = 0;
    for (int32 Season = 0; Season < Seasons; ++Season) {
        const auto CurrentSeason = static_cast<ESeason>(Season);
        for (int32 From = INDEX_NONE; From < Catalog.Num(); ++From) {
            const UWeatherType *Previous = Catalog.GetAsset(From);
            TBitArray<> Seen(false, Catalog.Num());
            for (int32 Draw = 0; Draw < Draws; ++Draw) {
                const int32 Next = Results[Cursor++];
                if (!Rows.IsValidIndex(Next) || Next != Catalog.Choose(From, CurrentSeason, Replay)) {
                    AddError(TEXT("The seeded weather sequence diverged between simulation and replay."));
                    return false;
                }
                Seen[Next] = true;
            }
            for (int32 To = 0; To < Catalog.Num(); ++To) {
                const bool Eligible = Rows[To].Weight(CurrentSeason) > 0 && (!Previous || Previous->CanTransitionTo(*Catalog.GetAsset(To)));
                TestEqual(TEXT("only eligible fronts appear in each season"), !!Seen[To], Eligible);
            }
            if (From == Overcast) {
                TestEqual(TEXT("snow can follow overcast skies only in autumn and winter"), !!Seen[Snow],
                          CurrentSeason == ESeason::Autumn || CurrentSeason == ESeason::Winter);
            }
        }
    }
    return true;
}

#endif
