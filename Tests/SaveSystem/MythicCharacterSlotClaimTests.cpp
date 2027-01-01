#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicGuestProof.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/OnlineReplStructs.h"
#include "OnlineSubsystemNames.h"
#include "OnlineSubsystemTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassNavigationProcessors.h"
#include "MassNavigationSubsystem.h"
#include "MassProcessingContext.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "Settings/MythicSessionSettings.h"
#include "UObject/StrongObjectPtr.h"

#include "GameModes/MythicGameMode.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Serialization/MemoryWriter.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/SaveSystem/MythicSlotFrameFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Translators/MassCharacterMovementTranslators.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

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

/** Write a valid envelope carrying the requested character schema. */
bool WriteCharacterFromBuild(UMythicSaveGameSubsystem &SaveSystem, const FString &Slot, const int32 DataVersion) {
    if (SaveSystem.CreateNewCharacter(FString(), FString(), false, Slot) != Slot) {
        return false;
    }
    UMythicSaveGame *Save = FMythicSlotFrameFixture::Read(Slot);
    if (!Save) {
        return false;
    }
    Save->CharacterData.DataVersion = DataVersion;
    return FMythicSlotFrameFixture::Write(*Save, Slot);
}

int32 ReadSchemaVersion(const FString &Slot) {
    const UMythicSaveGame *Save = FMythicSlotFrameFixture::Read(Slot);
    return Save ? Save->CharacterData.DataVersion : INDEX_NONE;
}

/** Waits for every character load and write the save system started, runs the checks, then deletes the test slots. */
class FAfterCharacterLoads final : public IAutomationLatentCommand {
public:
    FAfterCharacterLoads(FAutomationTestBase *InTest, UGameInstance *InGame, TArray<FString> InSlots,
                         TFunction<void()> InChecks, const UMythicItemizationDataRegistrySubsystem *InRegistry = nullptr)
        : Test(InTest), Game(InGame), Slots(MoveTemp(InSlots)), Checks(MoveTemp(InChecks)), Registry(InRegistry) {
    }

    virtual bool Update() override {
        UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
        // Possession can finish while proficiency restoration still awaits the game's Stat Definitions.
        const bool bWaitingForStats = Registry && !Registry->IsCoreSemanticReady();
        if (bWaitingForStats || SaveSystem->GetPendingLoadCount() > 0 || SaveSystem->GetInFlightSaveCount() > 0) {
            if (FPlatformTime::Seconds() < Deadline) {
                return false;
            }
            Test->AddError(bWaitingForStats ? TEXT("Stat Definitions did not load within 10 seconds")
                                            : TEXT("the character loads did not finish within 10 seconds"));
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
    const UMythicItemizationDataRegistrySubsystem *Registry;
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
    Claims.Release(Shared, Newer);
    TestFalse(TEXT("a refused login cancels a handover before its load"), Claims.IsHandingOver(Shared));
    TestTrue(TEXT("the earlier player retains the loaded character"), Claims.FindLoadedHolder(Shared) == Earlier);
    TestTrue(TEXT("a third player still cannot load it"), Claims.BeginLoad(Shared, Third) == EClaim::HeldByAnotherPlayer);
    TestTrue(TEXT("a later login can retry the handover"), Claims.HandOver(Shared, Newer));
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

    const FString A = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir());
    const FString B = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir());
    ON_SCOPE_EXIT {
        IFileManager::Get().Delete(*A);
        IFileManager::Get().Delete(*B);
    };
    const FGuid FirstChallenge = FMythicGuestProof::Challenge();
    const FGuid SecondChallenge = FMythicGuestProof::Challenge();
    FMythicGuestProof Proof = FMythicGuestProof::Sign(FirstChallenge, A);
    const FGuid FirstId = Proof.Verify(FirstChallenge);
    TestTrue(TEXT("the signed challenge proves the local profile"), FirstId.IsValid());
    TestFalse(TEXT("another connection cannot replay the reply"), Proof.Verify(SecondChallenge).IsValid());
    auto Invalid = Proof;
    FMemory::Memzero(Invalid.PublicKey);
    TestFalse(TEXT("a signature requires a valid public point"), Invalid.Verify(FirstChallenge).IsValid());
    Invalid = Proof;
    Invalid.Length = sizeof(Invalid.Signature) + 1;
    TestFalse(TEXT("a length outside the wire field is invalid"), Invalid.Verify(FirstChallenge).IsValid());
    Proof.Signature[0] ^= 1;
    TestFalse(TEXT("a changed signature is refused"), Proof.Verify(FirstChallenge).IsValid());
    TestFalse(TEXT("an empty reply cannot open a character"), FMythicGuestProof{}.Verify(FirstChallenge).IsValid());

