#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicSessionSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "UObject/StrongObjectPtr.h"

#include "GAS/Life/MythicLifeComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicLocalPlayer.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Subsystem/SaveSystem/Character/CharacterData.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/SaveSystem/MythicSlotFrameFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Harvesting/MythicHarvestReceiptLedgerComponent.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace MythicCharacterHandoverTestsPrivate {
using FLoadResult = TSharedRef<TOptional<EMythicCharacterLoadResult>>;

FLoadResult MakeLoadResult() {
    return MakeShared<TOptional<EMythicCharacterLoadResult>>();
}

FMythicCharacterLoadComplete TrackLoad(const FLoadResult &Result) {
    return FMythicCharacterLoadComplete::CreateLambda([Result](const EMythicCharacterLoadResult Outcome) {
        *Result = Outcome;
    });
}

bool LoadFinishedAs(const FLoadResult &Result, const EMythicCharacterLoadResult Expected) {
    return Result->IsSet() && Result->GetValue() == Expected;
}

/** A world saved while Slot played Lineage at ledger revision 2, so it fences that lineage when restored. */
FMythicHarvestRewardOutboxSaveV1 MakeSavedWorldFencing(const FString &Slot, const FGuid &Lineage) {
    FMythicHarvestRewardOutboxSaveV1 SavedWorld;
    SavedWorld.WorldEpoch = FGuid::NewGuid();
    SavedWorld.SnapshotSequence = 1;
    FMythicSavedHarvestContributorLedgerFenceV1 &Fence = SavedWorld.ContributorLedgerFences.AddDefaulted_GetRef();
    Fence.ContributorKey = Slot;
    Fence.LedgerEpoch = Lineage;
    Fence.MinimumLedgerRevision = 2;
    return SavedWorld;
}

const FMythicCharacterMetadata *FindManifestRow(const TArray<FMythicCharacterMetadata> &Rows, const FString &Slot) {
    return Rows.FindByPredicate([&Slot](const FMythicCharacterMetadata &Row) {
        return Row.CharacterID == Slot;
    });
}

bool CharacterIOSettled(const UMythicSaveGameSubsystem &SaveSystem) {
    return SaveSystem.GetPendingLoadCount() == 0 && SaveSystem.GetInFlightSaveCount() == 0;
}

bool CharacterWritesLanded(const UMythicSaveGameSubsystem &SaveSystem) {
    return SaveSystem.GetInFlightSaveCount() == 0;
}

/** Waits until Ready holds, by default until no character load or write is in flight, then runs Step. */
class FWhenCharacterIO final : public IAutomationLatentCommand {
public:
    using FReady = bool (*)(const UMythicSaveGameSubsystem &);

    FWhenCharacterIO(FAutomationTestBase *InTest, UGameInstance *InGame, TFunction<void()> InStep,
                     const FReady InReady = &CharacterIOSettled)
        : Test(InTest), Game(InGame), Step(MoveTemp(InStep)), Ready(InReady) {
    }

    virtual bool Update() override {
        if (!Ready(*Game->GetSubsystem<UMythicSaveGameSubsystem>())) {
            if (FPlatformTime::Seconds() < Deadline) {
                return false;
            }
            Test->AddError(TEXT("character loads and writes did not reach the awaited state within 10 seconds"));
            return true;
        }
        Step();
        return true;
    }

private:
    FAutomationTestBase *Test;
    TStrongObjectPtr<UGameInstance> Game;
    TFunction<void()> Step;
    FReady Ready;
    double Deadline = FPlatformTime::Seconds() + 10.0;
};

/** Two logins of one account. */
struct FTwoLogins {
    AMythicPlayerState *Earlier = nullptr;
    AMythicPlayerState *Newer = nullptr;
    // A controller with no player on this machine stands for a remote connection, as on a dedicated server.
    APlayerController *EarlierConnection = nullptr;
};

/** Spawns both logins, makes Slot a new character and starts the earlier login's load of it. */
bool StartEarlierLogin(FAutomationTestBase &Test, UMythicSaveGameSubsystem &SaveSystem, const FString &Slot,
                       const FLoadResult &EarlierLoad, FTwoLogins &Out) {
    UWorld *World = SaveSystem.GetGameInstance()->GetWorld();
    Out.Earlier = World->SpawnActor<AMythicPlayerState>();
    Out.Newer = World->SpawnActor<AMythicPlayerState>();
    Out.EarlierConnection = World->SpawnActor<APlayerController>();
    if (!Test.TestNotNull(TEXT("earlier login"), Out.Earlier) || !Test.TestNotNull(TEXT("newer login"), Out.Newer)
        || !Test.TestNotNull(TEXT("earlier connection"), Out.EarlierConnection)) {
        return false;
    }
    SaveSystem.DeleteCharacter(Slot);
    return Test.TestEqual(TEXT("the character is written"), SaveSystem.CreateNewCharacter(FString(), FString(), false, Slot),
                          Slot)
        && Test.TestTrue(TEXT("the earlier login starts loading"),
                         SaveSystem.RequestCharacterLoad(Out.Earlier, Slot, TrackLoad(EarlierLoad)));
}

