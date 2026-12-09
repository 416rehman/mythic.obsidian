#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/UnrealType.h"

#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicTags_Session.h"
#include "Settings/MythicSessionSettings.h"
#include "Subsystem/SaveSystem/World/WorldData.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

namespace {
/** The same SaveGame-flagged archive the save subsystem writes with, so only SaveGame fields survive. */
void WriteWorldData(const FSerializedWorldData &Data, TArray<uint8> &OutBytes) {
    FMemoryWriter Writer(OutBytes);
    FObjectAndNameAsStringProxyArchive Ar(Writer, false);
    Ar.ArIsSaveGame = true;
    FSerializedWorldData::StaticStruct()->SerializeItem(Ar, const_cast<FSerializedWorldData *>(&Data), nullptr);
}

void ReadWorldData(const TArray<uint8> &Bytes, FSerializedWorldData &OutData) {
    FMemoryReader Reader(Bytes);
    FObjectAndNameAsStringProxyArchive Ar(Reader, true);
    Ar.ArIsSaveGame = true;
    FSerializedWorldData::StaticStruct()->SerializeItem(Ar, &OutData, nullptr);
}

bool HasRow(const TArray<FMythicSessionRuleValue> &Rows, const FGameplayTag &Rule) {
    return Rows.ContainsByPredicate([&](const FMythicSessionRuleValue &Row) { return Row.Rule == Rule; });
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesRoundTripTest,
    "Mythic.SaveSystem.SessionRulesRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesRoundTripTest::RunTest(const FString &Parameters) {
    const FProperty *SaveField = FindFProperty<FProperty>(FSerializedWorldData::StaticStruct(), TEXT("SessionRules"));
    if (!TestNotNull(TEXT("the world save carries a SessionRules field"), SaveField)) {
        return false;
    }
    TestTrue(TEXT("the SessionRules field is SaveGame, so the save archive keeps it"), SaveField->HasAnyPropertyFlags(CPF_SaveGame));

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    AMythicSessionRulesTestGameState *Source = AMythicSessionRulesTestGameState::Install(World);
    if (!TestNotNull(TEXT("the source GameState installs"), Source)) {
        return false;
    }
    TestTrue(TEXT("friendly fire turns on"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_FRIENDLYFIRE, 1.0f));
    TestTrue(TEXT("PvP turns on"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_PVP, 1.0f));
    TestTrue(TEXT("shared party turns off"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_SHAREDPARTY, 0.0f));

    FSerializedWorldData Written;
    Written.SessionRules = Source->GetPersistentSessionRules();
    TestEqual(TEXT("every changed rule is written"), Written.SessionRules.Num(), 3);

    // A save edited by hand: one value out of range, one tag the table never authored.
    for (FMythicSessionRuleValue &Row : Written.SessionRules) {
        if (Row.Rule == SESSION_RULE_PVP) {
            Row.Value = 9.0f;
        }
    }
    FMythicSessionRuleValue Junk;
    Junk.Rule = GAS_STATE_DEAD;
    Junk.Value = 1.0f;
    Written.SessionRules.Add(Junk);

    TArray<uint8> Bytes;
    WriteWorldData(Written, Bytes);
    FSerializedWorldData Loaded;
    ReadWorldData(Bytes, Loaded);
    TestEqual(TEXT("the archive carries every row back, junk included"), Loaded.SessionRules.Num(), 4);
    TestTrue(TEXT("the archive keeps the rule tags"), HasRow(Loaded.SessionRules, SESSION_RULE_PVP) && HasRow(Loaded.SessionRules, GAS_STATE_DEAD));

    AMythicSessionRulesTestGameState *Restored = AMythicSessionRulesTestGameState::Install(World);
    if (!TestNotNull(TEXT("a fresh GameState installs for the restore"), Restored)) {
        return false;
    }
    TestEqual(TEXT("the fresh GameState starts at the authored PvP default"), Restored->GetSessionRule(SESSION_RULE_PVP), 0.0f, 0.0f);
    TestEqual(TEXT("the fresh GameState starts at the authored shared-party default"), Restored->GetSessionRule(SESSION_RULE_SHAREDPARTY), 1.0f, 0.0f);

    Restored->AuthorityRestoreSessionRules(Loaded.SessionRules);
    TestEqual(TEXT("friendly fire restores"), Restored->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 1.0f, 0.0f);
    TestEqual(TEXT("9.0 clamps to the toggle's 1"), Restored->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    TestEqual(TEXT("shared party restores off"), Restored->GetSessionRule(SESSION_RULE_SHAREDPARTY), 0.0f, 0.0f);
    TestEqual(TEXT("an unauthored tag resolves to 0 after restore"), Restored->GetSessionRule(GAS_STATE_DEAD), 0.0f, 0.0f);
    const TArray<FMythicSessionRuleValue> Persisted = Restored->GetPersistentSessionRules();
    TestEqual(TEXT("the restored table holds only authored rules"), Persisted.Num(), 3);
    TestFalse(TEXT("the unknown tag was dropped"), HasRow(Persisted, GAS_STATE_DEAD));
    TestEqual(TEXT("a restore that changed rows bumps the revision once"), static_cast<int32>(Restored->GetSessionRulesRevision()), 1);

    // A rule that does not persist is neither written nor read, whatever the save file says about it.
    UMythicSessionSettings *Settings = GetMutableDefault<UMythicSessionSettings>();
    const int32 SharedPartyIndex = Settings->Rules.Rules.IndexOfByPredicate(
        [](const FMythicSessionRuleDefinition &Def) { return Def.Id == SESSION_RULE_SHAREDPARTY; });
    if (!TestTrue(TEXT("shared party is an authored rule"), SharedPartyIndex != INDEX_NONE)) {
        return false;
    }
    {
        TGuardValue<bool> SessionOnly(Settings->Rules.Rules[SharedPartyIndex].bPersistsWithWorld, false);
        const TArray<FMythicSessionRuleValue> Withheld = Restored->GetPersistentSessionRules();
        TestEqual(TEXT("a non-persistent rule is not written"), Withheld.Num(), 2);
        TestFalse(TEXT("the withheld row is the non-persistent one"), HasRow(Withheld, SESSION_RULE_SHAREDPARTY));

        AMythicSessionRulesTestGameState *Fresh = AMythicSessionRulesTestGameState::Install(World);
        if (!TestNotNull(TEXT("a third GameState installs"), Fresh)) {
            return false;
        }
        Fresh->AuthorityRestoreSessionRules(Loaded.SessionRules);
        TestEqual(TEXT("a saved row for a non-persistent rule is ignored"), Fresh->GetSessionRule(SESSION_RULE_SHAREDPARTY), 1.0f, 0.0f);
        TestEqual(TEXT("the persistent rules beside it still restore"), Fresh->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 1.0f, 0.0f);

        // The host flips a non-persistent rule before the async world load lands. The restore overlays the live
        // table, so a save that never mentions the rule cannot put it back to its default.
        AMythicSessionRulesTestGameState *Live = AMythicSessionRulesTestGameState::Install(World);
        if (!TestNotNull(TEXT("a fourth GameState installs"), Live)) {
            return false;
        }
        TestTrue(TEXT("shared party turns off live before the restore"), AMythicSessionRulesTestGameState::SetRule(World, SESSION_RULE_SHAREDPARTY, 0.0f));
        const TArray<FMythicSessionRuleValue> WithoutSharedParty = Loaded.SessionRules.FilterByPredicate(
            [](const FMythicSessionRuleValue &Row) { return Row.Rule != SESSION_RULE_SHAREDPARTY; });
        TestFalse(TEXT("the restored save carries no shared-party row"), HasRow(WithoutSharedParty, SESSION_RULE_SHAREDPARTY));
        Live->AuthorityRestoreSessionRules(WithoutSharedParty);
        TestEqual(TEXT("the live non-persistent value survives the restore"), Live->GetSessionRule(SESSION_RULE_SHAREDPARTY), 0.0f, 0.0f);
        TestEqual(TEXT("friendly fire restores beside the surviving live value"), Live->GetSessionRule(SESSION_RULE_FRIENDLYFIRE), 1.0f, 0.0f);
        TestEqual(TEXT("PvP restores beside the surviving live value"), Live->GetSessionRule(SESSION_RULE_PVP), 1.0f, 0.0f);
    }

    AddInfo(FString::Printf(TEXT("3 rules round-tripped through %d bytes; 1 unknown tag dropped, 1 value clamped, 1 non-persistent row withheld, 1 live value kept through a restore"),
                            Bytes.Num()));
    return true;
}

#endif
