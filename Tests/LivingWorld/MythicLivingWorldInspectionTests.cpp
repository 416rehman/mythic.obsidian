#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldInspection.h"
#include "MassCommonFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldInspectionTest, "Mythic.LivingWorld.Debugger.FilterAndPage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldInspectionTest::RunTest(const FString& Parameters) {
    using ETier = EMythicSignificanceTier;
    FMythicWorldMarkerFilter Filter;
    TestTrue(TEXT("the initial marker filter includes active wildlife"), Filter.Matches(true, ETier::Tier1_Reactive, 0., true));
    TestTrue(TEXT("the initial marker filter includes active humanoids"), Filter.Matches(false, ETier::Tier1_Reactive, 0., true));
    TestTrue(TEXT("the initial marker filter includes ambient records"), Filter.Matches(true, ETier::Tier0_Ambient, 0., false));
    TestFalse(TEXT("the marker range applies to either kind"), Filter.Matches(false, ETier::Tier1_Reactive, FMath::Square(2501.), true));

    Filter.Kind = FMythicWorldMarkerFilter::EKind::Creature;
    Filter.CycleTier();
    Filter.CycleTier();
    Filter.Species = 2;
    TestTrue(TEXT("creature and reactive filters compose"), Filter.Matches(true, ETier::Tier1_Reactive, 0., false));
    TestFalse(TEXT("the same tier can be filtered out by kind"), Filter.Matches(false, ETier::Tier1_Reactive, 0., false));
    TestTrue(TEXT("specific species can match"), Filter.MatchesProfile(NAME_None, 2, {}));
    TestFalse(TEXT("a different species is excluded"), Filter.MatchesProfile(NAME_None, 1, {}));
    Filter.Faction.Index = 3;
    Filter.CycleBody();
    const FString SpeciesFilterText = Filter.DescribeEntityFilters(TEXT("Goat"), TEXT("Alder Watch"));
    TestTrue(TEXT("the visible filter strip identifies every part of a combined query"),
        SpeciesFilterText.Contains(TEXT("creatures")) && SpeciesFilterText.Contains(TEXT("T1")) && SpeciesFilterText.Contains(TEXT("live agent"))
        && SpeciesFilterText.Contains(Filter.GetRangeLabel()) && SpeciesFilterText.Contains(TEXT("species Goat")) && SpeciesFilterText.Contains(TEXT("Alder Watch (#3)")));
    Filter.Species = INDEX_NONE;
    Filter.Role = FName(TEXT("NPC.Role.Guard"));
    TestTrue(TEXT("an unknown display label falls back to the role and faction ID"),
        Filter.DescribeEntityFilters({}, {}).Contains(TEXT("role NPC.Role.Guard | faction #3")));
    TestTrue(TEXT("the initial profile and faction states are explicit"),
        FMythicWorldMarkerFilter().DescribeEntityFilters({}, {}).Contains(TEXT("all profiles | all factions")));

    FString Text;
    for (int32 Index = 0; Index < 800; ++Index) {
        Text += FString::Printf(TEXT("Detail %02d\n"), Index);
    }
    int32 Index = 0, Count = 0;
    FString ReadBack = MythicLivingWorldInspection::TextBlock(Text, Index, Count);
    TestTrue(TEXT("large snapshots are split into multiple bounded transfers"), Count > 1 && ReadBack.Len() <= MythicLivingWorldInspection::PanelTextBudget);
    for (Index = 1; Index < Count; ++Index) {
        const FString Block = MythicLivingWorldInspection::TextBlock(Text, Index, Count);
        TestTrue(TEXT("each transfer fits the same budget"), Block.Len() <= MythicLivingWorldInspection::PanelTextBudget);
        ReadBack += Block;
    }
    TestEqual(TEXT("every row can be reached"), ReadBack, Text);
    Index = 25;
    const FString LastBlock = MythicLivingWorldInspection::TextBlock(Text, Index, Count);
    TestEqual(TEXT("shrinking data clamps to an available block"), Index, Count - 1);
    TestTrue(TEXT("last block contains the final row"), LastBlock.Contains(TEXT("Detail 799")));

    Index = 0;
    const FString Title = TEXT("LivingWorld | Inspect | Spawn and tier");
    const FString Body = MythicLivingWorldInspection::TextBlock(Text, Index, Count, MythicLivingWorldInspection::PanelTextBudget - Title.Len());
    TestTrue(TEXT("a persistent title and its body share the transfer budget"), Title.Len() + Body.Len() <= MythicLivingWorldInspection::PanelTextBudget);
    const auto Small = MythicLivingWorldInspection::LayoutPanel(80.f, 10.f, 2);
    TestTrue(TEXT("a wrapped title has padding above it and space before content"), Small.Padding > 0.f && Small.BodyTop > Small.Padding + 20.f);
    TestTrue(TEXT("a short viewport keeps independently padded footer and body rows"),
        Small.BodyRows > 0 && Small.FooterHeight > 10.f && Small.BodyTop + Small.BodyRows * 10.f + Small.FooterHeight <= 80.f);
    TestTrue(TEXT("a tall viewport exposes more rows"), MythicLivingWorldInspection::LayoutPanel(1000.f, 10.f, 2).BodyRows > Small.BodyRows);
    TestEqual(TEXT("a clipped canvas cannot overlap the title, body and controls"), MythicLivingWorldInspection::LayoutPanel(30.f, 16.f, 1).BodyRows, 0);
    TArray<FString> Rows;
    MythicLivingWorldInspection::WrapPanelText(TEXT("{red}alpha beta"), 5.f, [](TCHAR) { return 1.f; }, Rows);
    TestEqual(TEXT("a narrow panel wraps at word boundaries"), Rows.Num(), 2);
    TestTrue(TEXT("wrapped words retain their color"), Rows.Contains(TEXT("{red}beta")));
    MythicLivingWorldInspection::WrapPanelText(TEXT("{red}alpha beta"), 20.f, [](TCHAR) { return 1.f; }, Rows);
    TestEqual(TEXT("resizing a panel lays the same text out again"), Rows.Num(), 1);
    MythicLivingWorldInspection::WrapPanelText(TEXT("{cyan}Population\n{white}1 resident\n\n{cyan}World activity"), 40.f, [](TCHAR) { return 1.f; }, Rows);
    TestTrue(TEXT("section spacing survives wrapping"), Rows.Num() == 4 && Rows[2].IsEmpty() && Rows[3].Contains(TEXT("World activity")));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldTierHistoryTest, "Mythic.LivingWorld.Debugger.ObservedTierHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldTierHistoryTest::RunTest(const FString&) {
    using ETier = EMythicSignificanceTier;
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    FMythicDebugTierHistory History;
    FMythicSignificanceFragment Status;
    Status.Tier = ETier::Tier0_Ambient;
    Status.Score = .18f;
    History.Observe(Id, &Status, 10.0, 100000.0, true);
    History.Observe(Id, &Status, 11.0, 90000.0, true);
    TestEqual(TEXT("repeated reads keep the original observation"), History.Samples.Num(), 1);
    TestEqual(TEXT("sample holds observer distance at that tier change"), History.Samples.Last().DistanceCm, 100000.0);

    Status.Tier = ETier::Tier1_Reactive;
    History.Observe(Id, &Status, 12.0, 10000.0, false);
    TestEqual(TEXT("new tier on the agent is retained"), History.Samples.Num(), 2);
    TestFalse(TEXT("the new observation uses the agent position"), History.Samples.Last().bApproximate);
    History.Observe(Id, nullptr, 13.0, 0.0, true);
    TestEqual(TEXT("a missing Mass record never fabricates an ambient transition"), History.Samples.Num(), 2);
    for (int32 Index = 0; Index < FMythicDebugTierHistory::Capacity; ++Index) {
        Status.Tier = Status.Tier == ETier::Tier1_Reactive ? ETier::Tier0_Ambient : ETier::Tier1_Reactive;
        History.Observe(Id, &Status, 20.0 + Index, 250000.0, true);
    }
    TestEqual(TEXT("history is bounded"), History.Samples.Num(), FMythicDebugTierHistory::Capacity);
    TestEqual(TEXT("the oldest tier samples retire first"), History.Samples[0].WorldTime, 20.0);
    History.Observe(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid()), nullptr, 30.0, 0.0, false);
    TestTrue(TEXT("selecting a different identity clears the previous history"), History.Samples.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldOverlayRangeTest, "Mythic.LivingWorld.Debugger.OverlayGeometryFilters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldOverlayRangeTest::RunTest(const FString&) {
    FMythicWorldMarkerFilter Filter;
    const FVector Crossing[] = {{-8000., 0., -9000.}, {8000., 0., -9000.}};
    const FVector Near[] = {{150., 0., 9000.}, {200., 0., 9000.}};
    const FVector Far[] = {{5100., 0., 0.}, {5500., 900., 0.}};
    const FVector InnerBoundary[] = {{2500., 0., 8000.}, {2500., 0., 8000.}};
    TestTrue(TEXT("a border can cross the selected radius with both ends outside"), Filter.MatchesPath(FVector::ZeroVector, Crossing));
    TestFalse(TEXT("empty paths do not match"), Filter.MatchesPath(FVector::ZeroVector, {}));
    Filter.CycleRange();
    Filter.ToggleDistanceBand();
    TestTrue(TEXT("a border can cross the selected outer band"), Filter.MatchesPath(FVector::ZeroVector, Crossing));
    TestFalse(TEXT("a border entirely in the inner region is hidden"), Filter.MatchesPath(FVector::ZeroVector, Near));
    TestFalse(TEXT("a border entirely beyond the outer radius is hidden"), Filter.MatchesPath(FVector::ZeroVector, Far));
    TestFalse(TEXT("touching the excluded inner boundary does not enter the band"), Filter.MatchesPath(FVector::ZeroVector, InnerBoundary));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldRangeTest, "Mythic.LivingWorld.Debugger.DistanceAndTierFilters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldRangeTest::RunTest(const FString& Parameters) {
    FMythicWorldMarkerFilter Filter;
    const int32 MarkerBudget = Filter.GetBudget();
    double PreviousRadius = 0.;
    for (double Radius : {2500., 5000., 10000., 20000., 50000., 100000., 200000., 500000., 1000000.}) {
        TestTrue(TEXT("radius includes origin and outer edge"), Filter.MatchesDistance(0.) && Filter.MatchesDistance(FMath::Square(Radius)));
        TestFalse(TEXT("radius excludes a farther subject"), Filter.MatchesDistance(FMath::Square(Radius + 1.)));
        Filter.ToggleDistanceBand();
        TestEqual(TEXT("band excludes the preceding radius except at the origin of the first band"),
            Filter.MatchesDistance(FMath::Square(PreviousRadius)), PreviousRadius == 0.);
        TestTrue(TEXT("band includes subjects between its bounds"), Filter.MatchesDistance(FMath::Square(PreviousRadius + 1.)));
        TestTrue(TEXT("band includes its outer edge"), Filter.MatchesDistance(FMath::Square(Radius)));
        PreviousRadius = Radius;
        Filter.ToggleDistanceBand();
        Filter.CycleRange();
    }
    TestTrue(TEXT("world range admits distant and local subjects"), Filter.MatchesDistance(FMath::Square(1.e10)) && Filter.MatchesDistance(0.));
    Filter.ToggleDistanceBand();
    TestFalse(TEXT("outermost band excludes ten kilometers"), Filter.MatchesDistance(FMath::Square(1000000.)));
    TestTrue(TEXT("outermost band has no upper cutoff"), Filter.MatchesDistance(FMath::Square(1.e10)));
    Filter.CycleRange();
    Filter.ToggleDistanceBand();
    TestEqual(TEXT("range wraps back to 25 meters"), Filter.GetRange(0.), 2500.);
    TestEqual(TEXT("changing range does not grow the marker budget"), Filter.GetBudget(), MarkerBudget);

    UMythicTerritoryGrid* Grid = NewObject<UMythicTerritoryGrid>();
    Grid->Initialize(GetDefault<UMythicTerritoryGridSettings>());
    FMythicIdentityFragment Identity;
    Identity.Cell = FMythicCellCoord(8, 9);
    Identity.bHasSpawnOverride = true;
    Identity.SpawnOverridePos = Grid->CellToWorld(Identity.Cell) + FVector(10., 15., 30.);
    bool bExact = false;
    TestEqual(TEXT("an anchor in the current cell supplies a precise location"),
        Identity.GetSimulatedPosition(*Grid, nullptr, &bExact), Identity.SpawnOverridePos);
    TestTrue(TEXT("the anchor is precise"), bExact);
    Identity.Cell = FMythicCellCoord(14, 9);
    TestEqual(TEXT("after movement distance follows the simulated cell"),
        Identity.GetSimulatedPosition(*Grid, nullptr, &bExact), Grid->CellToWorld(Identity.Cell));
    TestFalse(TEXT("a cell center is an estimate"), bExact);
    FTransformFragment Agent;
    const FVector Location = Grid->CellToWorld(Identity.Cell) + FVector::ForwardVector * Grid->GetCellSize();
    Agent.GetMutableTransform().SetLocation(Location);
    TestEqual(TEXT("the live transform takes precedence"), Identity.GetSimulatedPosition(*Grid, &Agent, &bExact), Location);
    TestTrue(TEXT("the live position is precise"), bExact);

    using ETier = EMythicSignificanceTier;
    constexpr ETier Tiers[] = {ETier::Tier0_Ambient, ETier::Tier1_Reactive};
    for (ETier Selected : Tiers) {
        Filter.CycleTier();
        for (ETier Candidate : Tiers) {
            TestEqual(TEXT("cycle selects exactly the corresponding server tier"), Filter.MatchesTier(Candidate), Selected == Candidate);
        }
        Filter.CycleBody();
        TestTrue(TEXT("active filter accepts the selected tier when its actor is live"), Filter.Matches(false, Selected, 0., true));
        TestFalse(TEXT("active filter rejects the same tier with no active actor"), Filter.Matches(false, Selected, 0., false));
        Filter.CycleBody();
        TestTrue(TEXT("no-active-body filter accepts simulation-only subjects of that tier"), Filter.Matches(true, Selected, 0., false));
        TestFalse(TEXT("no-active-body filter excludes active subjects of that tier"), Filter.Matches(true, Selected, 0., true));
        Filter.CycleBody();
    }
    Filter.CycleTier();
    for (ETier Candidate : Tiers) {
        TestTrue(TEXT("tier and body cycles wrap independently to all"), Filter.Matches(true, Candidate, 0., false) && Filter.Matches(false, Candidate, 0., true));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReticleMarkerTest, "Mythic.LivingWorld.Debugger.ReticleMarkers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicReticleMarkerTest::RunTest(const FString&) {
    TArray<FMythicDebugPickMarker> Markers;
    auto Add = [&](FVector Position) {
        auto& Marker = Markers.AddDefaulted_GetRef();
        Marker.Position = Position;
        return Markers.Num() - 1;
    };
    const auto Aim = [&](double MaxDepth = 1000000.0) {
        return MythicLivingWorldInspection::FindAimedMarker(FVector::ZeroVector, FVector::ForwardVector, Markers, MaxDepth);
    };
    Add({-100, 0, 0});
    Add({500000, 0, 16000});
    TestEqual(TEXT("behind the camera and above the reticle are rejected"), Aim(), INDEX_NONE);
    const int32 Distant = Add({500000, 300, 400});
    Add({200, 3, 0});
    TestEqual(TEXT("closest screen alignment wins even at five kilometers"), Aim(), Distant);
    const int32 Close = Add({300, 0, 0});
    Add({600, 0, 0});
    TestEqual(TEXT("overlapping point markers break ties by depth"), Aim(), Close);
    TestEqual(TEXT("an intervening foreground hit limits candidates"), Aim(120), INDEX_NONE);

    Markers.Reset();
    const int32 Edge = Add({500000, 40000, 0});
    Markers[Edge].Path.Add({400000, 26000, 0});
    Markers[Edge].Path.Add({600000, -28000, 0});
    TestEqual(TEXT("a distant outline can be selected along its edge"), Aim(), Edge);
    TestEqual(TEXT("an edge crossing behind a foreground hit is clipped"), Aim(420000), INDEX_NONE);
    Markers[Edge].Path[0] = {-1000, 0, 0};
    Markers[Edge].Path[1] = {-1, 0, 0};
    TestEqual(TEXT("an edge behind the camera cannot capture aim"), Aim(), INDEX_NONE);

    Markers.Reset();
    const FVector CellCenter(500000, 1200, 120);
    const auto AddEntity = [&](FVector Position, uint32 Serial) {
        const int32 Index = Add(Position);
        Markers[Index].Entity.Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(1, 1, 1, Serial));
        return Index;
    };
    const int32 Goat = AddEntity(CellCenter, 1);
    const int32 Wolf = AddEntity(CellCenter, 2);
    AddEntity(CellCenter, 1);
    AddEntity(CellCenter + FVector(0, 2, 0), 3);
    TArray<FMythicDebugEntity> Matches;
    MythicLivingWorldInspection::FindOverlappingEntities(Markers[Wolf], Markers, Matches);
    TestEqual(TEXT("overlapping wildlife yields both distinct identities and excludes adjacent markers"), Matches.Num(), 2);
    if (Matches.Num() == 2) {
        TestTrue(TEXT("the initially selected wolf stays selected"), Matches[0].Id == Markers[Wolf].Entity.Id);
        TestTrue(TEXT("the second browse result is the goat at that location"), Matches[1].Id == Markers[Goat].Entity.Id);
    }
    for (uint32 Serial = 4; Serial < 70; ++Serial) AddEntity(CellCenter, Serial);
    MythicLivingWorldInspection::FindOverlappingEntities(Markers[Wolf], Markers, Matches);
    TestEqual(TEXT("click results cannot exceed the maximum displayed entity count"), Matches.Num(), 48);
    return true;
}
#endif
