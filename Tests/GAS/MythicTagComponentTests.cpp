#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerState.h"
#include "Tests/GAS/MythicStatTestSupport.h"

namespace {
FActiveGameplayEffectHandle ApplyEngineEffect(UAbilitySystemComponent &System, const FGameplayTag &Granted) {
    auto *Effect = NewObject<UGameplayEffect>(GetTransientPackage());
    Effect->DurationPolicy = EGameplayEffectDurationType::Infinite;
    FInheritedTagContainer Tags;
    Tags.AddTag(Granted);
    Effect->FindOrAddComponent<UTargetTagsGameplayEffectComponent>().SetAndApplyTargetTagChanges(Tags);
    return System.ApplyGameplayEffectSpecToSelf(FGameplayEffectSpec(Effect, System.MakeEffectContext(), 1.f));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCharacterTagsTest, "Mythic.GAS.CharacterTags.OwnedByPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterTagsTest::RunTest(const FString &) {
    using FTags = UMythicTagComponent;
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { Game->Shutdown(); };
    auto &World = *Game->GetWorld();
    auto &Player = *MythicStatTest::MakeAbilitySystemLike(World, *AMythicPlayerState::StaticClass());
    const auto *Owned = FTags::Find(&Player);
    if (!TestNotNull(TEXT("a player's states live on the player state"), Owned)) return false;

    const FGameplayTag Slowed = GAS_DEBUFF_SLOWED;
    const FGameplayTag Parent = Slowed.RequestDirectParent();
    const FGameplayTagContainer One(Slowed);
    int32 Held = 0, Changes = 0, Parents = 0, Any = 0;
    FTags::OnHeld(Player, Slowed).AddLambda([&](FGameplayTag, int32) { ++Held; });
    FTags::OnSources(Player, Slowed).AddLambda([&](FGameplayTag, int32) { ++Changes; });
    FTags::OnHeld(Player, Parent).AddLambda([&](const FGameplayTag Tag, int32 Sources) {
        ++Parents;
        TestTrue(TEXT("a listener on a parent tag is told about the parent"), Tag == Parent);
        TestEqual(TEXT("a listener can already read the state it is told about"), FTags::Has(&Player, Tag), Sources > 0);
    });
    FTags::OnAny(Player).AddLambda([&](FGameplayTag, int32) { ++Any; });

    FTags::Add(Player, One);
    FTags::Add(Player, One);
    TestTrue(TEXT("both holders count"), FTags::Has(&Player, Slowed) && FTags::Count(Player, Slowed) == 2);
    TestTrue(TEXT("a parent tag finds the state"), FTags::Has(&Player, Parent) && FTags::Count(Player, Parent) == 2);
    TestTrue(TEXT("the engine's ability checks see it too"), Player.GetTagCount(Slowed) == 2);
    FTags::Remove(Player, One);
    TestTrue(TEXT("one holder leaving keeps the state"), FTags::Has(&Player, Slowed) && FTags::Count(Player, Slowed) == 1);
    FTags::Remove(Player, One);
    FTags::Remove(Player, One);
    TestTrue(TEXT("the last holder ends it, and a spare removal does nothing"), !FTags::Has(&Player, Slowed) && !Player.GetTagCount(Slowed));
    TestTrue(TEXT("listeners hear the start and the end once"), Held == 2 && Parents == 2 && Any == 2);
    TestEqual(TEXT("a source listener hears every change"), Changes, 4);

    // Abilities and effects the engine still runs give tags on their own.
    const auto First = ApplyEngineEffect(Player, Slowed);
    const auto Second = ApplyEngineEffect(Player, Slowed);
    TestTrue(TEXT("an engine effect's tag is a state like any other"), FTags::Has(&Player, Slowed));
    Player.RemoveActiveGameplayEffect(First);
    TestTrue(TEXT("a second engine effect keeps it"), FTags::Has(&Player, Slowed));
    FTags::Add(Player, One);
    Player.RemoveActiveGameplayEffect(Second);
    TestTrue(TEXT("a state outlives the engine effect when something else holds it"), FTags::Has(&Player, Slowed));
    FTags::Remove(Player, One);
    TestTrue(TEXT("nothing is left behind"), !FTags::Has(&Player, Slowed) && !FTags::Count(Player, Slowed) && !Player.GetTagCount(Slowed));

    FTags::Add(Player, One);
    FTags::Add(Player, One);
    FTags::Set(Player, Slowed, true);
    TestEqual(TEXT("Set holds a state once"), FTags::Count(Player, Slowed), 1);
    ApplyEngineEffect(Player, Slowed);
    FTags::Set(Player, Slowed, false);
    TestTrue(TEXT("Set ends a state whatever holds it"), !FTags::Has(&Player, Slowed) && !Player.GetTagCount(Slowed));

    // A listener that changes a state must not leave the others with an old one.
    TArray<bool> Order;
    FTags::OnHeld(Player, GAS_STATE_INCOMBAT).AddLambda([&](FGameplayTag, int32 Sources) {
        if (Sources) FTags::Set(Player, GAS_STATE_INCOMBAT, false);
    });
    FTags::OnHeld(Player, GAS_STATE_INCOMBAT).AddLambda([&](FGameplayTag, int32 Sources) { Order.Add(Sources > 0); });
    FTags::Set(Player, GAS_STATE_INCOMBAT, true);
    TestTrue(TEXT("every listener hears both changes in order"), Order == TArray<bool>{true, false});
    TestFalse(TEXT("the last change wins"), FTags::Has(&Player, GAS_STATE_INCOMBAT));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCharacterTagsClientTest, "Mythic.GAS.CharacterTags.ReachTheirPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterTagsClientTest::RunTest(const FString &) {
    using FTags = UMythicTagComponent;
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { Game->Shutdown(); };
    auto &World = *Game->GetWorld();
    auto &Server = *MythicStatTest::MakeAbilitySystemLike(World, *AMythicPlayerState::StaticClass());
    auto &Client = *MythicStatTest::MakeAbilitySystemLike(World, *AMythicPlayerState::StaticClass());
    Client.GetOwner()->SetRole(ROLE_AutonomousProxy);

    const auto *List = FindFProperty<FArrayProperty>(FTags::StaticClass(), TEXT("Held"));
    FTags::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> Sent;
    GetDefault<FTags>()->GetLifetimeReplicatedProps(Sent);
    const auto *Row = Sent.FindByPredicate([&](const FLifetimeProperty &Entry) { return Entry.RepIndex == List->RepIndex; });
    TestTrue(TEXT("only the player who owns the character is sent its states"), Row && Row->Condition == COND_OwnerOnly && Row->bIsPushBased);

    const auto Receive = [&] {
        auto &Received = *List->ContainerPtrToValuePtr<TArray<FMythicHeldTag>>(FTags::Find(&Client));
        auto Previous = Received;
        Received = *List->ContainerPtrToValuePtr<TArray<FMythicHeldTag>>(FTags::Find(&Server));
        FTags::Find(&Client)->ProcessEvent(FTags::StaticClass()->FindFunctionByName(TEXT("OnRep_Held")), &Previous);
    };
    TArray<FString> Heard;
    for (const FGameplayTag &Tag : {FGameplayTag(GAS_STATE_INCOMBAT), FGameplayTag(GAS_STATE_DOWNED)}) {
        FTags::OnHeld(Client, Tag).AddLambda([&](const FGameplayTag Changed, int32 Sources) {
            Heard.Add(Changed.ToString() + (Sources ? TEXT("+") : TEXT("-")));
            TestFalse(TEXT("a listener never sees half of an update"), FTags::Has(&Client, GAS_STATE_INCOMBAT) && FTags::Has(&Client, GAS_STATE_DOWNED));
        });
    }
    FTags::Set(Server, GAS_STATE_INCOMBAT, true);
    Receive();
    TestTrue(TEXT("the player reads the state the server set"), FTags::Has(&Client, GAS_STATE_INCOMBAT) && FTags::HasState(&Client, GAS_STATE_INCOMBAT));
    TestEqual(TEXT("the engine's ability checks on the player's side see it too"), Client.GetTagCount(GAS_STATE_INCOMBAT), 1);
    FTags::Set(Server, GAS_STATE_INCOMBAT, false);
    FTags::Set(Server, GAS_STATE_DOWNED, true);
    Receive();
    TestTrue(TEXT("one state replaces the other"), !FTags::Has(&Client, GAS_STATE_INCOMBAT) && FTags::Has(&Client, GAS_STATE_DOWNED)
        && !Client.GetTagCount(GAS_STATE_INCOMBAT));
    TestEqual(TEXT("each change is heard once"), Heard.Num(), 3);
    Receive();
    TestEqual(TEXT("an update that changes nothing is silent"), Heard.Num(), 3);

    // Another player's body only has its public life phase.
    auto &Body = *NewObject<UMythicLifeComponent>(World.SpawnActor<AActor>());
    const auto *Phase = FindFProperty<FEnumProperty>(UMythicLifeComponent::StaticClass(), TEXT("LifePhase"));
    *Phase->ContainerPtrToValuePtr<EMythicLifePhase>(&Body) = EMythicLifePhase::Downed;
    Body.ProcessEvent(UMythicLifeComponent::StaticClass()->FindFunctionByName(TEXT("OnRep_LifePhase")), nullptr);
    TestTrue(TEXT("everyone nearby knows this player is down"), Body.IsDowned() && !Body.IsDead());
    return true;
}

#endif
