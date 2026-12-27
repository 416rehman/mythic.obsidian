#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/World/MythicInfluenceStudy.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Influence/MythicInfluenceSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInfluenceFieldTest, "Mythic.World.Influence.Field",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInfluenceFieldTest::RunTest(const FString&) {
    FMythicInfluenceField Field;
    const auto Add = [&Field](FGameplayTag Tag, const FMythicInfluenceRule& Rule, TArray<FMythicInfluenceField::FArea> Areas) {
        Field.Layers.Add(Tag, MakeShared<const FMythicInfluenceField::FLayer>(Rule, MoveTemp(Areas)));
    };
    FMythicInfluenceRule Even, Lamp, Smoke;
    Lamp.bFades = true;
    Lamp.Light = 1.f;
    Smoke.Hides = .1f;
    // One far beyond the others makes the areas share a table with very different places.
    Add(TAG_Influence_Shelter, Even, {{1, FVector::ZeroVector, 500.f, 1.f}, {2, FVector(400., 0., 0.), 500.f, 2.f}, {3, FVector(900000., 0., 0.), 100.f, 1.f}});
    Add(TAG_Influence_Light, Lamp, {{4, FVector::ZeroVector, 1000.f, 1.f}});
    Add(TAG_Influence_Smoke, Smoke, {{5, FVector(500., 0., 0.), 200.f, 1.f}});

    TestEqual(TEXT("areas that overlap add up"), Field.Total(TAG_Influence_Shelter, FVector(200., 0., 0.)), 3.f);
    TestEqual(TEXT("one of them can be left out"), Field.Total(TAG_Influence_Shelter, FVector(200., 0., 0.), 2), 1.f);
    TestEqual(TEXT("nothing reaches beyond its edge"), Field.Total(TAG_Influence_Shelter, FVector(-501., 0., 0.)), 0.f);
    TestEqual(TEXT("a far one counts where it is"), Field.Total(TAG_Influence_Shelter, FVector(900050., 0., 0.)), 1.f);
    TestEqual(TEXT("height counts in the world"), Field.Total(TAG_Influence_Shelter, FVector(0., 0., 13000.)), 0.f);
    TestEqual(TEXT("and not on the map"), Field.TotalOnMap(TAG_Influence_Shelter, FVector(-200., 0., 13000.)), 1.f);
    TestEqual(TEXT("light fades to its edge"), Field.FindLight(FVector(500., 0., 0.)), .5f, .01f);
    TestEqual(TEXT("a clear view loses nothing"), Field.FindClarity(FVector(0., 500., 0.), FVector(1000., 500., 0.)), 1.f);
    TestEqual(TEXT("smoke takes its share for every meter"), Field.FindClarity(FVector::ZeroVector, FVector(1000., 0., 0.)), .6f, .01f);
    TestEqual(TEXT("in both directions"), Field.FindClarity(FVector(1000., 0., 0.), FVector::ZeroVector), .6f, .01f);
    TestEqual(TEXT("and only for the part inside"), Field.FindClarity(FVector::ZeroVector, FVector(500., 0., 0.)), .8f, .01f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInfluenceTouchTest, "Mythic.World.Influence.Players",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInfluenceTouchTest::RunTest(const FString&) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto* Influences = UMythicInfluenceSubsystem::Find(Fixture.World);
    const auto* Rule = MythicInfluenceStudy::FindRule(TAG_Influence_Warmth);
    if (!TestTrue(TEXT("warmth reaches players"), Influences && Rule && !Rule->Grants.IsEmpty())) return false;
    const auto* System = Fixture.Player->GetCombatComponent();
    const auto IsWarm = [&] {
        Influences->TouchPlayers();
        return UMythicTagComponent::Read(System).HasAll(Rule->Grants);
    };
    const FVector Place = Fixture.Pawn->GetActorLocation();
    TestFalse(TEXT("nothing warms them yet"), IsWarm());
    const uint64 Fire = Influences->Add({TAG_Influence_Warmth, 500.f, 1.f}, Place);
    TestTrue(TEXT("a fire warms whoever stands beside it"), IsWarm());
    Influences->Move(Fire, Place + FVector(1000., 0., 0.));
    TestFalse(TEXT("not from far away"), IsWarm());
    Influences->Move(Fire, Place);
    TestTrue(TEXT("it can come back"), IsWarm());
    Influences->Remove(Fire);
    TestFalse(TEXT("and go out"), IsWarm());

    constexpr double Seconds = 20.;
    TestTrue(TEXT("a cloud can be set to end"), Influences->AddFor({TAG_Influence_Warmth, 500.f, 1.f}, Place, Seconds) != 0 && IsWarm());
    Fixture.Step(Seconds + 1.);
    TestFalse(TEXT("and does so by itself"), IsWarm());

    auto* Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto Now = [&] { return static_cast<uint8>(1 << static_cast<int32>(Clock->GetDayPhase())); };
    Clock->SetTimespan(FTimespan::FromHours(24. + 9.));
    Influences->Add({TAG_Influence_Warmth, 500.f, 1.f}, Place, Now());
    TestTrue(TEXT("one that works in the morning"), IsWarm());
    Clock->SetTimespan(FTimespan::FromHours(24. + 23.));
    TestFalse(TEXT("is cold at night"), IsWarm());
    return true;
}
#endif