    const FString FirstSlot = UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(FirstId);
    TestTrue(TEXT("the first guest claims it"), Claims.BeginLoad(FirstSlot, First) == EClaim::Claimed);
    const FGuid SecondId = FMythicGuestProof::Sign(SecondChallenge, B).Verify(SecondChallenge);
    const FString SecondSlot = UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(SecondId);
    TestTrue(TEXT("a separate profile proves its own key"), SecondId.IsValid());
    TestNotEqual(TEXT("two connections without a net id never share a slot"), SecondSlot, FirstSlot);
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
    TestTrue(TEXT("a new connection cannot take an idle guest slot"),
             UMythicSaveGameSubsystem::ResolveCharacterSlot(Returning, Claims).IsEmpty());
    const FUniqueNetIdRef Local = FUniqueNetIdString::Create(FString(TEXT("new-connection")), NULL_SUBSYSTEM);
    Returning->SetUniqueId(FUniqueNetIdRepl(Local));
    TestFalse(TEXT("LAN discovery does not sign in an account"), UMythicSaveGameSubsystem::HasAccount(Returning->GetUniqueId()));
    TestTrue(TEXT("a new LAN connection must still prove the visiting profile"),
             UMythicSaveGameSubsystem::ResolveCharacterSlot(Returning, Claims).IsEmpty());
    const FGuid Rejoin = FMythicGuestProof::Challenge();
    const FGuid Restored = FMythicGuestProof::Sign(Rejoin, A).Verify(Rejoin);
    TestEqual(TEXT("the returning guest opens its own slot"), Restored, FirstId);
    const FUniqueNetIdRef Account = FUniqueNetIdString::Create(FString(TEXT("new-connection")), TEXT("TestAccount"));
    Returning->SetUniqueId(FUniqueNetIdRepl(Account));
    TestTrue(TEXT("the account service identifies a player"), UMythicSaveGameSubsystem::HasAccount(Returning->GetUniqueId()));
    TestEqual(TEXT("an account uses its own save even with the same id string"),
              UMythicSaveGameSubsystem::ResolveCharacterSlot(Returning, Claims),
              UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(Account->ToString()));
    TestTrue(TEXT("a broken guest profile can be written"), FFileHelper::SaveStringToFile(TEXT("broken"), *A));
    TestFalse(TEXT("corrupt profiles are never replaced silently"), FMythicGuestProof::Sign(Rejoin, A).Verify(Rejoin).IsValid());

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
    FMythicMenuLoginTest,
    "Mythic.SaveSystem.CharacterSlot.MenuNeedsNoCharacter",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMenuLoginTest::RunTest(const FString &Parameters) {
    const FString ShippedMenu = UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Client);
    ON_SCOPE_EXIT { UGameMapsSettings::SetGameDefaultMap(ShippedMenu); };
    UPackage *Package = CreatePackage(TEXT("/Temp/MythicMenuLoginTest"));
    UGameMapsSettings::SetGameDefaultMap(Package->GetName() + TEXT(".Menu"));

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone(TEXT("Menu"), Package);
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("the shipped game mode opens a menu"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Mode = World->GetAuthGameMode<AMythicGameMode>();
    auto *Player = World->SpawnActor<AMythicPlayerController>(Mode->PlayerControllerClass);
    Player->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    Player->PlayerState = World->SpawnActor<APlayerState>();

    int32 Logins = 0;
    const FDelegateHandle LoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddLambda(
        [&Logins, Mode](AGameModeBase *Source, APlayerController *) { Logins += Source == Mode; });
    Mode->OnPostLogin(Player);
    FGameModeEvents::OnGameModePostLoginEvent().Remove(LoginHandle);
    TestEqual(TEXT("the player enters the menu"), Logins, 1);
    TestFalse(TEXT("nobody is refused for having no character there"), Player->PlayerState->IsOnlyASpectator());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterLoginPossessionTest,
    "Mythic.SaveSystem.CharacterSlot.LoginPossession",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterLoginPossessionTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    UMythicSaveGameSubsystem *Saves = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    const auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    AMythicGameMode *Mode = World->GetAuthGameMode<AMythicGameMode>();
    if (!TestNotNull(TEXT("shipped game mode"), Mode)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    auto *Player = World->SpawnActor<AMythicPlayerController>(Mode->PlayerControllerClass);
    auto *Refused = World->SpawnActor<AMythicPlayerController>(Mode->PlayerControllerClass);
    AMythicPlayerState *State = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerState *RefusedState = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("save system"), Saves)
        || !TestNotNull(TEXT("itemization data registry"), Registry)
        || !TestNotNull(TEXT("player start"), World->SpawnActor<APlayerStart>())
        || !TestNotNull(TEXT("player controller"), Player) || !TestNotNull(TEXT("player state"), State)
        || !TestNotNull(TEXT("second controller"), Refused) || !TestNotNull(TEXT("second state"), RefusedState)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    const FString Slot = Saves->CreateNewCharacter(FString(), FString(), false);
    const FString Newer = FGuid::NewGuid().ToString();
    if (!TestFalse(TEXT("a new character is written"), Slot.IsEmpty())
        || !TestTrue(TEXT("a newer schema is written"), WriteCharacterFromBuild(*Saves, Newer, CurrentCharacterSaveVersion + 1))) {
        Saves->DeleteCharacter(Slot);
        Saves->DeleteCharacter(Newer);
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    AddExpectedMessagePlain(TEXT("was written by a newer build"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 1);
    AddExpectedMessagePlain(TEXT("login refused for"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 1);
    const TSharedRef<int32> Logins = MakeShared<int32>(0);
    const FDelegateHandle LoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddWeakLambda(Mode,
        [this, Mode, State, Player, Logins](AGameModeBase *Source, APlayerController *Controller) {
            if (Source == Mode) {
                ++*Logins;
                TestTrue(TEXT("Blueprint login sees only the identified player"),
                         Controller == Player && State->GetPersistentEntityId().IsValid());
            }
        });
    auto Join = [this, Mode](AMythicPlayerController *Controller, AMythicPlayerState *PS, const FString &SelectedSlot) {
        Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        Controller->PlayerState = PS;
        PS->SetOwner(Controller);
        PS->SetPersistentCharacterId(SelectedSlot);
        Mode->OnPostLogin(Controller);
        Mode->HandleStartingNewPlayer(Controller);
        Mode->RestartPlayer(Controller);
        TestNull(TEXT("no pawn before identity, even after a second restart request"), Controller->GetPawn());
    };
    Join(Player, State, Slot);
    Join(Refused, RefusedState, Newer);

    ADD_LATENT_AUTOMATION_COMMAND(FAfterCharacterLoads(this, Game, {Slot, Newer}, [this, Mode, Player, State, Refused,
                                                                    RefusedState, Saves, Slot, Logins, LoginHandle]() {
        FGameModeEvents::OnGameModePostLoginEvent().Remove(LoginHandle);
        TestEqual(TEXT("only the accepted login fires the spawn event, once"), *Logins, 1);
        TestTrue(TEXT("the player owns its character"), Saves->IsCharacterLoadedBy(Slot, State));
        const auto *OnDisk = FMythicSlotFrameFixture::Read(Slot);
        TestTrue(TEXT("the first playable login commits its inventory and receipt before possession"),
                 OnDisk && !OnDisk->CharacterData.bStartingLoadoutPending && !OnDisk->CharacterData.Inventories.IsEmpty());
        TestTrue(TEXT("a failed local login stays out of play"), RefusedState->IsOnlyASpectator());
        Mode->RestartPlayer(Refused);
        TestNull(TEXT("restart cannot bypass the refusal"), Refused->GetPawn());
        AMythicCharacter_Player *Pawn = Cast<AMythicCharacter_Player>(Player->GetPawn());
        if (!TestNotNull(TEXT("the loaded player possesses a pawn"), Pawn)) {
            return;
        }
        auto *Presentation = Pawn->GetEntityPresentationComponent_Implementation();
        if (!TestTrue(TEXT("the pawn presents the player's identity"), Presentation
                 && Presentation->GetPublicIdentitySnapshot().IsActive()
                 && Presentation->GetAuthorityEntityId() == State->GetPersistentEntityId())) {
            return;
        }
        TestTrue(TEXT("the player's avatar is the possessed pawn"), State->GetCombatComponent()->GetAvatarActor() == Pawn);
        TestFalse(TEXT("the restart callback is released"), State->OnPersistentEntityIdentityReady().IsBoundToObject(Mode));

        UWorld *PlayerWorld = Pawn->GetWorld();
        {
            const MythicSessionFixture::FNetworkFrame BetweenFrames(*PlayerWorld->GetGameState<AMythicGameState>());
            auto *Living = PlayerWorld->GetSubsystem<UMythicLivingWorldSubsystem>();
            TArray<uint8> Saved;
            FMemoryWriter Writer(Saved);
            Living->SaveLivingWorld(Writer);
            FName Problem;
            TestTrue(TEXT("a world saved between frames with a player online can be loaded"),
                     !Writer.IsError() && Living->PreflightLoadLivingWorld(Saved, Problem));
        }
        auto *Mass = PlayerWorld->GetSubsystem<UMassEntitySubsystem>();
        auto *Players = PlayerWorld->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        auto *Navigation = PlayerWorld->GetSubsystem<UMassNavigationSubsystem>();
        if (!TestNotNull(TEXT("Mass"), Mass) || !TestNotNull(TEXT("player registry"), Players)
            || !TestNotNull(TEXT("navigation grid"), Navigation)) {
            return;
        }
        auto &Manager = Mass->GetMutableEntityManager();
        const auto Instance = Presentation->GetPublicIdentitySnapshot().Instance;
        const auto Entity = Players->FindPlayerEntity(Instance);
        if (!TestTrue(TEXT("the player enters Mass"), Manager.IsEntityActive(Entity))) {
            return;
        }
        TestTrue(TEXT("the Mass obstacle has the saved identity"),
                 Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == State->GetPersistentEntityId());
        auto *Vitals = UMythicLifeComponent::FindHealthComponent(Pawn);
        const auto *Values = Manager.GetFragmentDataPtr<FMythicPlayerValuesFragment>(Entity);
        if (!TestTrue(TEXT("possession registers the starting balance on the player's Mass entity"),
                      Vitals && Values && Values->Stamina.Maximum > 0.f && Values->Stamina == Vitals->GetStaminaSample())) {
            return;
        }
        auto &System = *State->GetCombatComponent();
        const auto Stats = Values->CombatStats;
        const FMythicStat Key = STAT_OUTGOING_DAMAGE_MULTIPLIER;
        FMythicAbilityActionSource Launched;
        float Initial = 0.f;
        if (!TestTrue(TEXT("the skill takes its rules from the possessed player's Mass entity"),
                      Stats && Stats == System.GetStats()
                      && Stats->Read(Key, {}, {}, Initial) && Launched.CaptureCombatStats(*Stats))) return;
        TestTrue(TEXT("possession uses the inventory's committed gear on Mass"),
                 Stats->Equipment && Stats->Equipment->IsReady());
        const float Base = System.GetStatBase(Key);
        System.SetStatBase(Key, Base + .25f);
        float Current = 0.f;
        TestTrue(TEXT("the next contact sees the new base without registering the player again"),
                 Stats->Read(Key, {}, {}, Current) && Current != Initial && Current == System.GetStat(Key));
        float Saved = 0.f;
        TestTrue(TEXT("the launched skill retains its original rules across a stat change"),
                 Launched.EvaluateStat(Key, {}, nullptr, Saved) && Saved == Initial);
        System.SetStatBase(Key, Base);

        const float Before = Vitals->GetCurrentStamina();
        float Paid = 0.f;
        if (!TestTrue(TEXT("the possessed player can spend stamina"), Vitals->PayStamina(Before * 0.5f, Paid) && Paid > 0.f)) {
            return;
        }
        const auto PaidSample = Manager.GetFragmentDataChecked<FMythicPlayerValuesFragment>(Entity).Stamina;
        TestTrue(TEXT("Mass records the actual charge"), FMath::IsNearlyEqual(PaidSample.Value, Before - Paid));

        const auto &Tuning = MythicEncounter::GetTuning();
        const double Now = UMythicClockSubsystem::Now(*PlayerWorld);
        const float Wound = MythicEncounter::VictimStrain(0.5f, Tuning);
        Vitals->AddEncounterStrain(Wound, Now);
        const auto &Strain = Manager.GetFragmentDataChecked<FMythicPlayerValuesFragment>(Entity).Strain;
        TestTrue(TEXT("the player's Mass entity received the wound"), Strain.Value > 0.f && Strain.WrittenAt == Now);
        const float Stored = Strain.Value;
        const double Later = Now + Tuning.Strain.RecoverySeconds * Stored * 0.5;
        const float Expected = MythicEncounter::DecayStrain(Stored, Later - Now, Tuning);
        TestEqual(TEXT("checking recovery leaves the wound in place"), Vitals->ReadEncounterStrain(Later), Expected);
        TestEqual(TEXT("the original strain remains available"), Vitals->ReadEncounterStrain(Now), Stored);

        const float Radius = Pawn->GetCapsuleComponent()->GetScaledCapsuleRadius();
        TestEqual(TEXT("the obstacle fits the player's capsule"),
                  Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius, Radius);
        Pawn->AddActorWorldOffset(Pawn->GetActorForwardVector() * Radius);
        auto Run = [&](UMassProcessor *Processor) {
            Processor->CallInitialize(PlayerWorld, Manager.AsShared());
            UE::Mass::FProcessingContext Context(Manager.AsShared(), PlayerWorld->GetDeltaSeconds());
            UE::Mass::Executor::Run(*Processor, Context);
        };
        Run(NewObject<UMassCharacterMovementToMassTranslator>(PlayerWorld));
        Run(NewObject<UMassNavigationObstacleGridProcessor>(PlayerWorld));
        Manager.FlushCommands();
        const FVector Location = Pawn->GetCharacterMovement()->GetActorNavLocation();
        TestTrue(TEXT("stock movement sync follows the player"),
                 Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation().Equals(Location));
        auto InGrid = [&]() {
            TArray<FMassNavigationObstacleItem> Obstacles;
            Navigation->GetObstacleGrid().QuerySmall(FBox::BuildAABB(Location, FVector(Radius)), Obstacles);
            return Obstacles.ContainsByPredicate([Entity](const auto &Item) { return Item.Entity == Entity; });
        };
        TestTrue(TEXT("NPC avoidance sees the player"), InGrid());
        TestTrue(TEXT("changing the movement archetype preserves the balance"), Vitals->GetStaminaSample() == PaidSample);
        Presentation->AuthorityDeactivateEmbodiment();
        TestEqual(TEXT("unbinding retains the last balance for handoff"), Vitals->GetStaminaSample().Value, PaidSample.Value);
        TestEqual(TEXT("leaving Mass keeps the original strain and recovery time"), Vitals->ReadEncounterStrain(Later), Expected);
        TestFalse(TEXT("the retired generation leaves Mass"), Manager.IsEntityValid(Entity));
        TestFalse(TEXT("the retired generation leaves the grid"), InGrid());
        TestTrue(TEXT("the character keeps their stats between bodies"), Stats == System.GetStats()
            && System.GetStatBase(Key) == Base);
        TestTrue(TEXT("the launched skill retains its original rules after the player leaves"),
                 Launched.EvaluateStat(Key, {}, nullptr, Saved) && Saved == Initial);
    }, Registry));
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

    const auto *OldSave = FMythicSlotFrameFixture::Read(Older);
    const auto *NewSave = FMythicSlotFrameFixture::Read(Newer);
    TestTrue(TEXT("The roster recognises an older character before loading"),
        UMythicSaveGameSubsystem::InspectCharacter(Older, OldSave) == EMythicRosterState::Older);
    TestTrue(TEXT("The roster recognises a newer character before loading"),
        UMythicSaveGameSubsystem::InspectCharacter(Newer, NewSave) == EMythicRosterState::Newer);
    TestTrue(TEXT("A copied character cannot be chosen"),
        UMythicSaveGameSubsystem::InspectCharacter(Older, NewSave) == EMythicRosterState::Unavailable);
    TestTrue(TEXT("An unreadable character cannot be chosen"),
        UMythicSaveGameSubsystem::InspectCharacter(Older, nullptr) == EMythicRosterState::Unavailable);
    TestEqual(TEXT("Browsing leaves the older frame alone"), ReadSchemaVersion(Older), CurrentCharacterSaveVersion - 1);
    TestEqual(TEXT("Browsing leaves the newer frame alone"), ReadSchemaVersion(Newer), CurrentCharacterSaveVersion + 1);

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
        TestTrue(TEXT("The roster accepts the current schema and identity"),
            UMythicSaveGameSubsystem::InspectCharacter(Older, FMythicSlotFrameFixture::Read(Older)) == EMythicRosterState::Ready);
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