/** Hands the earlier login's loaded character to the newer login and starts the newer login's load of it. */
bool HandOverToNewerLogin(FAutomationTestBase &Test, UMythicSaveGameSubsystem &SaveSystem, const FString &Slot,
                          const FTwoLogins &Logins, const FLoadResult &EarlierLoad, const FLoadResult &NewerLoad) {
    if (!Test.TestTrue(TEXT("the earlier login's character loads"),
                       LoadFinishedAs(EarlierLoad, EMythicCharacterLoadResult::Loaded))) {
        return false;
    }
    Logins.Earlier->SetOwner(Logins.EarlierConnection);
    return Test.TestTrue(TEXT("the newer login takes the character"),
                         SaveSystem.TakeCharacterFromEarlierLogin(Slot, Logins.Newer) == Logins.Earlier)
        && Test.TestTrue(TEXT("the newer login's load is accepted"),
                         SaveSystem.RequestCharacterLoad(Logins.Newer, Slot, TrackLoad(NewerLoad)));
}

/** Signs a new connection in to Slot. The body follows once the character has loaded, as it does for a real login. */
bool SignIn(FMythicNpcTestWorld &Fixture, const FString &Slot) {
    Fixture.Player = Fixture.World->SpawnActor<AMythicPlayerState>();
    // The starting items need the bag slots authored on the Blueprint.
    Fixture.Controller = Fixture.World->SpawnActor<AMythicPlayerController>(Fixture.World->GetAuthGameMode()->PlayerControllerClass);
    if (!Fixture.Player || !Fixture.Controller) return false;
    Fixture.Controller->PlayerState = Fixture.Player;
    Fixture.Player->SetOwner(Fixture.Controller);
    return Fixture.Game->GetSubsystem<UMythicSaveGameSubsystem>()->RequestCharacterLoad(Fixture.Player, Slot, {});
}

UMythicLifeComponent *EnterBody(FMythicNpcTestWorld &Fixture) {
    Fixture.Pawn = Fixture.World->SpawnActor<AMythicCharacter_Player>();
    if (!Fixture.Pawn) return nullptr;
    Fixture.Controller->Possess(Fixture.Pawn);
    return Fixture.Pawn->FindComponentByClass<UMythicLifeComponent>();
}

