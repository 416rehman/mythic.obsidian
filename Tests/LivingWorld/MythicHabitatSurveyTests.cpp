#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Mass/Processors/MythicHabitatProcessor.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHabitatSurvey, "Mythic.LivingWorld.Population.HabitatSurvey",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHabitatSurvey::RunTest(const FString&) {
    struct FOccupancy {
        int32 Homes = 0;
        int32 Members = 0;
        FVector Nearest = FVector::ZeroVector;
    };

    const auto& Catalog = MythicNpcSpawner::GetKinds();
    const auto* Source = UMythicWorldSimulationSettings::Get().TerritorySettings.LoadSynchronous();
    if (!TestTrue(TEXT("The shipped territory and kind catalogue are available"), Source && Catalog.Errors.IsEmpty()
        && !Catalog.Wild.IsEmpty())) return false;
    auto* Settings = DuplicateObject<UMythicTerritoryGridSettings>(Source, GetTransientPackage());
    const auto& Policy = UMythicPopulationSettings::Get();
    TSet<uint32> Layouts;
    const TSet<uint32> Seeds{17u, Source->BiomeWorldSeed, 7907u};
    for (const uint32 Seed : Seeds) {
        Settings->BiomeWorldSeed = Seed;
        auto* Grid = NewObject<UMythicTerritoryGrid>();
        Grid->Initialize(Settings);
        const int32 Width = Grid->GetWidth();
        const int32 Height = Grid->GetHeight();
        TArray<int32> Members;
        Members.SetNumZeroed(Width * Height);
        int32 Homes = 0;
        int32 Total = 0;
        TMap<const FMythicNpcProfile*, FOccupancy> Occupancy;
        if (Seed == Source->BiomeWorldSeed) {
            for (const auto& Biome : Catalog.Wild) {
                for (const auto* Kind : Biome.Value) Occupancy.Add(Kind);
            }
        }
        uint32 Layout = 0;
        const double Start = FPlatformTime::Seconds();
        for (int32 Y = 0; Y < Height; ++Y) {
            for (int32 X = 0; X < Width; ++X) {
                const FMythicCellCoord Cell(X, Y);
                const auto* Kinds = Catalog.Wild.Find(Grid->GetBiomeAtCell(Cell));
                if (!Kinds) continue;
                for (const auto* Kind : *Kinds) {
                    const auto Draw = FMythicHomeDraw::ForCell(*Kind, Cell, Grid->GetBiomeWorldSeed(), 0.f);
                    if (!Draw.bAvailable) continue;
                    ++Homes;
                    Total += Draw.Size;
                    Members[Y * Width + X] += Draw.Size;
                    if (auto* Sample = Occupancy.Find(Kind)) {
                        const FVector Center = Grid->CellToWorld(Cell);
                        if (!Sample->Homes || Center.SizeSquared2D() < Sample->Nearest.SizeSquared2D()) Sample->Nearest = Center;
                        ++Sample->Homes;
                        Sample->Members += Draw.Size;
                    }
                    Layout = HashCombineFast(Layout, HashCombineFast(GetTypeHash(Cell), Kind->KindSeed));
                }
            }
        }
        const double Millis = (FPlatformTime::Seconds() - Start) * 1000.;
        if (!TestTrue(TEXT("The world has viable homes"), Homes > 0 && Total >= Homes)) return false;
        Layouts.Add(Layout);
        for (const auto& Entry : Occupancy) {
            const auto& Sample = Entry.Value;
            const FString Kind = Entry.Key->KindTag.ToString();
            TestTrue(Kind + TEXT(" has a viable home on the shipped terrain grid"), Sample.Members > 0);
            AddInfo(FString::Printf(TEXT("%s homes=%d members=%d nearest XY=(%.0f,%.0f) cm"),
                *Kind, Sample.Homes, Sample.Members, Sample.Nearest.X, Sample.Nearest.Y));
        }

        // The survey measures potential occupants before settlements and deaths remove any.
        for (const float Range : {Policy.MinPreparationDistance, Policy.MaxPreparationDistance}) {
            const int32 Radius = FMath::CeilToInt(Range / Grid->GetCellSize());
            const double RangeSq = FMath::Square(Range / Grid->GetCellSize());
            const int32 Step = FMath::Max(1, Radius / 2);
            TArray<int32> Counts;
            for (int32 Y = 0; Y < Height; Y += Step) {
                for (int32 X = 0; X < Width; X += Step) {
                    int32 Count = 0;
                    for (int32 J = FMath::Max(0, Y - Radius); J <= FMath::Min(Height - 1, Y + Radius); ++J) {
                        for (int32 I = FMath::Max(0, X - Radius); I <= FMath::Min(Width - 1, X + Radius); ++I) {
                            if (FMath::Square(I - X) + FMath::Square(J - Y) <= RangeSq) Count += Members[J * Width + I];
                        }
                    }
                    Counts.Add(Count);
                }
            }
            Counts.Sort();
            AddInfo(FString::Printf(TEXT("Habitat seed=%u homes=%d members=%d full_grid_ms=%.3f range_cm=%.0f sites=%d median=%d p95=%d max=%d"),
                Seed, Homes, Total, Millis, Range, Counts.Num(), Counts[Counts.Num() / 2],
                Counts[95 * (Counts.Num() - 1) / 100], Counts.Last()));
        }
    }
    return TestEqual(TEXT("Different world seeds change the layout"), Layouts.Num(), Seeds.Num());
}
#endif
