#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameplayTagContainer.h"
#include "Misc/ScopeExit.h"

#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicGameMode.h"
#include "GameModes/MythicTags_Session.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

namespace {
/**
 * A controller that owns its PlayerState, the shape every RPC and stamp reads. Without a net driver the engine
 * classifies a controller as local by its ULocalPlayer, so a local one gets the player a real login gives it.
 */
AMythicPlayerController *SpawnSessionController(UWorld *World, bool bAdmin, bool bLocal) {
    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerState *State = World->SpawnActor<AMythicPlayerState>();
    if (!Controller || !State) {
        return nullptr;
    }
    if (bLocal) {
        Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    }
    Controller->PlayerState = State;
    State->SetOwner(Controller);
    State->AuthoritySetSessionAdmin(bAdmin);
    return Controller;
}

bool IsAdmin(const AMythicPlayerController *Controller) {
    const AMythicPlayerState *State = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
    return State && State->IsSessionAdmin();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionAdminResolverTest,
    "Mythic.Player.SessionAdmin.Resolver",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionAdminResolverTest::RunTest(const FString &Parameters) {
    const TArray<FString> Admins = {TEXT("steam:1"), TEXT("steam:2")};
    const TArray<FString> AdminsWithBlank = {TEXT(""), TEXT("steam:1")};

    struct FCase {
        const TCHAR *Name;
        bool bLocal;
        ENetMode NetMode;
        const TCHAR *NetId;
        const TArray<FString> *AdminIds;
        bool bListenHostIsAdmin;
        bool bExpected;
    };
    const FCase Cases[] = {
        {TEXT("standalone local player"), true, NM_Standalone, TEXT(""), &Admins, true, true},
        {TEXT("standalone non-local controller"), false, NM_Standalone, TEXT("steam:1"), &Admins, true, false},
        {TEXT("listen host with the host flag"), true, NM_ListenServer, TEXT(""), &Admins, true, true},
        {TEXT("listen host without the host flag"), true, NM_ListenServer, TEXT("steam:1"), &Admins, false, false},
        {TEXT("listen client on the admin list"), false, NM_ListenServer, TEXT("steam:1"), &Admins, true, false},
        {TEXT("dedicated id on the list"), false, NM_DedicatedServer, TEXT("steam:2"), &Admins, true, true},
        {TEXT("dedicated id off the list"), false, NM_DedicatedServer, TEXT("steam:9"), &Admins, true, false},
        {TEXT("dedicated empty id with an empty list entry"), false, NM_DedicatedServer, TEXT(""), &AdminsWithBlank, true, false},
        {TEXT("dedicated empty id"), false, NM_DedicatedServer, TEXT(""), &Admins, true, false},
        {TEXT("dedicated local flag never substitutes for the list"), true, NM_DedicatedServer, TEXT("steam:9"), &Admins, true, false},
        {TEXT("client is never admin"), true, NM_Client, TEXT("steam:1"), &Admins, true, false},
        {TEXT("client off the list"), false, NM_Client, TEXT(""), &Admins, true, false},
    };
    int32 Checked = 0;
    for (const FCase &Case : Cases) {
        TestEqual(Case.Name, AMythicGameMode::ResolveSessionAdmin(Case.bLocal, Case.NetMode, Case.NetId, *Case.AdminIds,
                                                                  Case.bListenHostIsAdmin), Case.bExpected);
        ++Checked;
    }
    AddInfo(FString::Printf(TEXT("%d resolver cases checked"), Checked));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNamesakeTest,
    "Mythic.Arch.UI.Party.Identities",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicNamesakeTest::RunTest(const FString &) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    auto *State = MythicSessionFixture::Install(World);
    if (!TestNotNull(TEXT("World with its own roster"), State)) return false;

    const auto *Rules = GetDefault<UMythicSessionSettings>();
    TestFalse(TEXT("Numbers have a visible separator"), Rules->NameNumberMark.IsEmptyOrWhitespace());
    const FString Name = Rules->UnnamedPlayerName.ToString();
    const auto Join = [this, World, State, &Name]() -> AMythicPlayerState * {
        auto *Controller = SpawnSessionController(World, false, false);
        if (!Controller) return nullptr;
        auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
        Player->SetPlayerName(Name);
        TestTrue(TEXT("A provisional login name stays private"), Player->GetRosterName().IsEmpty());
        State->AdmitPlayer(*Controller);
        return Player;
    };
    auto *First = Join();
    if (!TestNotNull(TEXT("First player"), First)) return false;
    TestEqual(TEXT("Solo keeps the original name"), First->GetRosterName().ToString(), Name);
    TestFalse(TEXT("Solo is not a listen host"), First->GetPartySeat().bHost);
    auto *Second = Join();
    auto *Third = Join();
    if (!TestNotNull(TEXT("Second player"), Second) || !TestNotNull(TEXT("Third player"), Third)) return false;
    const auto &Roster = State->GetRoster();
    if (!TestEqual(TEXT("Only admitted players appear"), Roster.Num(), 3)) return false;
    const auto Distinct = [this, &Roster]() {
        TSet<FString> Names;
        for (const auto &Player : Roster) Names.Add(Player->GetRosterName().ToString());
        TestEqual(TEXT("Each connected player has a distinct label"), Names.Num(), Roster.Num());
    };
    Distinct();
    const FString Keep = Second->GetRosterName().ToString();
    State->RemovePlayerState(First);
    TestEqual(TEXT("A departure leaves the second label intact"), Second->GetRosterName().ToString(), Keep);
    State->AddPlayerState(First);
    TestTrue(TEXT("Adding in another order retains the first person"), Roster[0] == First);
    Third->SetPlayerName(Keep);
    Distinct();
    TestEqual(TEXT("A copied label cannot move a badge"), Second->GetRosterName().ToString(), Keep);
    TestTrue(TEXT("The copied part stays readable"), Third->GetRosterName().ToString().Contains(Keep));
    TestEqual(TEXT("Typed numbers stay in the real name"), Third->GetPlayerName(), Keep);
    TestEqual(TEXT("Labels never become saved names"), Second->GetPlayerName(), Name);
    Third->SetPlayerName(TEXT("Ярина"));
    TestEqual(TEXT("The same name returns after a lookalike leaves"), Second->GetRosterName().ToString(), Keep);
    TestEqual(TEXT("A unique name keeps its letters"), Third->GetRosterName().ToString(), TEXT("Ярина"));
    State->RemovePlayerState(First);
    TestEqual(TEXT("No badge remains after the last namesake goes"), Second->GetRosterName().ToString(), Name);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionAdminRpcRejectedTest,
    "Mythic.Player.SessionAdmin.RpcRejected",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionAdminRpcRejectedTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicGameState *GameState = MythicSessionFixture::Install(World);
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState)) {
        return false;
    }
    TGuardValue<int32> WriteBudget(GetMutableDefault<UMythicSessionSettings>()->MaxRuleWritesPerSecond, 8);