/** Wounds, moves and crouches the player, drops the connection, then signs in again. */
void LeaveAndReturn(FAutomationTestBase &Test, const TSharedRef<FMythicNpcTestWorld> &Fixture, const FString &Slot) {
    const FVector Stood(1200., -800., 300.);
    const TSharedRef<float> Wounded = MakeShared<float>(0.f);
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(&Test, Fixture->Game.Get(), [&Test, Fixture, Stood, Wounded]() {
        auto *Life = EnterBody(*Fixture);
        if (!Test.TestNotNull(TEXT("the player has a body"), Life)) return;
        Life->ServerSetHealthFraction(.5f);
        *Wounded = Life->GetHealth();
        Test.TestTrue(TEXT("the player is wounded"), *Wounded > 0.f && *Wounded < Life->GetMaxHealth());
        Fixture->Pawn->SetActorLocation(Stood);
        auto *Move = Fixture->Pawn->GetCharacterMovement();
        Move->SetMovementMode(MOVE_Walking);
        Move->Crouch();
        Test.TestTrue(TEXT("the crouched body sits lower"), Fixture->Pawn->GetActorLocation().Z < Stood.Z - 1.);
        Fixture->Controller->Destroy();
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(&Test, Fixture->Game.Get(), [&Test, Fixture, Slot]() {
        Test.TestTrue(TEXT("the player signs in again"), SignIn(*Fixture, Slot));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(&Test, Fixture->Game.Get(), [&Test, Fixture, Slot, Stood, Wounded]() {
        FMythicPlayerSite Site;
        Test.TestTrue(TEXT("the player returns standing on the same ground"),
            MythicPlacement::FindPlayerSite(*Fixture->Controller, AMythicCharacter_Player::StaticClass(), {}, 0, Site)
            && Site.Transform.GetLocation().Equals(Stood, UMythicIdentitySettings::Get().GroundClearance + 1.));
        const auto *Life = EnterBody(*Fixture);
        if (Test.TestNotNull(TEXT("the returning player has a body"), Life)) {
            Test.TestEqual(TEXT("leaving heals nothing"), Life->GetHealth(), *Wounded);
        }
        Fixture->Game->GetSubsystem<UMythicSaveGameSubsystem>()->DeleteCharacter(Slot);
    }));
}

/** Deletes the test's character slots and tears its world down. */
class FEndCharacterTest final : public IAutomationLatentCommand {
public:
    FEndCharacterTest(UGameInstance *InGame, TArray<FString> InSlots) : Game(InGame), Slots(MoveTemp(InSlots)) {
    }

    virtual bool Update() override {
        UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
        for (const FString &Slot : Slots) {
            SaveSystem->DeleteCharacter(Slot);
        }
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }

private:
    TStrongObjectPtr<UGameInstance> Game;
    TArray<FString> Slots;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterPlayerResolutionTest,
    "Mythic.SaveSystem.CharacterSlot.PlayerResolution",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterPlayerResolutionTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    APlayerController *Controller = World->SpawnActor<APlayerController>();
    AMythicPlayerState *Player = World->SpawnActor<AMythicPlayerState>();
    APawn *Pawn = World->SpawnActor<APawn>();
    if (!TestNotNull(TEXT("controller"), Controller) || !TestNotNull(TEXT("player"), Player)
        || !TestNotNull(TEXT("pawn"), Pawn)) {
        return false;
    }
    Controller->PlayerState = Player;
    Pawn->SetPlayerState(Player);

    TestTrue(TEXT("a controller stands for its player"),
             FSerializedCharacterData::ResolveCharacterPlayer(Controller) == Player);
    TestTrue(TEXT("a player state stands for itself"), FSerializedCharacterData::ResolveCharacterPlayer(Player) == Player);
    TestNull(TEXT("a pawn never stands for its player, even carrying its state"),
             FSerializedCharacterData::ResolveCharacterPlayer(Pawn));

    AddExpectedMessagePlain(TEXT("resolves to no player"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 2);

    FSerializedCharacterData Captured;
    Captured.CharacterName = TEXT("Untouched");
    TestFalse(TEXT("a pawn's save is refused rather than written without an identity"),
              FSerializedCharacterData::Serialize(Pawn, Captured));
    TestEqual(TEXT("the refused save captures nothing"), Captured.CharacterName, FString(TEXT("Untouched")));

    Player->SetPlayerName(TEXT("Before"));
    FSerializedCharacterData Restored;
    Restored.CharacterName = TEXT("After");
    TestFalse(TEXT("a pawn cannot be loaded into"), FSerializedCharacterData::Deserialize(Pawn, Restored));
    TestEqual(TEXT("the refused load touches no player"), Player->GetPlayerName(), FString(TEXT("Before")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterCopiedSlotTest,
    "Mythic.SaveSystem.CharacterSlot.CopiedSlot",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterCopiedSlotTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UMythicSaveGameSubsystem *Saves = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    const FString Original = FGuid::NewGuid().ToString();
    const FString Copy = FGuid::NewGuid().ToString();
    FTwoLogins Logins;
    const FLoadResult Earlier = MakeLoadResult();
    const FLoadResult Later = MakeLoadResult();
    if (!TestNotNull(TEXT("the save system"), Saves) || !StartEarlierLogin(*this, *Saves, Original, Earlier, Logins)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    TArray<uint8> OriginalBytes;
    if (TestTrue(TEXT("a copy of the original is written"),
                 UGameplayStatics::LoadDataFromSlot(OriginalBytes, Original, 0)
                 && UGameplayStatics::SaveDataToSlot(OriginalBytes, Copy, 0))) {
        AddExpectedMessagePlain(TEXT("character does not belong to slot"), ELogVerbosity::Error,
                                EAutomationExpectedMessageFlags::Contains, 1);
        TestTrue(TEXT("the second slot starts loading"), Saves->RequestCharacterLoad(Logins.Newer, Copy, TrackLoad(Later)));
    }
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, Logins, Earlier, Later]() {
        TestTrue(TEXT("the original loads"), LoadFinishedAs(Earlier, EMythicCharacterLoadResult::Loaded));
        TestTrue(TEXT("the copied slot is refused"), LoadFinishedAs(Later, EMythicCharacterLoadResult::Failed));
        TestFalse(TEXT("the copy grants no identity"), Logins.Newer->GetPersistentEntityId().IsValid());
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Original, Copy}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterQueuedSaveOutlivesPlayerTest,
    "Mythic.SaveSystem.CharacterSlot.QueuedSaveOutlivesPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterQueuedSaveOutlivesPlayerTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    AMythicPlayerState *Player = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("player"), Player)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationQueuedSave"));
    SaveSystem->DeleteCharacter(Slot);
    const FString DisplayName = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    SaveSystem->CreateNewCharacter(DisplayName, FString(), false, Slot);
    const FLoadResult Load = MakeLoadResult();
    TestTrue(TEXT("the character starts loading"), SaveSystem->RequestCharacterLoad(Player, Slot, TrackLoad(Load)));
    TestEqual(TEXT("the pending login shows the selected manifest name"), Player->GetPlayerName(), DisplayName);

    // A bare PlayerState carries no proficiencies; both saves below say so.
    AddExpectedMessagePlain(TEXT("No ProficiencyComponent found"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 2);

    const TSharedRef<TOptional<bool>> QueuedSaveSucceeded = MakeShared<TOptional<bool>>();
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, World, SaveSystem, Player, Slot, Load,
                                                                QueuedSaveSucceeded]() {
        if (!TestTrue(TEXT("the character loads"), LoadFinishedAs(Load, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        SaveSystem->SaveCharacter(Player, Slot);
        TestEqual(TEXT("the first save is being written"), SaveSystem->GetInFlightSaveCount(), 1);

        Player->SetPlayerName(TEXT("Queued Name"));
        FGuid Operation;
        TestTrue(TEXT("a second save queues behind the write in flight"),
                 SaveSystem->RequestDurableCharacterSave(
                     Player, Slot, FMythicDurableCharacterSaveComplete::CreateLambda(
                         [QueuedSaveSucceeded](const FMythicDurableCharacterSaveResult &Result) {
                             *QueuedSaveSucceeded = Result.bSuccess;
                         }), Operation));
        // Logout asks for the save and destroys the player straight after.
        World->DestroyActor(Player);
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, Slot, QueuedSaveSucceeded]() {
        TestTrue(TEXT("the queued save is written after its player is gone"),
                 QueuedSaveSucceeded->IsSet() && QueuedSaveSucceeded->GetValue());
        const UMythicSaveGame *OnDisk = FMythicSlotFrameFixture::Read(Slot);
        TestTrue(TEXT("the disk holds what the player had when it asked"),
                 OnDisk && OnDisk->CharacterData.CharacterName == TEXT("Queued Name"));
        TestTrue(TEXT("saving a player without an inventory keeps the starting grant pending"),
                 OnDisk && OnDisk->CharacterData.bStartingLoadoutPending && OnDisk->CharacterData.Inventories.IsEmpty());
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Slot}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterLeavingKeepsBodyTest,
    "Mythic.SaveSystem.CharacterSlot.LeavingKeepsBody",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterLeavingKeepsBodyTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    const auto Fixture = MakeShared<FMythicNpcTestWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->GetSubsystem<UMythicClockSubsystem>()->SetPaused(true);
    auto *Saves = Fixture->Game->GetSubsystem<UMythicSaveGameSubsystem>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationLeaving"));
    Saves->DeleteCharacter(Slot);
    Saves->CreateNewCharacter(FString(), FString(), false, Slot);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Slot, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            if (TestTrue(TEXT("the character starts loading"), SignIn(*Fixture, Slot))) LeaveAndReturn(*this, Fixture, Slot);
        });
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterNewestLoginWinsTest,
    "Mythic.SaveSystem.CharacterSlot.NewestLoginWins",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterNewestLoginWinsTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    APlayerController *Host = World->SpawnActor<APlayerController>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationNewestLogin"));
    const FLoadResult EarlierLoad = MakeLoadResult();
    FTwoLogins Logins;
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("host controller"), Host)
        || !StartEarlierLogin(*this, *SaveSystem, Slot, EarlierLoad, Logins)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    Host->SetPlayer(NewObject<ULocalPlayer>(GEngine));

    Logins.Earlier->SetOwner(Logins.EarlierConnection);
    TestNull(TEXT("a character still loading is not taken, so a racing second login is refused"),
             SaveSystem->TakeCharacterFromEarlierLogin(Slot, Logins.Newer));
    Logins.Earlier->SetOwner(nullptr);

    // The earlier login writes twice through a bare controller, which carries no proficiencies or inventory.
    AddExpectedMessagePlain(TEXT("No ProficiencyComponent found"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessagePlain(TEXT("does not implement IInventoryProviderInterface"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessagePlain(TEXT("so it may not write it"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 1);

    const FLoadResult NewerLoad = MakeLoadResult();
    const TSharedRef<FMythicEntityId> EarlierIdentity = MakeShared<FMythicEntityId>();
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, SaveSystem, Logins, Host, Slot, EarlierLoad,
                                                                NewerLoad, EarlierIdentity]() {
        AMythicPlayerState *Earlier = Logins.Earlier;
        AMythicPlayerState *Newer = Logins.Newer;
        if (!TestTrue(TEXT("the earlier login's character loads"),
                      LoadFinishedAs(EarlierLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        *EarlierIdentity = Earlier->GetPersistentEntityId();

        Earlier->SetOwner(Host);
        TestNull(TEXT("a player on this machine cannot be disconnected, so it keeps its character"),
                 SaveSystem->TakeCharacterFromEarlierLogin(Slot, Newer));
        Earlier->SetOwner(nullptr);
        TestNull(TEXT("a player with no connection to close keeps its character"),
                 SaveSystem->TakeCharacterFromEarlierLogin(Slot, Newer));
        TestTrue(TEXT("both leave the character with the earlier login"), SaveSystem->IsCharacterLoadedBy(Slot, Earlier));
        Earlier->SetOwner(Logins.EarlierConnection);
        TestNull(TEXT("a player never takes its own character"), SaveSystem->TakeCharacterFromEarlierLogin(Slot, Earlier));

        TestTrue(TEXT("the newest login takes the character from the earlier one"),
                 SaveSystem->TakeCharacterFromEarlierLogin(Slot, Newer) == Earlier);
        TestNull(TEXT("a character is handed over once"), SaveSystem->TakeCharacterFromEarlierLogin(Slot, Newer));
        TestTrue(TEXT("the earlier login may still write it until it leaves"),
                 SaveSystem->IsCharacterLoadedBy(Slot, Earlier));
        TestFalse(TEXT("the newest login may not write it yet"), SaveSystem->IsCharacterLoadedBy(Slot, Newer));
        TestTrue(TEXT("the newest login's load is accepted"),
                 SaveSystem->RequestCharacterLoad(Newer, Slot, TrackLoad(NewerLoad)));
        TestTrue(TEXT("its load counts as pending while it waits"), SaveSystem->IsCharacterLoadPending(Newer));

        // What the earlier connection does before it closes still reaches the save.
        Earlier->SetPlayerName(TEXT("Changed Before Leaving"));
        SaveSystem->SaveCharacter(Earlier, Slot);
        TestEqual(TEXT("the earlier login's write is in flight"), SaveSystem->GetInFlightSaveCount(), 1);
        FGuid Operation;
        TestFalse(TEXT("the newest login may not write over it"),
                  SaveSystem->RequestDurableCharacterSave(Newer, Slot, FMythicDurableCharacterSaveComplete(), Operation));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, World, SaveSystem, Logins, Slot, NewerLoad]() {
        TestFalse(TEXT("the newest login does not read the character while the earlier login may still write it"),
                  NewerLoad->IsSet());
        TestTrue(TEXT("its load still waits"), SaveSystem->IsCharacterLoadPending(Logins.Newer));

        // Logout writes the character a last time and releases it, then the player is destroyed.
        Logins.Earlier->SetPlayerName(TEXT("Written At Logout"));
        SaveSystem->SaveCharacter(Logins.Earlier, Slot);
        SaveSystem->ReleaseCharacter(Slot, Logins.Earlier);
        World->DestroyActor(Logins.Earlier);
    }, &CharacterWritesLanded));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, SaveSystem, Logins, Slot, NewerLoad,
                                                                EarlierIdentity]() {
        if (!TestTrue(TEXT("the newest login's character loads"),
                      LoadFinishedAs(NewerLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        TestEqual(TEXT("it loads once the earlier login's last write has landed"), Logins.Newer->GetPlayerName(),
                  FString(TEXT("Written At Logout")));
        TestTrue(TEXT("the newest login plays the same character"),
                 Logins.Newer->GetPersistentEntityId() == *EarlierIdentity);
        TestTrue(TEXT("the newest login holds the character"), SaveSystem->IsCharacterLoadedBy(Slot, Logins.Newer));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Slot}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterHandoverWithoutLastWriteTest,
    "Mythic.SaveSystem.CharacterSlot.HandoverWithoutLastWrite",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterHandoverWithoutLastWriteTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationHandoverUnwritten"));
    const FLoadResult EarlierLoad = MakeLoadResult();
    FTwoLogins Logins;
    if (!TestNotNull(TEXT("the save system"), SaveSystem)
        || !StartEarlierLogin(*this, *SaveSystem, Slot, EarlierLoad, Logins)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    const FLoadResult NewerLoad = MakeLoadResult();
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, World, SaveSystem, Logins, Slot, EarlierLoad,
                                                                NewerLoad]() {
        if (!HandOverToNewerLogin(*this, *SaveSystem, Slot, Logins, EarlierLoad, NewerLoad)) {
            return;
        }
        // The earlier login leaves with a change no write carried: its last write failed or was never asked for.
        Logins.Earlier->SetPlayerName(TEXT("Never Written"));
        SaveSystem->ReleaseCharacter(Slot, Logins.Earlier);
        World->DestroyActor(Logins.Earlier);
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, SaveSystem, Logins, Slot, NewerLoad]() {
        if (!TestTrue(TEXT("the newer login still loads the character"),
                      LoadFinishedAs(NewerLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        TestEqual(TEXT("it plays the last write that landed"), Logins.Newer->GetPlayerName(),
                  GetDefault<UMythicSessionSettings>()->UnnamedPlayerName.ToString());
        TestTrue(TEXT("the newer login holds the character"), SaveSystem->IsCharacterLoadedBy(Slot, Logins.Newer));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Slot}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterAbandonedHandoverTest,
    "Mythic.SaveSystem.CharacterSlot.AbandonedHandover",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterAbandonedHandoverTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    AMythicPlayerState *Next = World->SpawnActor<AMythicPlayerState>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationHandoverAbandoned"));
    const FLoadResult EarlierLoad = MakeLoadResult();
    FTwoLogins Logins;
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("next login"), Next)
        || !StartEarlierLogin(*this, *SaveSystem, Slot, EarlierLoad, Logins)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    const FLoadResult NewerLoad = MakeLoadResult();
    const FLoadResult NextLoad = MakeLoadResult();
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, World, SaveSystem, Logins, Next, Slot,
                                                                EarlierLoad, NewerLoad, NextLoad]() {
        if (!HandOverToNewerLogin(*this, *SaveSystem, Slot, Logins, EarlierLoad, NewerLoad)) {
            return;
        }
        // Both logins are gone without either leaving through Logout, as when their world ends.
        World->DestroyActor(Logins.Newer);
        World->DestroyActor(Logins.Earlier);
        TestFalse(TEXT("the waiting load has not ended"), NewerLoad->IsSet());
        TestTrue(TEXT("the next login of the character is accepted"),
                 SaveSystem->RequestCharacterLoad(Next, Slot, TrackLoad(NextLoad)));
        TestTrue(TEXT("the load left waiting ends"), LoadFinishedAs(NewerLoad, EMythicCharacterLoadResult::Failed));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, SaveSystem, Next, Slot, NextLoad]() {
        TestTrue(TEXT("the next login loads the character"), LoadFinishedAs(NextLoad, EMythicCharacterLoadResult::Loaded));
        TestTrue(TEXT("the next login holds the character"), SaveSystem->IsCharacterLoadedBy(Slot, Next));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Slot}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterRetiredHarvestLineageTest,
    "Mythic.SaveSystem.CharacterSlot.RetiredHarvestLineage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterRetiredHarvestLineageTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    UMythicHarvestRewardOutboxSubsystem *Outbox = World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
    AMythicPlayerState *Returning = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerState *AfterCrash = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("the harvest outbox"), Outbox)
        || !TestNotNull(TEXT("returning player"), Returning) || !TestNotNull(TEXT("player after a crash"), AfterCrash)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationRetiredLineage"));
    SaveSystem->DeleteCharacter(Slot);

    // The character harvested here before this build changed the save format, so this world fences its lineage.
    FMythicHarvestReceiptLedgerSaveV1 OldLedger;
    OldLedger.LedgerEpoch = FGuid::NewGuid();
    OldLedger.LedgerRevision = 2;
    FMythicHarvestItemEscrowSaveV1 OldEscrow;
    OldEscrow.EscrowEpoch = FGuid::NewGuid();
    OldEscrow.EscrowRevision = 1;
    const FGuid OldLineage = OldLedger.LedgerEpoch;
    FName Diagnostic;
    UMythicSaveGame *Outdated = Cast<UMythicSaveGame>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGame::StaticClass()));
    if (!TestTrue(TEXT("this world fences the old lineage"),
                  Outbox->ObserveDurableCharacterReceiptSnapshot(Slot, OldLedger, OldEscrow, Diagnostic))
        || !TestNotNull(TEXT("an outdated save"), Outdated)) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }
    Outdated->SaveSlotName = Slot;
    Outdated->CharacterData.CharacterID = Slot;
    Outdated->CharacterData.DataVersion = CurrentCharacterSaveVersion - 1;
    Outdated->CharacterData.HarvestReceiptLedger = OldLedger;
    Outdated->CharacterData.HarvestItemEscrow = OldEscrow;
    if (!TestTrue(TEXT("the outdated save is written"), FMythicSlotFrameFixture::Write(*Outdated, Slot))) {
        DestroyOwnedAbilityTestWorld(Game);
        return false;
    }

    AddExpectedMessagePlain(TEXT("replacing it with a new character"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 2);

    const FLoadResult ReturningLoad = MakeLoadResult();
    TestTrue(TEXT("the outdated save starts loading"),
             SaveSystem->RequestCharacterLoad(Returning, Slot, TrackLoad(ReturningLoad)));

    const FLoadResult AfterCrashLoad = MakeLoadResult();
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, World, SaveSystem, Outbox, Returning,
                                                                AfterCrash, Slot, OldLineage, ReturningLoad,
                                                                AfterCrashLoad]() {
        if (!TestTrue(TEXT("the outdated save is replaced rather than locked out by the old lineage's fence"),
                      LoadFinishedAs(ReturningLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        UMythicSaveGame *Replacement = FMythicSlotFrameFixture::Read(Slot);
        if (!TestNotNull(TEXT("the replacement is on disk"), Replacement)) {
            return;
        }
        const FMythicHarvestReceiptLedgerSaveV1 &NewLedger = Replacement->CharacterData.HarvestReceiptLedger;
        TestTrue(TEXT("the replacement starts a new lineage"),
                 NewLedger.LedgerEpoch.IsValid() && NewLedger.LedgerEpoch != OldLineage);
        TestTrue(TEXT("the manifest records the old lineage as retired"),
                 SaveSystem->IsRetiredHarvestLineage(Slot, OldLineage));
        FName FenceDiagnostic;
        TestTrue(TEXT("this world no longer fences the old lineage"),
                 Outbox->ValidateCharacterReceiptSnapshot(
                     Slot, NewLedger, Replacement->CharacterData.HarvestItemEscrow, FenceDiagnostic));

        // A world saved before the replacement still fences the old lineage when it is restored.
        FMythicHarvestRewardOutboxSaveV1 SavedWorld = MakeSavedWorldFencing(Slot, OldLineage);
        TestFalse(TEXT("a world saved before the replacement refuses it"),
                  UMythicHarvestRewardOutboxSubsystem::ValidateCharacterReceiptSnapshotAgainstWorld(
                      SavedWorld, Slot, NewLedger, Replacement->CharacterData.HarvestItemEscrow, FenceDiagnostic));
        SaveSystem->StripRetiredHarvestLineages(SavedWorld);
        TestTrue(TEXT("restoring that world drops the old lineage, so it accepts the replacement"),
                 UMythicHarvestRewardOutboxSubsystem::ValidateCharacterReceiptSnapshotAgainstWorld(
                     SavedWorld, Slot, NewLedger, Replacement->CharacterData.HarvestItemEscrow, FenceDiagnostic));

        // A crash after the lineage is retired but before the new character is written leaves the old one on disk.
        World->DestroyActor(Returning);
        Replacement->CharacterData.HarvestReceiptLedger.LedgerEpoch = OldLineage;
        if (!TestTrue(TEXT("the save left by the crash is written"), FMythicSlotFrameFixture::Write(*Replacement, Slot))) {
            return;
        }
        TestTrue(TEXT("the save left by the crash starts loading"),
                 SaveSystem->RequestCharacterLoad(AfterCrash, Slot, TrackLoad(AfterCrashLoad)));
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWhenCharacterIO(this, Game, [this, Slot, OldLineage, AfterCrash,
                                                                AfterCrashLoad]() {
        if (!TestTrue(TEXT("the save left by the crash is replaced again"),
                      LoadFinishedAs(AfterCrashLoad, EMythicCharacterLoadResult::Loaded))) {
            return;
        }
        FMythicHarvestReceiptLedgerSaveV1 PlayedLedger;
        FName LedgerDiagnostic;
        TestTrue(TEXT("the player's ledger is readable"),
                 AfterCrash->GetHarvestReceiptLedger()
                 && AfterCrash->GetHarvestReceiptLedger()->BuildSaveSnapshot(PlayedLedger, LedgerDiagnostic));
        TestNotEqual(TEXT("the player never plays the retired lineage"), PlayedLedger.LedgerEpoch, OldLineage);
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndCharacterTest(Game, {Slot}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterDeletedHarvestLineageTest,
    "Mythic.SaveSystem.CharacterSlot.DeletedHarvestLineage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterDeletedHarvestLineageTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    UMythicHarvestRewardOutboxSubsystem *Outbox = Game->GetWorld()->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationDeletedLineage"));
    ON_SCOPE_EXIT {
        if (SaveSystem) {
            SaveSystem->DeleteCharacter(Slot);
        }
        DestroyOwnedAbilityTestWorld(Game);
    };
    if (!TestNotNull(TEXT("the save system"), SaveSystem) || !TestNotNull(TEXT("the harvest outbox"), Outbox)) {
        return false;
    }

    SaveSystem->DeleteCharacter(Slot);
    if (!TestEqual(TEXT("the character is written"), SaveSystem->CreateNewCharacter(FString(), FString(), false, Slot),
                   Slot)) {
        return false;
    }
    const UMythicSaveGame *Deleted = FMythicSlotFrameFixture::Read(Slot);
    if (!TestNotNull(TEXT("the character is on disk"), Deleted)) {
        return false;
    }
    const FGuid DeletedLineage = Deleted->CharacterData.HarvestReceiptLedger.LedgerEpoch;

    // The character harvested here, so this world fences its lineage.
    FMythicHarvestReceiptLedgerSaveV1 Harvested;
    Harvested.LedgerEpoch = DeletedLineage;
    Harvested.LedgerRevision = 2;
    FMythicHarvestItemEscrowSaveV1 HarvestedEscrow;
    HarvestedEscrow.EscrowEpoch = FGuid::NewGuid();
    HarvestedEscrow.EscrowRevision = 1;
    FName Diagnostic;
    if (!TestTrue(TEXT("this world fences the character's lineage"),
                  Outbox->ObserveDurableCharacterReceiptSnapshot(Slot, Harvested, HarvestedEscrow, Diagnostic))) {
        return false;
    }
    TestTrue(TEXT("the fence names that lineage"), Outbox->FindContributorLedgerEpoch(Slot) == DeletedLineage);

    TestTrue(TEXT("the character is deleted"), SaveSystem->DeleteCharacter(Slot));
    TestNull(TEXT("its row leaves the list"), FindManifestRow(SaveSystem->GetCharacterList(), Slot));
    TestTrue(TEXT("its lineage is retired"), SaveSystem->IsRetiredHarvestLineage(Slot, DeletedLineage));
    TestFalse(TEXT("this world drops the deleted lineage"), Outbox->FindContributorLedgerEpoch(Slot).IsValid());
    UGameInstance *Restarted = NewObject<UGameInstance>(GEngine);
    Restarted->InitializeStandalone();
    UMythicSaveGameSubsystem *RestartedSaveSystem = Restarted->GetSubsystem<UMythicSaveGameSubsystem>();
    TestTrue(TEXT("the retirement outlives the session"),
             RestartedSaveSystem && RestartedSaveSystem->IsRetiredHarvestLineage(Slot, DeletedLineage));
    DestroyOwnedAbilityTestWorld(Restarted);

    if (!TestEqual(TEXT("a new character is made in the slot"),
                   SaveSystem->CreateNewCharacter(FString(), FString(), false, Slot), Slot)) {
        return false;
    }
    const UMythicSaveGame *Made = FMythicSlotFrameFixture::Read(Slot);
    if (!TestNotNull(TEXT("the new character is on disk"), Made)) {
        return false;
    }
    const FMythicHarvestReceiptLedgerSaveV1 &MadeLedger = Made->CharacterData.HarvestReceiptLedger;
    const FMythicHarvestItemEscrowSaveV1 &MadeEscrow = Made->CharacterData.HarvestItemEscrow;
    TestNotEqual(TEXT("it starts a new lineage"), MadeLedger.LedgerEpoch, DeletedLineage);
    TestTrue(TEXT("this world accepts it"),
             Outbox->ValidateCharacterReceiptSnapshot(Slot, MadeLedger, MadeEscrow, Diagnostic));

    // A world saved while the deleted character played still fences its lineage when it is restored.
    FMythicHarvestRewardOutboxSaveV1 SavedWorld = MakeSavedWorldFencing(Slot, DeletedLineage);
    TestFalse(TEXT("that world refuses the new character"),
              UMythicHarvestRewardOutboxSubsystem::ValidateCharacterReceiptSnapshotAgainstWorld(
                  SavedWorld, Slot, MadeLedger, MadeEscrow, Diagnostic));
    SaveSystem->StripRetiredHarvestLineages(SavedWorld);
    TestTrue(TEXT("restoring it drops the deleted lineage, so it accepts the new character"),
             UMythicHarvestRewardOutboxSubsystem::ValidateCharacterReceiptSnapshotAgainstWorld(
                 SavedWorld, Slot, MadeLedger, MadeEscrow, Diagnostic));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCharacterUnwrittenCharacterTest,
    "Mythic.SaveSystem.CharacterSlot.UnwrittenCharacter",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCharacterUnwrittenCharacterTest::RunTest(const FString &Parameters) {
    using namespace MythicCharacterHandoverTestsPrivate;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    UMythicSaveGameSubsystem *SaveSystem = Game->GetSubsystem<UMythicSaveGameSubsystem>();
    const FString Slot = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("AutomationUnwrittenCharacter"));
    // A folder where the slot's file belongs fails every write of it, as a full or read-only disk would.
    const FString Blocker = FPaths::ProjectSavedDir() / TEXT("SaveGames") / Slot + TEXT(".sav");
    ON_SCOPE_EXIT {
        IFileManager::Get().DeleteDirectory(*Blocker, false, true);
        if (SaveSystem) {
            SaveSystem->DeleteCharacter(Slot);
        }
        DestroyOwnedAbilityTestWorld(Game);
    };
    if (!TestNotNull(TEXT("the save system"), SaveSystem)) {
        return false;
    }
    SaveSystem->DeleteCharacter(Slot);
    if (!TestTrue(TEXT("the slot is blocked"), IFileManager::Get().MakeDirectory(*Blocker, true))
        || !TestFalse(TEXT("nothing can be written to it"),
                      FMythicSlotFrameFixture::Write(*NewObject<UMythicSaveGame>(), Slot))) {
        return false;
    }

    AddExpectedMessagePlain(TEXT("could not write the new character"), ELogVerbosity::Error,
                            EAutomationExpectedMessageFlags::Contains, 1);
    TestTrue(TEXT("a character that could not be written names no slot to load"),
             SaveSystem->CreateNewCharacter(TEXT("Unwritten"), FString(), false, Slot).IsEmpty());
    TestNull(TEXT("and gets no row in the list"), FindManifestRow(SaveSystem->GetCharacterList(), Slot));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDisconnectReasonOutlivesControllerTest,
    "Mythic.SaveSystem.CharacterSlot.DisconnectReasonOutlivesController",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDisconnectReasonOutlivesControllerTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    auto *Local = NewObject<UMythicLocalPlayer>(GEngine);
    AMythicPlayerController *Kicked = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerController *Remote = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerController *Next = World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("kicked controller"), Kicked) || !TestNotNull(TEXT("remote controller"), Remote)
        || !TestNotNull(TEXT("next controller"), Next)) {
        return false;
    }
    Kicked->SetPlayer(Local);
    const FText Reason = NSLOCTEXT("MythicTests", "SignedInElsewhere", "Your character was signed in from another connection.");

    Kicked->ClientWasKicked_Implementation(Reason);
    const auto Kick = Local->TakeVisitNotice();
    TestTrue(TEXT("the reason outlives the controller that heard it"), Kick.Reason.EqualTo(Reason));
    TestFalse(TEXT("it is shown once"), Local->HasVisitNotice());

    Kicked->ClientWasKicked_Implementation(FText::GetEmpty());
    TestFalse(TEXT("a disconnect without a reason keeps nothing"), Local->HasVisitNotice());
    Remote->ClientWasKicked_Implementation(Reason);
    TestFalse(TEXT("a controller with no player on this machine keeps nothing"), Local->HasVisitNotice());

    const auto Saved = NSLOCTEXT("MythicTests", "HostFinished", "The host saved the game.");
    Kicked->ClientWorldClosed_Implementation(Saved);
    Kicked->ClientWorldClosed_Implementation(Reason);
    Kicked->ClientWasKicked_Implementation(Reason);
    const auto Closed = Local->TakeVisitNotice();
    TestTrue(TEXT("a deliberate closure has its own heading"), !Closed.Title.IsEmpty() && !Closed.Title.EqualTo(Kick.Title));
    TestTrue(TEXT("a second close or transport error cannot replace the host result"), Closed.Reason.EqualTo(Saved));
    TestFalse(TEXT("acknowledgement leaves no pending message"), Local->HasVisitNotice());

    // The test player has no viewport for a prompt.
    AddExpectedMessagePlain(TEXT("Could not show the session notice"), ELogVerbosity::Warning,
                            EAutomationExpectedMessageFlags::Contains, 1);
    Kicked->ClientWasKicked_Implementation(Reason);
    Next->SetPlayer(Local);
    TestFalse(TEXT("the next controller takes the notice on arrival"), Local->HasVisitNotice());
    return true;
}

#endif
