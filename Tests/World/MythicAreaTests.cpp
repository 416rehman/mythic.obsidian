#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Objectives/MythicQuestLocationComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "World/Areas/MythicAreas.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/POI/MythicLandmarkComponent.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/Secrets/MythicSecretComponent.h"
#include "World/Secrets/MythicTags_Secrets.h"

namespace {
const FVector AreaPlace(3000., 0., 0.);

FMythicEntityId AddArea(FMythicNpcTestWorld& Fixture, const UMythicAreaComponent& Settings, uint32 Key) {
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::AuthoredWorld, FGuid(Key, 0, 0, 1));
    Fixture.Living->GetAreas()->Add(Id, Settings, FTransform(AreaPlace));
    return Id;
}

/** Puts the player there and lets the server look twice. */
void Stand(FMythicNpcTestWorld& Fixture, const FVector& Place) {
    Fixture.Pawn->SetActorLocation(Place);
    Fixture.Step(2. * GetDefault<UMythicClockSettings>()->CadenceInterval(GetDefault<UMythicClockSettings>()->AreaCadenceId));
}

bool ExerciseSecret(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    auto& Areas = *Fixture.Living->GetAreas();
    auto* Narrative = Fixture.Player->GetNarrativeState();
    TStrongObjectPtr<UMythicSecretComponent> Personal(NewObject<UMythicSecretComponent>());
    Personal->SetSphereRadius(200.f);
    Personal->Secret.FoundTag = TAG_Secret_Found;
    Personal->Secret.FoundText = INVTEXT("A loose stone hides a key.");
    Personal->Secret.RequireCondition.RequireAll.AddTag(GAS_EVENT_TALKED_TO_NPC);
    AddArea(Fixture, *Personal, 1);
    TStrongObjectPtr<UMythicSecretComponent> Shared(NewObject<UMythicSecretComponent>());
    Shared->SetSphereRadius(200.f);
    Shared->bFirstFinderOnly = true;
    const auto Id = AddArea(Fixture, *Shared, 2);
    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
    Notices->Bind(Fixture.Controller);
    const auto Reads = [&Notices](const FText& Line) { return !Line.IsEmpty() && Notices->LastNotice.Text.EqualTo(Line); };

    Stand(Fixture, FVector::ZeroVector);
    Test.TestFalse(TEXT("Nothing happens from far away"), Areas.IsSpent(Id));
    Stand(Fixture, AreaPlace);
    Test.TestTrue(TEXT("The first finder takes a shared secret"), Areas.IsSpent(Id));
    Test.TestTrue(TEXT("The finder is told"), Reads(UMythicKnowledgeSettings::Get().SecretFoundText));
    Test.TestFalse(TEXT("A secret waits for its condition"), Narrative->GetOwnedTags().HasTagExact(TAG_Secret_Found));
    Narrative->ServerSetStoryTag(GAS_EVENT_TALKED_TO_NPC);
    Stand(Fixture, AreaPlace);
    Test.TestTrue(TEXT("It opens for a player who waited there"), Narrative->GetOwnedTags().HasTagExact(TAG_Secret_Found));
    Test.TestTrue(TEXT("A secret can have words of its own"), Reads(Personal->Secret.FoundText));

    // A save waits until the world has heard of everything before it.
    TArray<uint8> WorldSave;
    FMemoryWriter WorldWriter(WorldSave);
    Fixture.Living->SaveLivingWorld(WorldWriter);
    TArray<FMythicWorldEvent> Finds;
    Fixture.Living->GetCausalFabric()->QueryEventsByTag(TAG_LivingWorld_Event_Secret_Found, 0., UE_DOUBLE_BIG_NUMBER, MAX_int32, Finds);
    Test.TestTrue(TEXT("The world hears who found both, and where"), Finds.Num() == 2
        && Finds[0].PerpEntityId == Fixture.Player->GetPersistentEntityId()
        && Finds[0].Cell == Fixture.Living->GetTerritoryGrid()->WorldToCell(AreaPlace));

    TArray<uint8> Bytes;
    UMythicAreas::FCheckpoint Saved;
    FMemoryWriter Writer(Bytes, true);
    if (!Areas.CaptureCheckpoint(Saved)) return false;
    UMythicAreas::SerializeCheckpoint(Writer, Saved);
    Areas.InstallCheckpoint({});
    Test.TestFalse(TEXT("A world saved before the find still has it"), Areas.IsSpent(Id));
    UMythicAreas::FCheckpoint Loaded;
    FMemoryReader Reader(Bytes, true);
    UMythicAreas::SerializeCheckpoint(Reader, Loaded);
    Areas.InstallCheckpoint(MoveTemp(Loaded));
    return Test.TestTrue(TEXT("The save remembers what is gone"), !Reader.IsError() && Reader.AtEnd() && Areas.IsSpent(Id));
}

bool ExerciseArrivals(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    TStrongObjectPtr<UMythicLandmarkComponent> Landmark(NewObject<UMythicLandmarkComponent>());
    Landmark->SetSphereRadius(200.f);
    Landmark->DisplayName = FText::FromString(TEXT("Sunken Temple"));
    AddArea(Fixture, *Landmark, 1);
    AddArea(Fixture, *Landmark, 2);
    TStrongObjectPtr<UMythicQuestLocationComponent> Quest(NewObject<UMythicQuestLocationComponent>());
    Quest->SetSphereRadius(200.f);
    Quest->Location = TAG_Secret_Found;
    AddArea(Fixture, *Quest, 3);
    int32 Arrivals = 0;
    auto* Combat = UMythicCombatComponent::Find(Fixture.Controller);
    if (!Test.TestNotNull(TEXT("The player can receive events"), Combat)) return false;
    UMythicEventComponent::On(*Combat, GAS_EVENT_REACHED_LOCATION).AddLambda([&Arrivals](const FGameplayEventData* Event) {
        if (Event->TargetTags.HasTagExact(TAG_Secret_Found)) ++Arrivals;
    });
    Stand(Fixture, AreaPlace);
    const auto* Discoveries = Fixture.World->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    Test.TestEqual(TEXT("Each copy of a landmark is a discovery of its own"), Discoveries->GetUnlockedPOIsForSave().Num(), 2);
    Test.TestEqual(TEXT("An arrival counts once while the player stays"), Arrivals, 1);
    Stand(Fixture, FVector::ZeroVector);
    Stand(Fixture, AreaPlace);
    Test.TestEqual(TEXT("Coming back counts again, for a quest taken since"), Arrivals, 2);
    return Test.TestEqual(TEXT("A landmark stays discovered once"), Discoveries->GetUnlockedPOIsForSave().Num(), 2);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAreaSecretTest, "Mythic.World.Area.Secret",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAreaSecretTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseSecret);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAreaArrivalTest, "Mythic.World.Area.Arrival",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAreaArrivalTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseArrivals);
}
#endif
