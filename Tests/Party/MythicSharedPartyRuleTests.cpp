#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

#include "GameModes/MythicTags_Session.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"

namespace {
struct FRosterPlayer {
    AMythicPlayerController *Controller = nullptr;
    AMythicPlayerState *State = nullptr;
    FString Key;
};

/** Everything the session party demands of a ready player: an owning controller, a typed identity, a persistent key. */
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
                  UMythicSessionPartySubsystem::ShouldFormCoopParty(Case.bSharedParty, Case.bPvP), Case.bExpected);
        ++TableChecked;
    }

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicSessionRulesTestGameState *GameState = AMythicSessionRulesTestGameState::Install(World);
    UMythicSessionPartySubsystem *Parties = World->GetSubsystem<UMythicSessionPartySubsystem>();
    UMythicHarvestClaimMembershipSubsystem *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
    UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState)
        || !TestNotNull(TEXT("the session party subsystem exists"), Parties)
        || !TestNotNull(TEXT("the claim membership subsystem exists"), Membership)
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

    auto SharedParty = [&](const TCHAR *When) -> bool {
        FGuid PartyA, PartyB;
        const bool bA = Membership->TryResolveParty(A.Key, PartyA);
        const bool bB = Membership->TryResolveParty(B.Key, PartyB);
        if (bA != bB) {
            AddError(FString::Printf(TEXT("%s: the two players disagree on being in a party"), When));
        }
        return bA && bB && PartyA.IsValid() && PartyA == PartyB;
    };

    TestTrue(TEXT("shared party on: both players share one party GUID"), SharedParty(TEXT("shared party on")));

    TestTrue(TEXT("PvP turns on"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_PVP, 1.0f));
    TestFalse(TEXT("PvP on: the shared party dissolves"), SharedParty(TEXT("PvP on")));

    TestTrue(TEXT("PvP turns off"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_PVP, 0.0f));
    TestTrue(TEXT("PvP off: the shared party re-forms"), SharedParty(TEXT("PvP off")));

    TestTrue(TEXT("shared party turns off"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_SHAREDPARTY, 0.0f));
    TestFalse(TEXT("shared party off: the players are party-less"), SharedParty(TEXT("shared party off")));

    TestTrue(TEXT("shared party turns on"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_SHAREDPARTY, 1.0f));
    TestTrue(TEXT("shared party on again: the party re-forms"), SharedParty(TEXT("shared party on again")));

    AddInfo(FString::Printf(TEXT("%d table cases; live roster checked across 5 rule states for 2 players"), TableChecked));
    return true;
}

#endif
