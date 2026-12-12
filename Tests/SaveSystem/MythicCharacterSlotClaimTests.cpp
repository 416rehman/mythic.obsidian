#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicSessionSettings.h"
#include "UObject/StrongObjectPtr.h"

#include "Player/MythicPlayerState.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"

namespace {
using EClaim = FMythicCharacterSlotClaims::EClaimResult;
using FLoadOutcome = TSharedRef<TOptional<EMythicCharacterLoadResult>>;

FMythicCharacterLoadComplete RecordLoad(const FLoadOutcome &Outcome) {
    return FMythicCharacterLoadComplete::CreateLambda([Outcome](const EMythicCharacterLoadResult Result) {
        *Outcome = Result;
    });
}

bool LoadEnded(const FLoadOutcome &Outcome, const EMythicCharacterLoadResult Expected) {
    return Outcome->IsSet() && Outcome->GetValue() == Expected;
}

/** Asks for a durable save and reports whether it was admitted; a refusal also answers its completion at once. */
bool AdmitsSave(FAutomationTestBase &Test, UMythicSaveGameSubsystem &SaveSystem, AActor *Source,
                const FString &Slot) {
    const TSharedRef<bool> bRefusalAnswered = MakeShared<bool>(false);
    FGuid Operation;
    const bool bAdmitted = SaveSystem.RequestDurableCharacterSave(
        Source, Slot, FMythicDurableCharacterSaveComplete::CreateLambda(
            [bRefusalAnswered](const FMythicDurableCharacterSaveResult &Result) {
                *bRefusalAnswered = !Result.bSuccess;
            }), Operation);
    if (!bAdmitted) {
        Test.TestTrue(TEXT("a refused save answers its completion at once"), *bRefusalAnswered);
    }
    return bAdmitted;
}

/** A real new character, restamped as another build's schema; the load decides on the version before the checksum. */
bool WriteCharacterFromBuild(UMythicSaveGameSubsystem &SaveSystem, const FString &Slot, const int32 DataVersion) {
    if (SaveSystem.CreateNewCharacter(FString(), FString(), false, Slot) != Slot) {
        return false;
    }
    UMythicSaveGame *Save = Cast<UMythicSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
    if (!Save) {
        return false;
    }
    Save->CharacterData.DataVersion = DataVersion;
    return UGameplayStatics::SaveGameToSlot(Save, Slot, 0);
}

int32 ReadSchemaVersion(const FString &Slot) {
    const UMythicSaveGame *Save = Cast<UMythicSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
    return Save ? Save->CharacterData.DataVersion : INDEX_NONE;
}

/** Waits for every character load and write the save system started, runs the checks, then deletes the test slots. */
class FAfterCharacterLoads final : public IAutomationLatentCommand {
public:
    FAfterCharacterLoads(FAutomationTestBase *InTest, UGameInstance *InGame, TArray<FString> InSlots,
                         TFunction<void()> InChecks)
        : Test(InTest), Game(InGame), Slots(MoveTemp(InSlots)), Checks(MoveTemp(InChecks)) {
    }

