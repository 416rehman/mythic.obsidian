#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicTags_Session.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/Menu/MythicEscapeMenuWidget.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicSettingsScreenBase.h"

namespace {
const TCHAR *SessionEscapePath = TEXT("/Game/Mythic/UI/Widgets/EscapeMenu/WBP_EscapeMenu.WBP_EscapeMenu_C");

/** The settings screen, resolved the way the game resolves it: through the escape menu. */
const UMythicSettingsScreenBase *ResolveSessionSettingsScreen() {
    const UClass *Loaded = LoadClass<UObject>(nullptr, SessionEscapePath);
    const UMythicEscapeMenuWidget *Escape = Loaded ? Cast<UMythicEscapeMenuWidget>(Loaded->GetDefaultObject()) : nullptr;
    const TSubclassOf<UCommonActivatableWidget> Screen = Escape ? Escape->GetSettingsScreenClass() : nullptr;
    return Screen && Screen->IsChildOf(UMythicSettingsScreenBase::StaticClass())
               ? Cast<UMythicSettingsScreenBase>(Screen->GetDefaultObject())
               : nullptr;
}

FGameplayTag SessionCategoryTag() {
    return FGameplayTag::RequestGameplayTag(FName(TEXT("Settings.Category.Session")), false);
}

FGameplayTag SessionAdminTag() {
    return FGameplayTag::RequestGameplayTag(FName(TEXT("Settings.Requires.SessionAdmin")), false);
}

/** A catalog row shaped like the authored Session tab rows, built from the rule table rather than the asset. */
FMythicSettingDefinition MakeSessionRow(const FMythicSessionRuleDefinition &Def) {
    FMythicSettingDefinition Row;
    Row.Label = Def.Label;
    Row.Category = SessionCategoryTag();
    Row.Control = EMythicSettingControl::Toggle;
    Row.Source = EMythicSettingSource::SessionRule;
    Row.SourceName = Def.Id.GetTagName();
    Row.Requires = SessionAdminTag();
    Row.DefaultValue = Def.DefaultValue;
    FMythicSettingOption Off;
    Off.Label = INVTEXT("Off");
    Off.Value = 0.0f;
    FMythicSettingOption On;
    On.Label = INVTEXT("On");
    On.Value = 1.0f;
    Row.Options = {Off, On};
    return Row;
}

AMythicPlayerController *SpawnSessionController(UWorld *World, bool bAdmin) {
    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerState *State = World->SpawnActor<AMythicPlayerState>();
    if (!Controller || !State) {
        return nullptr;
    }
    Controller->PlayerState = State;
    State->SetOwner(Controller);
    State->AuthoritySetSessionAdmin(bAdmin);
    return Controller;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsSessionTabTest,
    "Mythic.UI.SettingsSessionTab",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsSessionTabTest::RunTest(const FString &Parameters) {
    const UMythicSettingsScreenBase *Screen = ResolveSessionSettingsScreen();
    if (!TestNotNull(TEXT("Escape resolves to a settings screen"), Screen)
        || !TestNotNull(TEXT("the screen points at a catalog"), Screen->GetCatalog())) {
        return false;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    const TArray<FMythicSettingCategory> Categories = Screen->GetCategories();
    const int32 SessionIndex = Categories.IndexOfByPredicate(
        [](const FMythicSettingCategory &Category) { return Category.Id == SessionCategoryTag(); });
    if (!TestTrue(TEXT("the Session tab is on the rail"), SessionIndex != INDEX_NONE)) {
        return false;
    }
    TestEqual(TEXT("the Session tab is the last tab"), SessionIndex, Categories.Num() - 1);

    // Every row on the tab must draw, resolve to an authored rule and answer to the admin requirement.
    int32 Drawn = 0;
    TSet<FName> Claimed;
    for (const FMythicSettingDefinition &Row : Screen->GetRowsForCategory(SessionIndex)) {
        if (UMythicSettingsScreenBase::IsGroupHeading(Row)) {
            continue;
        }
        ++Drawn;
        const FString Label = Row.Label.ToString();
        FString Why;
        TestTrue(FString::Printf(TEXT("%s is a session rule row"), *Label), Row.Source == EMythicSettingSource::SessionRule);
        TestTrue(FString::Printf(TEXT("%s resolves: %s"), *Label, *Why), UMythicSettingAccess::ResolvesSource(Row, Why));
        TestTrue(FString::Printf(TEXT("%s requires the session admin"), *Label), Row.Requires == SessionAdminTag());
        TestNotNull(FString::Printf(TEXT("%s has a row Blueprint to draw with"), *Label), Screen->GetRowClassFor(Row.Control).Get());
        TestFalse(FString::Printf(TEXT("%s sits in a group"), *Label), Row.Group.IsEmpty());
        TestFalse(FString::Printf(TEXT("%s is claimed once"), *Label), Claimed.Contains(Row.SourceName));
        Claimed.Add(Row.SourceName);
    }
    TestEqual(TEXT("the tab draws one row per authored rule"), Drawn, Config.Rules.Num());

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT {
        UMythicSettingAccess::RevertStaged();
        UMythicSettingAccess::ClearSessionContext();
        DestroyOwnedAbilityTestWorld(Game);
    };
    UWorld *World = Game->GetWorld();
    // AActor::ProcessEvent drops every RPC on a world whose actors were never initialised, silently.
    World->InitializeActorsForPlay(FURL());
    if (!TestTrue(TEXT("the world initialised its actors, or every RPC below is swallowed"), World->AreActorsInitialized())) {
        return false;
    }
    AMythicSessionRulesTestGameState *GameState = AMythicSessionRulesTestGameState::Install(World);
    AMythicPlayerController *Host = SpawnSessionController(World, true);
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState) || !TestNotNull(TEXT("the host spawns"), Host)) {
        return false;
    }
    TestTrue(TEXT("PvP turns on for the read"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_PVP, 1.0f));

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::SetSessionContext(Host);
    TestTrue(TEXT("the admin requirement is met with an admin context"), UMythicSettingAccess::IsRequirementMet(SessionAdminTag()));
    int32 Resolved = 0;
    for (const FMythicSettingDefinition &Row : Screen->GetRowsForCategory(SessionIndex)) {
        if (UMythicSettingsScreenBase::IsGroupHeading(Row)) {
            continue;
        }
        const FGameplayTag Rule = UMythicSettingAccess::GetSessionRuleTag(Row);
        TestEqual(FString::Printf(TEXT("%s reads the live GameState value"), *Row.Label.ToString()),
                  UMythicSettingAccess::ReadValue(Row), GameState->GetSessionRule(Rule), 0.0f);
        TestTrue(FString::Printf(TEXT("%s is available to the admin"), *Row.Label.ToString()), UMythicSettingAccess::IsSettingAvailable(Row));
        ++Resolved;
    }
    const FMythicSettingDefinition PvPRow = MakeSessionRow(*FMythicSessionRules::FindDefinition(Config, SESSION_RULE_PVP));
    TestEqual(TEXT("the PvP row reads 1 while PvP is on"), UMythicSettingAccess::ReadValue(PvPRow), 1.0f, 0.0f);

    // No context: the requirement fails closed and the value falls back to the authored default, never to a stale world.
    UMythicSettingAccess::ClearSessionContext();
    TestFalse(TEXT("the admin requirement fails closed with no context"), UMythicSettingAccess::IsRequirementMet(SessionAdminTag()));
    TestFalse(TEXT("a session row is unavailable with no context"), UMythicSettingAccess::IsSettingAvailable(PvPRow));
    TestEqual(TEXT("a session row reads its authored default with no context"), UMythicSettingAccess::ReadValue(PvPRow), 0.0f, 0.0f);

    AddInfo(FString::Printf(TEXT("%d session rows drawn and %d resolved against %d authored rules"), Drawn, Resolved, Config.Rules.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsSessionReadOnlyTest,
    "Mythic.UI.SettingsSessionReadOnly",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsSessionReadOnlyTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT {
        UMythicSettingAccess::RevertStaged();
        UMythicSettingAccess::ClearSessionContext();
        DestroyOwnedAbilityTestWorld(Game);
    };
    UWorld *World = Game->GetWorld();
    // AActor::ProcessEvent drops every RPC on a world whose actors were never initialised, silently.
    World->InitializeActorsForPlay(FURL());
    if (!TestTrue(TEXT("the world initialised its actors, or every RPC below is swallowed"), World->AreActorsInitialized())) {
        return false;
    }
    AMythicSessionRulesTestGameState *GameState = AMythicSessionRulesTestGameState::Install(World);
    AMythicPlayerController *Guest = SpawnSessionController(World, false);
    AMythicPlayerController *Host = SpawnSessionController(World, true);
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState)
        || !TestNotNull(TEXT("the guest spawns"), Guest) || !TestNotNull(TEXT("the host spawns"), Host)) {
        return false;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    UMythicSettingsCatalog *Catalog = NewObject<UMythicSettingsCatalog>(GetTransientPackage());
    for (const FMythicSessionRuleDefinition &Def : Config.Rules) {
        Catalog->Settings.Add(MakeSessionRow(Def));
    }
    const FMythicSettingDefinition PvPRow = MakeSessionRow(*FMythicSessionRules::FindDefinition(Config, SESSION_RULE_PVP));
    const FMythicSettingDefinition FriendlyFireRow =
        MakeSessionRow(*FMythicSessionRules::FindDefinition(Config, SESSION_RULE_FRIENDLYFIRE));

    // A non-default live value, so a reset has something to stage and a refused write something to leave alone.
    TestTrue(TEXT("PvP turns on"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_PVP, 1.0f));
    const uint32 RevisionBefore = GameState->GetSessionRulesRevision();

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::SetSessionContext(Guest);
    TestFalse(TEXT("a non-admin sees the row unavailable"), UMythicSettingAccess::IsSettingAvailable(PvPRow));
    TestEqual(TEXT("a non-admin still reads the live value"), UMythicSettingAccess::ReadValue(PvPRow), 1.0f, 0.0f);
    UMythicSettingAccess::RestoreDefaults(Catalog);
    TestFalse(TEXT("a non-admin Restore Defaults stages nothing"), UMythicSettingAccess::HasStagedChanges());
    TestFalse(TEXT("unavailable rows never count as non-default"), UMythicSettingAccess::HasNonDefaultValues(Catalog));

    // The buffer does not know who you are; the server does. A staged guest write must die at the RPC.
    UMythicSettingAccess::WriteValue(PvPRow, 0.0f);
    TestTrue(TEXT("a guest can still stage locally"), UMythicSettingAccess::HasStagedChanges());
    AddExpectedMessagePlain(TEXT("is not the session admin"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("a guest commit never reaches the GameState"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    TestEqual(TEXT("a guest commit bumps no revision"), GameState->GetSessionRulesRevision(), RevisionBefore);

    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::SetSessionContext(Host);
    TestTrue(TEXT("the admin sees the row available"), UMythicSettingAccess::IsSettingAvailable(PvPRow));
    TestTrue(TEXT("the admin sees PvP as non-default"), UMythicSettingAccess::HasNonDefaultValues(Catalog));
    UMythicSettingAccess::RestoreDefaults(Catalog);
    TestTrue(TEXT("an admin Restore Defaults stages the reset"), UMythicSettingAccess::HasStagedChanges());
    TestEqual(TEXT("the row previews the default"), UMythicSettingAccess::ReadValue(PvPRow), 0.0f, 0.0f);
    TestEqual(TEXT("nothing reaches the GameState before Apply"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("Apply reaches the GameState"), GameState->GetSessionRule(SESSION_RULE_PVP), 0.0f, 0.0f);
    TestEqual(TEXT("Apply bumps the revision once"), GameState->GetSessionRulesRevision(), RevisionBefore + 1);
    TestFalse(TEXT("nothing is left pending after Apply"), UMythicSettingAccess::HasStagedChanges());

    UMythicSettingAccess::WriteValue(FriendlyFireRow, 1.0f);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("an admin edit reaches the GameState"), GameState->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 1.0f, 0.0f);
    TestEqual(TEXT("the second Apply bumps the revision again"), GameState->GetSessionRulesRevision(), RevisionBefore + 2);

    // On a host the write lands synchronously and the screen's rule-changed handler re-enters the buffer
    // mid-commit. Two option-staged rows, so the loop still has an entry to read after the first re-entry.
    int32 ReentrantWrites = 0;
    bool bPendingSeenMidCommit = false;
    const FDelegateHandle Reentry = GameState->OnSessionRuleChangedNative.AddLambda([&](FGameplayTag Rule, float, float) {
        for (const FMythicSettingDefinition &Def : Catalog->Settings) {
            if (UMythicSettingAccess::GetSessionRuleTag(Def) == Rule) {
                UMythicSettingAccess::WriteValue(Def, UMythicSettingAccess::ReadValue(Def));
                bPendingSeenMidCommit |= UMythicSettingAccess::HasStagedChanges();
                ++ReentrantWrites;
            }
        }
    });
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteOptionIndex(PvPRow, 1);
    UMythicSettingAccess::WriteOptionIndex(FriendlyFireRow, 0);
    TestTrue(TEXT("two toggles are staged through their options"), UMythicSettingAccess::HasStagedChanges());
    UMythicSettingAccess::CommitStaged();
    GameState->OnSessionRuleChangedNative.Remove(Reentry);
    TestEqual(TEXT("both re-entrant commits land"), ReentrantWrites, 2);
    TestEqual(TEXT("PvP landed through the re-entrant commit"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    TestEqual(TEXT("friendly fire landed through the re-entrant commit"), GameState->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 0.0f, 0.0f);
    TestFalse(TEXT("the buffer reads empty while the handler redraws mid-commit"), bPendingSeenMidCommit);
    TestFalse(TEXT("nothing is left pending after the re-entrant Apply"), UMythicSettingAccess::HasStagedChanges());

    AddInfo(FString::Printf(TEXT("%d rows staged: 1 guest reset refused, 1 guest commit refused, 2 admin commits landed, 2 re-entrant commits landed"),
                            Catalog->Settings.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsSessionUnregisteredRuleTest,
    "Mythic.UI.SettingsSessionUnregisteredRule",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsSessionUnregisteredRuleTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT {
        UMythicSettingAccess::RevertStaged();
        UMythicSettingAccess::ClearSessionContext();
        DestroyOwnedAbilityTestWorld(Game);
    };
    UWorld *World = Game->GetWorld();
    // AActor::ProcessEvent drops every RPC on a world whose actors were never initialised, silently.
    World->InitializeActorsForPlay(FURL());
    if (!TestTrue(TEXT("the world initialised its actors, or every RPC below is swallowed"), World->AreActorsInitialized())) {
        return false;
    }
    AMythicSessionRulesTestGameState *GameState = AMythicSessionRulesTestGameState::Install(World);
    AMythicPlayerController *Host = SpawnSessionController(World, true);
    if (!TestNotNull(TEXT("the session-rules GameState installs"), GameState) || !TestNotNull(TEXT("the host spawns"), Host)) {
        return false;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;

    // ServerSetSessionRule_Validate answers a foreign tag by closing the admin's connection, so a mistyped catalog
    // row must die in the access layer. Two shapes: a name no tag carries, and a registered tag outside Session.Rule.
    struct FBadRow {
        const TCHAR *Name;
        FName SourceName;
    };
    const FBadRow BadRows[] = {
        {TEXT("an unregistered name"), FName(TEXT("Session.Rule.NotARule"))},
        {TEXT("a registered tag outside Session.Rule"), GAS_STATE_DEAD.GetTag().GetTagName()},
    };
    TestFalse(TEXT("control: the unregistered name resolves to no tag"),
              FGameplayTag::RequestGameplayTag(BadRows[0].SourceName, false).IsValid());
    TestTrue(TEXT("control: the foreign tag is registered"), FGameplayTag::RequestGameplayTag(BadRows[1].SourceName, false).IsValid());

    UMythicSettingAccess::SetSessionContext(Host);
    AddExpectedMessagePlain(TEXT("names no registered Session.Rule tag"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, UE_ARRAY_COUNT(BadRows));
    int32 Dropped = 0;
    for (const FBadRow &Bad : BadRows) {
        FMythicSettingDefinition Row = MakeSessionRow(*FMythicSessionRules::FindDefinition(Config, SESSION_RULE_PVP));
        Row.SourceName = Bad.SourceName;
        const uint32 RevisionBefore = GameState->GetSessionRulesRevision();

        UMythicSettingAccess::BeginStaging();
        UMythicSettingAccess::WriteValue(Row, 1.0f);
        TestTrue(FString::Printf(TEXT("%s stages"), Bad.Name), UMythicSettingAccess::HasStagedChanges());
        UMythicSettingAccess::CommitStaged();
        TestEqual(FString::Printf(TEXT("%s commits without reaching the GameState"), Bad.Name), GameState->GetSessionRulesRevision(), RevisionBefore);
        TestFalse(FString::Printf(TEXT("%s leaves nothing pending"), Bad.Name), UMythicSettingAccess::HasStagedChanges());
        ++Dropped;
    }

    // The control: the same commit through a registered rule reaches the GameState, so the two dropped writes are the gate and not a dead path.
    const FMythicSettingDefinition PvPRow = MakeSessionRow(*FMythicSessionRules::FindDefinition(Config, SESSION_RULE_PVP));
    const uint32 RevisionBefore = GameState->GetSessionRulesRevision();
    UMythicSettingAccess::BeginStaging();
    UMythicSettingAccess::WriteValue(PvPRow, 1.0f);
    UMythicSettingAccess::CommitStaged();
    TestEqual(TEXT("control: a registered rule commits through the RPC"), GameState->GetSessionRulesRevision(), RevisionBefore + 1);
    TestEqual(TEXT("control: the registered rule landed"), GameState->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);

    AddInfo(FString::Printf(TEXT("%d bad rows dropped before the RPC, 1 registered control landed"), Dropped));
    return true;
}

#endif
