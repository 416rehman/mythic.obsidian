#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEncounterAudienceTest, "Mythic.LivingWorld.Encounters.KnownPlayers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncounterAudienceTest::RunTest(const FString&) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    const auto& Director = *Fixture.World->GetSubsystem<UMythicEncounterDirector>();
    const auto Faction = MythicTestIdentity::CivicFaction(*Fixture.Living);
    const auto PlayerId = Fixture.Player->GetPersistentEntityId();
    const auto& Words = UMythicRelationsAndLawSettings::Get().StandingWords;
    FMythicEncounterTemplate Open;
    FMythicEncounterTemplate Admirers;
    Admirers.RequiredStanding.AddTag(Words.Last().Word);
    FMythicEncounterTemplate Hunters;
    Hunters.FromBounty = 1;
    TestTrue(TEXT("Most encounters ask for nobody"), Director.KnowsSomebody(Open, Faction));
    TestFalse(TEXT("A stranger draws neither admirers nor hunters"),
        Director.KnowsSomebody(Admirers, Faction) || Director.KnowsSomebody(Hunters, Faction));
    MythicTestIdentity::SetStanding(*Fixture.Living, PlayerId, Faction, Words.Last().From);
    TestTrue(TEXT("The best standing draws admirers"), Director.KnowsSomebody(Admirers, Faction) && !Director.KnowsSomebody(Hunters, Faction));
    return true;
}

#endif