    virtual bool Update() override {
        UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
        if (SaveSystem->GetPendingLoadCount() > 0 || SaveSystem->GetInFlightSaveCount() > 0) {
            if (FPlatformTime::Seconds() < Deadline) {
                return false;
            }
            Test->AddError(TEXT("the character loads did not finish within 10 seconds"));
        }
        else {
            Checks();
        }
        for (const FString &Slot : Slots) {
            SaveSystem->DeleteCharacter(Slot);
        }
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }

private:
    FAutomationTestBase *Test;
    TStrongObjectPtr<UGameInstance> Game;
    TArray<FString> Slots;
    TFunction<void()> Checks;
    double Deadline = FPlatformTime::Seconds() + 10.0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotOneCharacterOnePlayerTest,
    "Mythic.SaveSystem.CharacterSlot.OneCharacterOnePlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotOneCharacterOnePlayerTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    APlayerState *First = World->SpawnActor<APlayerState>();
    APlayerState *Second = World->SpawnActor<APlayerState>();
    APlayerState *Third = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("first player"), First) || !TestNotNull(TEXT("second player"), Second)
        || !TestNotNull(TEXT("third player"), Third)) {
        return false;
    }

    // Two clients signed in to one account resolve to the same slot; only one of them may play it.
    const FString Shared = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("SameAccount"));
    const FString Other = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("OtherAccount"));
    FMythicCharacterSlotClaims Claims;

    TestTrue(TEXT("the first login claims the character"), Claims.BeginLoad(Shared, First) == EClaim::Claimed);
    TestTrue(TEXT("a second load of a loading character is never queued"),
             Claims.BeginLoad(Shared, Second) == EClaim::AlreadyLoading);
    TestTrue(TEXT("the loading character is in play for the second login"), Claims.IsHeldByAnother(Shared, Second));
    TestFalse(TEXT("the loading character is not in play for its own player"), Claims.IsHeldByAnother(Shared, First));
    TestTrue(TEXT("the load is pending for the first player"), Claims.IsLoadingFor(First));
    TestFalse(TEXT("no load is pending for the refused player"), Claims.IsLoadingFor(Second));
    TestFalse(TEXT("nothing may save a character while it loads"), Claims.IsLoadedBy(Shared, First));

    Claims.EndLoad(Shared, true);
    TestTrue(TEXT("the loaded player may save its character"), Claims.IsLoadedBy(Shared, First));
    TestFalse(TEXT("another player may not save over it"), Claims.IsLoadedBy(Shared, Second));
    TestTrue(TEXT("a loaded character refuses a second player"),
             Claims.BeginLoad(Shared, Second) == EClaim::HeldByAnotherPlayer);
    TestTrue(TEXT("a player never plays two characters"),
             Claims.BeginLoad(Other, First) == EClaim::PlayerHoldsAnotherCharacter);
    TestEqual(TEXT("the player resolves to the character it holds"), Claims.FindSlotHeldBy(First), Shared);

    TestTrue(TEXT("a player may reload its own character"), Claims.BeginLoad(Shared, First) == EClaim::Claimed);
    Claims.EndLoad(Shared, false);
    TestTrue(TEXT("a failed reload keeps the character with its player"), Claims.IsLoadedBy(Shared, First));

    World->DestroyActor(First);
    TestFalse(TEXT("a player who left no longer holds the character"), Claims.IsHeldByAnother(Shared, Second));
    TestTrue(TEXT("the character is free for the next login"), Claims.BeginLoad(Shared, Second) == EClaim::Claimed);
    Claims.EndLoad(Shared, false);
    TestFalse(TEXT("a failed first load releases the character"), Claims.IsHeldByAnother(Shared, Third));
    TestTrue(TEXT("the failed player holds nothing"), Claims.FindSlotHeldBy(Second).IsEmpty());

    TestTrue(TEXT("a third player claims the character"), Claims.BeginLoad(Shared, Third) == EClaim::Claimed);
    World->DestroyActor(Third);
    TestTrue(TEXT("a load in flight keeps the character after its player leaves"),
             Claims.BeginLoad(Shared, Second) == EClaim::AlreadyLoading);
    Claims.EndLoad(Shared, false);
    TestTrue(TEXT("the finished load frees the character"), Claims.BeginLoad(Shared, Second) == EClaim::Claimed);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotHandOverTest,
    "Mythic.SaveSystem.CharacterSlot.HandOver",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotHandOverTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    APlayerState *Earlier = World->SpawnActor<APlayerState>();
    APlayerState *Newer = World->SpawnActor<APlayerState>();
    APlayerState *Third = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("earlier player"), Earlier) || !TestNotNull(TEXT("newer player"), Newer)
        || !TestNotNull(TEXT("third player"), Third)) {
        return false;
    }

    const FString Shared = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("SameAccount"));
    const FString Other = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("OtherAccount"));
    FMythicCharacterSlotClaims Claims;
    TestFalse(TEXT("a character nobody plays is not handed over"), Claims.HandOver(Shared, Newer));
    Claims.BeginLoad(Shared, Earlier);
    TestFalse(TEXT("a character still loading is not handed over"), Claims.HandOver(Shared, Newer));
    Claims.EndLoad(Shared, true);

    TestFalse(TEXT("a character is not handed to no one"), Claims.HandOver(Shared, nullptr));
    TestFalse(TEXT("a player is not handed its own character"), Claims.HandOver(Shared, Earlier));
    Claims.BeginLoad(Other, Newer);
    TestFalse(TEXT("a player loading another character is not handed this one"), Claims.HandOver(Shared, Newer));
    Claims.EndLoad(Other, false);

    TestTrue(TEXT("the newer player is handed the character"), Claims.HandOver(Shared, Newer));
    TestTrue(TEXT("the handover waits on the earlier player"), Claims.IsHandingOver(Shared));
    TestFalse(TEXT("a character is handed over once"), Claims.HandOver(Shared, Third));
    TestTrue(TEXT("the earlier player may still write it"), Claims.IsLoadedBy(Shared, Earlier));
    TestFalse(TEXT("the newer player may not write it before loading it"), Claims.IsLoadedBy(Shared, Newer));
    TestTrue(TEXT("a third player finds it in play"), Claims.BeginLoad(Shared, Third) == EClaim::HeldByAnotherPlayer);
    TestTrue(TEXT("the earlier player cannot load it back"),
             Claims.BeginLoad(Shared, Earlier) == EClaim::HeldByAnotherPlayer);

    TestTrue(TEXT("the newer player loads it"), Claims.BeginLoad(Shared, Newer) == EClaim::Claimed);
    Claims.Release(Shared, Newer);
    TestTrue(TEXT("a player's release leaves its own load in flight"), Claims.IsLoadingFor(Newer));
    Claims.Release(Shared, Earlier);
    TestFalse(TEXT("the earlier player's release ends the handover"), Claims.IsHandingOver(Shared));
    TestFalse(TEXT("and with it the earlier player's right to write"), Claims.IsLoadedBy(Shared, Earlier));
    Claims.EndLoad(Shared, true);
    TestTrue(TEXT("the newer player holds the loaded character"), Claims.IsLoadedBy(Shared, Newer));

    Claims.Release(Shared, Third);
    TestTrue(TEXT("a player that does not hold the character cannot release it"), Claims.IsLoadedBy(Shared, Newer));
    Claims.Release(Shared, Newer);
    TestFalse(TEXT("a release frees the character"), Claims.IsHeldByAnother(Shared, Third));

    Claims.BeginLoad(Shared, Third);
    Claims.EndLoad(Shared, true);
    TestTrue(TEXT("the character is handed on again"), Claims.HandOver(Shared, Newer));
    Claims.BeginLoad(Shared, Newer);
    Claims.EndLoad(Shared, false);
    TestTrue(TEXT("a failed load leaves the character with the player it was taken from"),
             Claims.IsLoadedBy(Shared, Third) && Claims.IsHeldByAnother(Shared, Earlier));
    TestTrue(TEXT("the failed player holds nothing"), Claims.FindSlotHeldBy(Newer).IsEmpty());
    World->DestroyActor(Third);
    TestFalse(TEXT("a player that left without releasing ends the handover"), Claims.IsHandingOver(Shared));
    TestTrue(TEXT("the character is free for the next login"), Claims.BeginLoad(Shared, Earlier) == EClaim::Claimed);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotGuestResolutionTest,
    "Mythic.SaveSystem.CharacterSlot.GuestResolution",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotGuestResolutionTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    APlayerState *First = World->SpawnActor<APlayerState>();
    APlayerState *Second = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("first guest"), First) || !TestNotNull(TEXT("second guest"), Second)) {
        return false;
    }
    TestFalse(TEXT("the guests connect without a net id"), First->GetUniqueId().IsValid() || Second->GetUniqueId().IsValid());

    FMythicCharacterSlotClaims Claims;
    TestEqual(TEXT("resolving no player resolves no slot"),
              UMythicSaveGameSubsystem::ResolveCharacterSlot(nullptr, Claims), FString());

    const FString FirstSlot = UMythicSaveGameSubsystem::ResolveCharacterSlot(First, Claims);
    TestEqual(TEXT("the first guest takes the lowest guest slot"), FirstSlot,
              UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(0));
    TestTrue(TEXT("the first guest claims it"), Claims.BeginLoad(FirstSlot, First) == EClaim::Claimed);

    const FString SecondSlot = UMythicSaveGameSubsystem::ResolveCharacterSlot(Second, Claims);
    TestNotEqual(TEXT("two connections without a net id never share a slot"), SecondSlot, FirstSlot);
    TestEqual(TEXT("the second guest takes the next guest slot"), SecondSlot,
              UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(1));
    TestTrue(TEXT("the second guest claims it"), Claims.BeginLoad(SecondSlot, Second) == EClaim::Claimed);
    TestEqual(TEXT("a guest keeps resolving to the slot it is loading"),
              UMythicSaveGameSubsystem::ResolveCharacterSlot(First, Claims), FirstSlot);

    Claims.EndLoad(FirstSlot, true);
    Claims.EndLoad(SecondSlot, true);
    World->DestroyActor(First);
    APlayerState *Returning = World->SpawnActor<APlayerState>();
    if (!TestNotNull(TEXT("returning guest"), Returning)) {
        return false;
    }
    TestEqual(TEXT("a freed guest slot is reused, so guests do not add a save file per visit"),
              UMythicSaveGameSubsystem::ResolveCharacterSlot(Returning, Claims), FirstSlot);

    AMythicPlayerState *Loaded = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("loaded player"), Loaded)) {
        return false;
    }
    Loaded->SetPersistentCharacterId(TEXT("Character_Loaded"));
    TestEqual(TEXT("a loaded player resolves to its own character"),
              UMythicSaveGameSubsystem::ResolveCharacterSlot(Loaded, Claims), FString(TEXT("Character_Loaded")));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotSchemaCheckTest,
    "Mythic.SaveSystem.CharacterSlot.SchemaCheck",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotSchemaCheckTest::RunTest(const FString &Parameters) {
    FSerializedCharacterData Data;
    Data.DataVersion = CurrentCharacterSaveVersion;
    Data.PlayerEntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    FString Error;
    TestTrue(TEXT("a current save with an identity passes"),
             UMythicSaveGameSubsystem::ValidateCharacterSchema(Data, Error));

    FSerializedCharacterData Outdated = Data;
    Outdated.DataVersion = CurrentCharacterSaveVersion - 1;
    TestFalse(TEXT("a save from another schema fails"),
              UMythicSaveGameSubsystem::ValidateCharacterSchema(Outdated, Error));
    TestFalse(TEXT("full validation refuses it too"), UMythicSaveGameSubsystem::ValidateCharacterData(Outdated, Error));

    FSerializedCharacterData Anonymous = Data;
    Anonymous.PlayerEntityId = FMythicEntityId();
    TestFalse(TEXT("a save without an identity fails"),
              UMythicSaveGameSubsystem::ValidateCharacterSchema(Anonymous, Error));

    FSerializedCharacterData WrongDomain = Data;
    WrongDomain.PlayerEntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    TestFalse(TEXT("a save whose identity is not a player character fails"),
              UMythicSaveGameSubsystem::ValidateCharacterSchema(WrongDomain, Error));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotLoadGateTest,
    "Mythic.SaveSystem.CharacterSlot.LoadGate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotLoadGateTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    APlayerController *FirstController = World->SpawnActor<APlayerController>();
    AMythicPlayerState *First = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerState *Second = World->SpawnActor<AMythicPlayerState>();
    APawn *FirstPawn = World->SpawnActor<APawn>();
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("first controller"), FirstController)
        || !TestNotNull(TEXT("first player"), First) || !TestNotNull(TEXT("second player"), Second)
        || !TestNotNull(TEXT("first pawn"), FirstPawn)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    // The controller and pawn both lead to the first player. The PlayerState has no owner, so the load restores it
    // alone, as Mythic.SaveSystem.CharacterName does.
    FirstController->PlayerState = First;
    FirstPawn->SetPlayerState(First);

    // Two clients signed in to one account resolve to its one slot.
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationLoadGate"));
    SaveSystem->CreateNewCharacter(FString(), FString(), false, Slot);

    AddExpectedMessagePlain(TEXT("carries no character identity"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessagePlain(TEXT("LoadCharacter: refused"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessagePlain(TEXT("so it may not write it"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 3);

    const FLoadOutcome PawnLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
    TestFalse(TEXT("a pawn never stands for its player, so it cannot load a character"),
              SaveSystem->RequestCharacterLoad(FirstPawn, Slot, RecordLoad(PawnLoad)));
    TestTrue(TEXT("the pawn's refusal answers at once"), LoadEnded(PawnLoad, EMythicCharacterLoadResult::Failed));

    const FLoadOutcome FirstLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
    TestTrue(TEXT("the first login starts loading the character"),
             SaveSystem->RequestCharacterLoad(First, Slot, RecordLoad(FirstLoad)));
    TestFalse(TEXT("the load has not finished yet"), FirstLoad->IsSet());

    const FLoadOutcome SecondLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
    TestFalse(TEXT("a second login is refused, never queued behind the first"),
              SaveSystem->RequestCharacterLoad(Second, Slot, RecordLoad(SecondLoad)));
    TestTrue(TEXT("the second login hears at once that the character is in play"),
             LoadEnded(SecondLoad, EMythicCharacterLoadResult::AlreadyInPlay));
    TestEqual(TEXT("only the first load is pending"), SaveSystem->GetPendingLoadCount(), 1);

    TestTrue(TEXT("the first player's controller sees its load pending"), SaveSystem->IsCharacterLoadPending(FirstController));
    TestFalse(TEXT("the refused player has no load pending"), SaveSystem->IsCharacterLoadPending(Second));
    TestFalse(TEXT("a pawn reports no load of its own"), SaveSystem->IsCharacterLoadPending(FirstPawn));

    TestFalse(TEXT("another player may not write the character"), AdmitsSave(*this, *SaveSystem, Second, Slot));
    TestFalse(TEXT("nothing writes a character while it loads"), AdmitsSave(*this, *SaveSystem, FirstController, Slot));

    ADD_LATENT_AUTOMATION_COMMAND(FAfterCharacterLoads(this, Game, {Slot}, [this, SaveSystem, First, Second, FirstPawn,
                                                                            Slot, FirstLoad]() {
        if (!TestTrue(TEXT("the first player's character loads"), LoadEnded(FirstLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        TestEqual(TEXT("the first player holds the character"), First->GetPersistentCharacterId(), Slot);
        TestTrue(TEXT("the first player has an identity"), First->GetPersistentEntityId().IsValid());
        TestEqual(TEXT("the first player resolves to its character"), SaveSystem->ResolveCharacterSlotForPlayer(First), Slot);

        const FLoadOutcome LateLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
        TestFalse(TEXT("a loaded character refuses a second player"),
                  SaveSystem->RequestCharacterLoad(Second, Slot, RecordLoad(LateLoad)));
        TestTrue(TEXT("the late login hears that the character is in play"),
                 LoadEnded(LateLoad, EMythicCharacterLoadResult::AlreadyInPlay));
        TestFalse(TEXT("another player still may not write it"), AdmitsSave(*this, *SaveSystem, Second, Slot));
        TestFalse(TEXT("a pawn carrying the player's state still may not write it"),
                  AdmitsSave(*this, *SaveSystem, FirstPawn, Slot));
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterSlotSchemaReplacementTest,
    "Mythic.SaveSystem.CharacterSlot.SchemaReplacement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterSlotSchemaReplacementTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    AMythicPlayerState *Returning = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerState *FromNewerBuild = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("returning player"), Returning)
        || !TestNotNull(TEXT("player from a newer build"), FromNewerBuild)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    const FString Older = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationOlderSchema"));
    const FString Newer = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationNewerSchema"));
    // An earlier run's characters go first, so each slot starts from a fresh character.
    SaveSystem->DeleteCharacter(Older);
    SaveSystem->DeleteCharacter(Newer);
    if (!TestTrue(TEXT("an older-schema save is written"), WriteCharacterFromBuild(*SaveSystem, Older, CurrentCharacterSaveVersion - 1))
        || !TestTrue(TEXT("a newer-schema save is written"), WriteCharacterFromBuild(*SaveSystem, Newer, CurrentCharacterSaveVersion + 1))) {
        SaveSystem->DeleteCharacter(Older);
        SaveSystem->DeleteCharacter(Newer);
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    AddExpectedMessagePlain(TEXT("replacing it with a new character"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 1);
    AddExpectedMessagePlain(TEXT("was written by a newer build"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 1);

    const FLoadOutcome OlderLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
    const FLoadOutcome NewerLoad = MakeShared<TOptional<EMythicCharacterLoadResult>>();
    TestTrue(TEXT("the older save starts loading"), SaveSystem->RequestCharacterLoad(Returning, Older, RecordLoad(OlderLoad)));
    TestTrue(TEXT("the newer save starts loading"),
             SaveSystem->RequestCharacterLoad(FromNewerBuild, Newer, RecordLoad(NewerLoad)));

    ADD_LATENT_AUTOMATION_COMMAND(FAfterCharacterLoads(this, Game, {Older, Newer}, [this, Returning, FromNewerBuild,
                                                                                    Older, Newer, OlderLoad, NewerLoad]() {
        TestTrue(TEXT("an older save is replaced and the new character loads"),
                 LoadEnded(OlderLoad, EMythicCharacterLoadResult::Loaded));
        TestTrue(TEXT("the replacement gives the player an identity"), Returning->GetPersistentEntityId().IsValid());
        TestEqual(TEXT("the replacement keeps the unnamed player name"), Returning->GetPlayerName(),
                  GetDefault<UMythicSessionSettings>()->UnnamedPlayerName.ToString());
        TestEqual(TEXT("the replacement is on disk in the current schema"), ReadSchemaVersion(Older),
                  CurrentCharacterSaveVersion);

        TestTrue(TEXT("a newer build's save fails to load"), LoadEnded(NewerLoad, EMythicCharacterLoadResult::Failed));
        TestFalse(TEXT("the player gets no identity from it"), FromNewerBuild->GetPersistentEntityId().IsValid());
        TestEqual(TEXT("a newer build's save is left on disk untouched"), ReadSchemaVersion(Newer),
                  CurrentCharacterSaveVersion + 1);
    }));
    return true;
}

#endif
