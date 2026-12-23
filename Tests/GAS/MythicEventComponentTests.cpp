#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/MythicCombatComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerState.h"
#include "Tests/GAS/MythicStatTestSupport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCharacterEventsTest, "Mythic.GAS.CharacterEvents.OwnedByPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterEventsTest::RunTest(const FString &) {
    using FEvents = UMythicEventComponent;
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { Game->Shutdown(); };
    auto &World = *Game->GetWorld();
    auto &Player = *MythicStatTest::MakeAbilitySystemLike(World, *AMythicPlayerState::StaticClass());
    if (!TestNotNull(TEXT("a player's listeners live on the player state"), FEvents::Find(&Player))) return false;

    const FGameplayTag Kill = GAS_EVENT_KILL;
    FGameplayEventData Event;
    Event.EventTag = Kill;
    Event.EventMagnitude = 7.f;
    TestFalse(TEXT("nobody waits for a kill yet"), FEvents::IsHeard(Player, Kill));

    int32 Kills = 0, Parents = 0, Late = 0;
    const auto First = FEvents::On(Player, Kill).AddLambda([&](const FGameplayEventData *Data) {
        ++Kills;
        TestTrue(TEXT("the listener receives the event's data"), Data && Data->EventTag == Kill && Data->EventMagnitude == 7.f);
        // Growing the map while it is being read must not move the listeners being told.
        for (const FGameplayTag &Other : {FGameplayTag(GAS_EVENT_DEATH), FGameplayTag(GAS_EVENT_MOVED), FGameplayTag(GAS_EVENT_ITEM_USED),
            FGameplayTag(GAS_EVENT_ITEM_ACQUIRED), FGameplayTag(GAS_EVENT_HEAL_DELIVERED)}) FEvents::On(Player, Other);
        if (Kills == 1) FEvents::On(Player, Kill).AddLambda([&](const FGameplayEventData *) { ++Late; });
    });
    FEvents::On(Player, Kill.RequestDirectParent()).AddLambda([&](const FGameplayEventData *) { ++Parents; });
    TestTrue(TEXT("a listener makes the event worth sending"), FEvents::IsHeard(Player, Kill));
    FEvents::Send(Player, Event);
    TestTrue(TEXT("each listener hears the exact event once"), Kills == 1 && !Parents && !Late);
    FEvents::Send(Player, Event);
    TestTrue(TEXT("a listener added during an event hears the next one"), Kills == 2 && Late == 1);
    FEvents::On(Player, Kill).Remove(First);
    UMythicEventComponent::SendToActor(Player.GetOwner(), Kill, Event);
    TestTrue(TEXT("an event a Blueprint sends to the actor is heard, and a removed listener is not told"), Kills == 2 && Late == 2);

    auto &Resource = *FMythicTestBody::Give(*World.SpawnActor<AActor>());
    int32 Hits = 0;
    const auto Hit = FEvents::On(Resource, Kill).AddLambda([&](const FGameplayEventData *) { ++Hits; });
    FEvents::Send(Resource, Event);
    TestTrue(TEXT("a target without a player state hears its events the same way"), Hits == 1 && FEvents::IsHeard(Resource, Kill));
    FEvents::On(Resource, Kill).Remove(Hit);
    TestFalse(TEXT("and stops when its last listener leaves"), FEvents::IsHeard(Resource, Kill));
    return true;
}

#endif