    int32 Fired = 0;
    FGameplayTag LastRule;
    float LastValue = 0.0f;
    GameState->OnSessionRuleChangedNative.AddLambda([&](FGameplayTag Rule, float, float NewValue) {
        ++Fired;
        LastRule = Rule;
        LastValue = NewValue;
    });

    // Guests are a joined client's server copy: no local player, so the rule-change notices below never reach them.
    AMythicPlayerController *Guest = SpawnSessionController(World, false, false);
    AMythicPlayerController *Host = SpawnSessionController(World, true, true);
    if (!TestNotNull(TEXT("the guest controller spawns"), Guest) || !TestNotNull(TEXT("the host controller spawns"), Host)) {
        return false;
    }
    TestFalse(TEXT("the guest is not the admin"), IsAdmin(Guest));
    TestTrue(TEXT("the host is the admin"), IsAdmin(Host));

    UMythicCurrencyWalletNoticeListener *GuestNotices = NewObject<UMythicCurrencyWalletNoticeListener>(Game);
    GuestNotices->Bind(Guest);

    // One Warning per refused window: the single guest write here and the first write of the guest burst below.
    AddExpectedMessagePlain(TEXT("is not the session admin"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
    Guest->ServerSetSessionRule(SESSION_RULE_PVP, 1.0f);
    TestEqual(TEXT("a non-admin write leaves the rule alone"), GameState->GetSessionRule(SESSION_RULE_PVP), 0.0f, 0.0f);
    TestEqual(TEXT("a non-admin write fires no delegate"), Fired, 0);
    TestEqual(TEXT("a non-admin write bumps no revision"), static_cast<int32>(GameState->GetSessionRulesRevision()), 0);
    TestEqual(TEXT("a non-admin write is answered with one HUD notice"), GuestNotices->NoticeCount, 1);
    TestTrue(TEXT("the refusal notice carries its stack key"), GuestNotices->LastNotice.StackKey == FName(TEXT("SessionRule.NotAdmin")));

    Host->ServerSetSessionRule(SESSION_RULE_PVP, 1.0f);
    TestEqual(TEXT("an admin write lands"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    TestEqual(TEXT("an admin write fires the delegate once"), Fired, 1);
    TestTrue(TEXT("the delegate names the rule"), LastRule == SESSION_RULE_PVP);
    TestEqual(TEXT("the delegate carries the new value"), LastValue, 1.0f, 0.0f);
    TestEqual(TEXT("an admin write bumps the revision once"), static_cast<int32>(GameState->GetSessionRulesRevision()), 1);

    Host->ServerSetSessionRule(SESSION_RULE_PVP, 1.0f);
    TestEqual(TEXT("rewriting the same value fires nothing"), Fired, 1);

    Host->ServerSetSessionRule(SESSION_RULE_FRIENDLYFIRE, 7.0f);
    TestEqual(TEXT("7 clamps to the toggle's 1"), GameState->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 1.0f, 0.0f);
    TestEqual(TEXT("the clamped write fires once"), Fired, 2);

    // The parent tag passes validation but has no definition, so the GameState refuses it.
    Host->ServerSetSessionRule(SESSION_RULE, 1.0f);
    TestEqual(TEXT("an unauthored tag fires nothing"), Fired, 2);
    TestEqual(TEXT("an unauthored tag bumps no revision"), static_cast<int32>(GameState->GetSessionRulesRevision()), 2);
    TestEqual(TEXT("an unauthored tag resolves to 0"), GameState->GetSessionRule(SESSION_RULE), 0.0f, 0.0f);

    TestFalse(TEXT("_Validate refuses a foreign tag"), Host->ServerSetSessionRule_Validate(GAS_STATE_DEAD, 1.0f));
    TestFalse(TEXT("_Validate refuses an empty tag"), Host->ServerSetSessionRule_Validate(FGameplayTag(), 1.0f));
    TestFalse(TEXT("_Validate refuses NaN"),
              Host->ServerSetSessionRule_Validate(SESSION_RULE_PVP, std::numeric_limits<float>::quiet_NaN()));
    TestFalse(TEXT("_Validate refuses infinity"),
              Host->ServerSetSessionRule_Validate(SESSION_RULE_PVP, std::numeric_limits<float>::infinity()));
    TestTrue(TEXT("_Validate accepts a session tag with a finite value"), Host->ServerSetSessionRule_Validate(SESSION_RULE_PVP, 0.0f));

    // A fresh admin so the burst opens its own window. Alternating values make every accepted write a real change.
    AMythicPlayerController *Burst = SpawnSessionController(World, true, true);
    if (!TestNotNull(TEXT("the burst controller spawns"), Burst)) {
        return false;
    }
    const int32 Before = Fired;
    for (int32 Index = 0; Index < 9; ++Index) {
        Burst->ServerSetSessionRule(SESSION_RULE_SHAREDPARTY, Index % 2 == 0 ? 0.0f : 1.0f);
    }
    TestEqual(TEXT("eight writes land inside one second"), Fired - Before, 8);
    TestEqual(TEXT("the ninth write is dropped, leaving the eighth value"), GameState->GetSessionRule(SESSION_RULE_SHAREDPARTY),
              1.0f, 0.0f);

    // A guest flood shares the same budget: one Warning and one notice for the window, nothing for the rest.
    AMythicPlayerController *GuestBurst = SpawnSessionController(World, false, false);
    if (!TestNotNull(TEXT("the guest burst controller spawns"), GuestBurst)) {
        return false;
    }
    UMythicCurrencyWalletNoticeListener *BurstNotices = NewObject<UMythicCurrencyWalletNoticeListener>(Game);
    BurstNotices->Bind(GuestBurst);
    const int32 FiredBeforeGuestBurst = Fired;
    for (int32 Index = 0; Index < 9; ++Index) {
        GuestBurst->ServerSetSessionRule(SESSION_RULE_PVP, 0.0f);
    }
    TestEqual(TEXT("nine guest writes fire no delegate"), Fired, FiredBeforeGuestBurst);
    TestEqual(TEXT("nine guest writes leave PvP alone"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    TestEqual(TEXT("nine guest writes in a second answer with exactly one notice"), BurstNotices->NoticeCount, 1);

    AddInfo(FString::Printf(TEXT("%d delegate fires across 1 refused, 3 admin, 1 repeat, 1 unauthored, 9 admin burst and 9 guest burst writes; 5 validations"),
                            Fired));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionAdminStampOnLoginTest,
    "Mythic.Player.SessionAdmin.StampOnLogin",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionAdminStampOnLoginTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicGameMode *GameMode = World->SpawnActor<AMythicGameMode>();
    if (!TestNotNull(TEXT("the game mode spawns"), GameMode)) {
        return false;
    }
    TestTrue(TEXT("the fixture world is standalone"), World->GetNetMode() == NM_Standalone);

    AMythicPlayerController *Local = SpawnSessionController(World, false, true);
    if (!TestNotNull(TEXT("the local controller spawns"), Local)) {
        return false;
    }
    TestTrue(TEXT("a standalone controller is local"), Local->IsLocalController());
    GameMode->StampSessionAdmin(Local);
    TestTrue(TEXT("the local player is stamped admin on login"), IsAdmin(Local));
    GameMode->StampSessionAdmin(Local);
    TestTrue(TEXT("a second stamp is idempotent"), IsAdmin(Local));

    // The world now answers as a listen server; nothing ticks it, so the pending URL never travels.
    World->NextURL = TEXT("?listen");
    ON_SCOPE_EXIT { World->NextURL.Empty(); };
    if (!TestTrue(TEXT("the fixture world answers as a listen server"), World->GetNetMode() == NM_ListenServer)) {
        return false;
    }

    AMythicPlayerController *Remote = SpawnSessionController(World, true, false);
    if (!TestNotNull(TEXT("the remote controller spawns"), Remote)) {
        return false;
    }
    // A connected client's controller is what a net connection leaves behind: authority here, no local player.
    Remote->SetAutonomousProxy(true);
    TestFalse(TEXT("a connected client's controller is not local"), Remote->IsLocalController());
    GameMode->StampSessionAdmin(Remote);
    TestFalse(TEXT("a remote player is stamped non-admin even if the bit was set before"), IsAdmin(Remote));

    AMythicPlayerController *HostController = SpawnSessionController(World, false, true);
    if (!TestNotNull(TEXT("the listen host controller spawns"), HostController)) {
        return false;
    }
    TestTrue(TEXT("the host controller is local"), HostController->IsLocalController());
    GameMode->StampSessionAdmin(HostController);
    TestTrue(TEXT("the listen host is stamped admin"), IsAdmin(HostController));
    {
        TGuardValue<bool> HostFlag(GetMutableDefault<UMythicSessionSettings>()->bListenHostIsAdmin, false);
        GameMode->StampSessionAdmin(HostController);
        TestFalse(TEXT("the stamp is recomputed from config, never cached"), IsAdmin(HostController));
    }
    GameMode->StampSessionAdmin(HostController);
    TestTrue(TEXT("restoring the config restores the admin on the next stamp"), IsAdmin(HostController));

    AddInfo(TEXT("6 stamps: 2 standalone local, 1 remote, 3 listen host"));
    return true;
}

#endif
