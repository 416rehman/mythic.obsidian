#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

#include "AI/Party/PartySubsystem.h"
#include "GameModes/MythicTags_Session.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"

namespace {
struct FRosterPlayer {
    AMythicPlayerController *Controller = nullptr;
    AMythicPlayerState *State = nullptr;
    FString Key;
};

/** Everything a party demands of a ready player: an owning controller, a typed identity, a persistent key. */
FRosterPlayer SpawnReadyPlayer(UWorld *World) {
    FRosterPlayer Out;
    Out.Controller = World->SpawnActor<AMythicPlayerController>();
    Out.State = World->SpawnActor<AMythicPlayerState>();
    if (!Out.Controller || !Out.State) {
        return Out;
    }
    Out.Controller->PlayerState = Out.State;
    Out.State->SetOwner(Out.Controller);
    Out.State->AuthoritySetPersistentEntityId(
        FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()));
    Out.State->SetPersistentCharacterId(FGuid::NewGuid().ToString(EGuidFormats::Digits));
    Out.Key = Out.State->GetCanonicalPlayerKey();
    return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSharedPartyRuleDrivesRosterTest,
    "Mythic.Party.SharedPartyRuleDrivesRoster",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSharedPartyRuleDrivesRosterTest::RunTest(const FString &Parameters) {
    struct FCase {
        bool bSharedParty;
        bool bPvP;
        bool bExpected;
    };
    // PvP dissolves the shared party even when the shared-party rule is on: one switch makes players attackable.
    const FCase Cases[] = {
        {true, false, true},
        {true, true, false},
        {false, false, false},
        {false, true, false},
    };
    int32 TableChecked = 0;
    for (const FCase &Case : Cases) {
        TestEqual(FString::Printf(TEXT("SharedParty=%d PvP=%d -> %s"), Case.bSharedParty, Case.bPvP,
                                  Case.bExpected ? TEXT("one party") : TEXT("party-less")),
                  UMythicPartySubsystem::ShouldFormCoopParty(Case.bSharedParty, Case.bPvP), Case.bExpected);
        ++TableChecked;
    }

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicGameState *GameState = MythicSessionFixture::Install(World);
    UMythicPartySubsystem *Parties = World->GetSubsystem<UMythicPartySubsystem>();
    UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState)
        || !TestNotNull(TEXT("the party subsystem exists"), Parties)
        || !TestNotNull(TEXT("the player registry exists"), Registry)) {
        return false;
    }
    TestTrue(TEXT("shared party starts on"), GameState->GetSessionRuleBool(SESSION_RULE_SHAREDPARTY));
    TestFalse(TEXT("PvP starts off"), GameState->GetSessionRuleBool(SESSION_RULE_PVP));

    const FRosterPlayer A = SpawnReadyPlayer(World);
    const FRosterPlayer B = SpawnReadyPlayer(World);
    if (!TestTrue(TEXT("two ready players spawn"), A.Controller && B.Controller)) {
        return false;
    }
    TestTrue(TEXT("the registry maps the first key to its controller"), Registry->GetPlayerControllerForKey(A.Key) == A.Controller);
    TestTrue(TEXT("the registry maps the second key to its controller"), Registry->GetPlayerControllerForKey(B.Key) == B.Controller);
    Parties->RegisterController(A.Controller);
    Parties->RegisterController(B.Controller);
    TestTrue(TEXT("the first player is a ready controller"), Parties->IsReadyController(A.Controller));
    TestTrue(TEXT("the second player is a ready controller"), Parties->IsReadyController(B.Controller));

    const auto &First = A.State->GetPersistentEntityId();
    const auto &Second = B.State->GetPersistentEntityId();
    const auto AreTogether = [&] {
        int32 Partners = 0;
        Parties->VisitPartners(First, [&](const FMythicEntityId &Partner) {
            Partners += Partner == Second;
            return true;
        });
        const bool bTogether = Parties->AreTogether(First, Second);
        TestTrue(TEXT("both ways of asking agree"), bTogether == Parties->AreTogether(Second, First) && bTogether == (Partners == 1));
        return bTogether;
    };

    TestTrue(TEXT("shared party on: the players travel together"), AreTogether());

    TestTrue(TEXT("PvP turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
    TestFalse(TEXT("PvP on: the shared party dissolves"), AreTogether());

    TestTrue(TEXT("PvP turns off"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 0.0f));
    TestTrue(TEXT("PvP off: the shared party re-forms"), AreTogether());

    TestTrue(TEXT("shared party turns off"), MythicSessionFixture::SetRule(World, SESSION_RULE_SHAREDPARTY, 0.0f));
    TestFalse(TEXT("shared party off: the players are party-less"), AreTogether());

    TestTrue(TEXT("shared party turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_SHAREDPARTY, 1.0f));
    TestTrue(TEXT("shared party on again: the party re-forms"), AreTogether());

    AddInfo(FString::Printf(TEXT("%d table cases; live roster checked across 5 rule states for 2 players"), TableChecked));
    return true;
}

#endif
