#include "Tests/SaveSystem/MythicLeaveTestGame.h"

#include "Blueprint/UserWidget.h"
#include "UI/MythicUIStyle.h"

UMythicConfirmPromptWidget *UMythicLeaveTestGame::MakePrompt() {
    if (!Prompt) {
        Prompt = CreateWidget<UMythicConfirmPromptWidget>(
            this, GetDefault<UMythicUIStyleSettings>()->ConfirmPromptClass.LoadSynchronous());
    }
    return Prompt;
}

UMythicConfirmPromptWidget *UMythicLeaveTestGame::OpenLeavePrompt() {
    if (MakePrompt() && !Prompt->IsActivated()) Prompt->ActivateWidget();
    return Prompt;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "CommonActionWidget.h"
#include "Components/VerticalBox.h"
#include "GameFramework/GameModeBase.h"
#include "GameModes/GameState/MythicGameState.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicPersistenceSettings.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/SaveSystem/MythicSlotFrameFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"

namespace MythicLeaveWorldTestsPrivate {
/** One saved world on disk, opened by one game at a time. */
struct FSavedWorld {
    FAutomationTestBase &Test;
    const FString Slot = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TArray<FString> Characters;
    TUniquePtr<FMythicNpcTestWorld> Open;
    UMythicLeaveTestGame *Game = nullptr;
    UMythicSaveGameSubsystem *Saves = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    TArray<AMythicPlayerState *> Players;
    TArray<EMythicWorldLeave> Outcomes;
    uint64 LastCheckpoint = 1;

    explicit FSavedWorld(FAutomationTestBase &InTest) : Test(InTest) {}

    ~FSavedWorld() {
        if (Saves && Open) Saves->EndAuthorityWorld(*Open->World);
        for (const FString &Character : Characters) {
            if (Saves) Saves->DeleteCharacter(Character);
        }
        Open.Reset();
        Unblock();
        UGameplayStatics::DeleteGameInSlot(Slot, 0);
        for (uint64 Number = 0; Number <= LastCheckpoint; ++Number) {
            UGameplayStatics::DeleteGameInSlot(FMythicSlotFrameFixture::Generation(Slot, Number), 0);
        }
    }

    bool Start() {
        Players.Reset();
        Open.Reset();
        Open = MakeUnique<FMythicNpcTestWorld>();
        Game = NewObject<UMythicLeaveTestGame>(GEngine);
        Open->Game.Reset(Game);
        if (!Open->Open(Test)) return false;
        UWorld &World = *Open->World;
        if (!World.GetGameState<AMythicGameState>()) World.SetGameState(World.SpawnActor<AMythicGameState>());
        World.GetSubsystem<UMythicHarvestWorldSubsystem>()->OnWorldBeginPlay(World);
        Clock = World.GetSubsystem<UMythicClockSubsystem>();
        Clock->SetPaused(true);
        Saves = Game->GetSubsystem<UMythicSaveGameSubsystem>();
        Saves->BeginAuthorityWorld(World, Slot);
        return true;
    }

    /** Signs every character in. A player's place in Players matches the character's place in Characters. */
    void SignIn(int32 Count) {
        const auto Class = Open->World->GetAuthGameMode()->PlayerControllerClass;
        for (int32 Index = 0; Index < Count; ++Index) {
            if (!Characters.IsValidIndex(Index)) {
                Characters.Add(UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(
                    FString::Printf(TEXT("AutomationLeave%d%s"), Index, *Slot)));
                Saves->CreateNewCharacter(FString(), FString(), false, Characters[Index]);
            }
            auto *Controller = Open->World->SpawnActor<AMythicPlayerController>(Class);
            if (!Test.TestNotNull(TEXT("the game supplies a player controller"), Controller)) return;
            auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
            if (!Player) {
                Player = Open->World->SpawnActor<AMythicPlayerState>();
                if (!Test.TestNotNull(TEXT("the controller has a player state"), Player)) return;
                Controller->PlayerState = Player;
                Player->SetOwner(Controller);
            }
            Players.Add(Player);
            auto Enter = FMythicCharacterLoadComplete::CreateWeakLambda(Controller,
                [this, Controller](EMythicCharacterLoadResult Result) {
                    if (!Test.TestTrue(TEXT("the character loads"), Result == EMythicCharacterLoadResult::Loaded)) return;
                    // A live character's stamina belongs to the body that enters after the load.
                    auto *Body = Controller->GetWorld()->SpawnActor<AMythicCharacter_Player>();
                    if (!Test.TestNotNull(TEXT("the character has a body"), Body)) return;
                    Controller->Possess(Body);
                    Test.TestTrue(TEXT("the player takes control"), Body->GetController() == Controller);
                });
            Test.TestTrue(TEXT("the character starts loading"),
                          Saves->RequestCharacterLoad(Player, Characters[Index], MoveTemp(Enter)));
        }
    }

    UProficiencyComponent *Skills(int32 Index) const {
        return CastChecked<AMythicPlayerController>(Players[Index]->GetOwner())->GetProficiencyComponent();
    }

    int32 CombatLevel(int32 Index) const {
        auto *Tracks = Skills(Index);
        const FProficiency *Combat = Tracks->FindCombatProficiency();
        int32 Level = 0;
        if (Combat) Tracks->TryGetLevelForDefinition(Combat->Definition, Level);
        return Level;
    }

    void Leave() {
        Saves->LeaveWorld(FMythicWorldLeft::CreateLambda([this](EMythicWorldLeave Outcome) { Outcomes.Add(Outcome); }));
    }

    bool HasLeft(EMythicWorldLeave Outcome) const { return Outcomes.Num() == 1 && Outcomes[0] == Outcome; }

    bool IsSettled() const {
        return Saves->HasWorldToSave() && !Saves->GetPendingLoadCount() && !Saves->GetPendingWorldLoadCount()
            && !Saves->GetInFlightSaveCount();
    }

    /** A folder where the next checkpoint belongs. The drive refuses to write over it, as it does when it is full. */
    FString BlockedPath() const {
        return FPaths::ProjectSavedDir() / TEXT("SaveGames")
            / FMythicSlotFrameFixture::Generation(Slot, LastCheckpoint) + TEXT(".sav");
    }
    void Block() const {
        Test.AddExpectedMessagePlain(TEXT("SaveGames"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
        Test.TestTrue(TEXT("the drive refuses the next checkpoint"), IFileManager::Get().MakeDirectory(*BlockedPath(), true));
    }
    void Unblock() const {
        if (IFileManager::Get().DirectoryExists(*BlockedPath())) IFileManager::Get().DeleteDirectory(*BlockedPath());
    }
};

/** Runs each step once its condition holds. Stops at the first step that never becomes ready. */
struct FSteps {
    struct FStep {
        const TCHAR *Awaited;
        TFunction<bool()> Ready;
        TFunction<void()> Run;
    };
    FAutomationTestBase &Test;
    TArray<FStep> Steps;
    int32 Next = 0;
    double Deadline = 0.;

    explicit FSteps(FAutomationTestBase &InTest) : Test(InTest) {}

    void When(const TCHAR *Awaited, TFunction<bool()> Ready, TFunction<void()> Run) {
        Steps.Add({Awaited, MoveTemp(Ready), MoveTemp(Run)});
    }

    bool Update() {
        if (!Steps.IsValidIndex(Next) || Test.HasAnyErrors()) return true;
        if (!Deadline) Deadline = FPlatformTime::Seconds() + 30.;
        const auto &Step = Steps[Next];
        if (Step.Ready()) {
            Step.Run();
            Deadline = 0.;
            ++Next;
        } else if (FPlatformTime::Seconds() >= Deadline) {
            Test.AddError(FString::Printf(TEXT("waited 30 seconds for %s"), Step.Awaited));
        }
        return false;
    }
};

/** Opens a saved world with this many players in it, then runs the steps Write adds. */
bool RunLeaveTest(FAutomationTestBase &Test, int32 PlayerCount, TFunctionRef<void(FSteps &, const TSharedRef<FSavedWorld> &)> Write) {
    const auto World = MakeShared<FSavedWorld>(Test);
    const auto Steps = MakeShared<FSteps>(Test);
    if (!World->Start()) return false;
    Steps->When(TEXT("the item catalog and the new world"), [World, &Test, Catalog = FMythicTestItemCatalog()] {
        return World->IsSettled() && Catalog.RunWhenReady(Test, *World->Game, [] {});
    }, [World, PlayerCount] { World->SignIn(PlayerCount); });
    Write(*Steps, World);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([World, Steps] { return Steps->Update(); }));
    return true;
}

constexpr EAutomationTestFlags LeaveTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLeavingSavesEverythingTest, "Mythic.SaveSystem.Leaving.SavesEverything",
                                 MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicLeavingSavesEverythingTest::RunTest(const FString &) {
    using namespace MythicLeaveWorldTestsPrivate;
    const auto Left = MakeShared<double>(0.);
    return RunLeaveTest(*this, 2, [this, Left](FSteps &Steps, const TSharedRef<FSavedWorld> &World) {
        Steps.When(TEXT("both characters"), [World] { return World->IsSettled(); }, [this, World, Left] {
            // This write holds the world as it was. Leaving has to wait for it and still save what comes after.
            World->Saves->SaveWorld(World->Slot);
            World->LastCheckpoint = 2;
            *Left = World->Clock->GetWorldTime() + 1234.;
            World->Clock->Restore(*Left, true);
            World->Players[0]->SetPlayerName(TEXT("Host"));
            World->Players[1]->SetPlayerName(TEXT("Guest"));
            auto *Skills = World->Skills(1);
            const auto *Combat = Skills->FindCombatProficiency();
            if (!TestNotNull(TEXT("the visiting player has a Combat track"), Combat)) return;
            Skills->GrantCombatXP(UProficiencyDefinition::CalcCumulativeXPForLevel(2, Combat->Definition));
            TestEqual(TEXT("the visitor reaches level two before leaving"), World->CombatLevel(1), 2);
            World->Leave();
            World->Leave();
            TestTrue(TEXT("the world stays open while it saves"), World->Saves->HasWorldToSave());
        });
        Steps.When(TEXT("the world to be left"), [World] { return !World->Outcomes.IsEmpty(); }, [this, World] {
            TestTrue(TEXT("leaving twice saves once"), World->HasLeft(EMythicWorldLeave::Saved));
            const auto *Index = FMythicSlotFrameFixture::Read(FMythicSlotFrameFixture::Index(World->Slot, 2));
            TestTrue(TEXT("leaving wrote one checkpoint"), Index && Index->CheckpointNumber == 2);
            TestFalse(TEXT("nothing is left to save"), World->Saves->HasWorldToSave());
            for (int32 Player = 0; Player < 2; ++Player) {
                TestFalse(TEXT("a saved character is let go"),
                          World->Saves->IsCharacterLoadedBy(World->Characters[Player], World->Players[Player]));
            }
            TestTrue(TEXT("the world opens again"), World->Start());
        });
        Steps.When(TEXT("the saved world"), [World] { return World->IsSettled(); }, [this, World, Left] {
            TestEqual(TEXT("the world continues from the moment it was left"), World->Clock->GetWorldTime(), *Left);
            World->SignIn(2);
        });
        Steps.When(TEXT("the saved characters"), [World] { return World->IsSettled(); }, [this, World] {
            TestEqual(TEXT("the host's last change is kept"), World->Players[0]->GetPlayerName(), FString(TEXT("Host")));
            TestEqual(TEXT("the guest's last change is kept"), World->Players[1]->GetPlayerName(), FString(TEXT("Guest")));
            TestEqual(TEXT("the host keeps their own Combat level"), World->CombatLevel(0), 1);
            TestEqual(TEXT("the visitor keeps the level earned during a save"), World->CombatLevel(1), 2);
        });
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEndingWorldSavesTest, "Mythic.SaveSystem.Leaving.EndingTheWorldSavesIt",
                                 MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicEndingWorldSavesTest::RunTest(const FString &) {
    using namespace MythicLeaveWorldTestsPrivate;
    const auto Ended = MakeShared<double>(0.);
    return RunLeaveTest(*this, 1, [this, Ended](FSteps &Steps, const TSharedRef<FSavedWorld> &World) {
        Steps.When(TEXT("the character"), [World] { return World->IsSettled(); }, [this, World, Ended] {
            *Ended = World->Clock->GetWorldTime() + 1234.;
            World->Clock->Restore(*Ended, true);
            World->Players[0]->SetPlayerName(TEXT("Last"));
            // A server that is told to stop ends its world without asking anyone.
            TestTrue(TEXT("the world opens again"), World->Start());
        });
        Steps.When(TEXT("the saved world"), [World] { return World->IsSettled(); }, [this, World, Ended] {
            TestEqual(TEXT("the world continues from the moment it ended"), World->Clock->GetWorldTime(), *Ended);
            World->SignIn(1);
        });
        Steps.When(TEXT("the saved character"), [World] { return World->IsSettled(); }, [this, World] {
            TestEqual(TEXT("the player's last change is kept"), World->Players[0]->GetPlayerName(), FString(TEXT("Last")));
        });
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLeavingFailureKeepsPlayingTest, "Mythic.SaveSystem.Leaving.AFailedSaveKeepsPlaying",
                                 MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicLeavingFailureKeepsPlayingTest::RunTest(const FString &) {
    using namespace MythicLeaveWorldTestsPrivate;
    return RunLeaveTest(*this, 1, [this](FSteps &Steps, const TSharedRef<FSavedWorld> &World) {
        Steps.When(TEXT("the character"), [World] { return World->IsSettled(); }, [World] {
            World->Block();
            World->Leave();
        });
        Steps.When(TEXT("the save to fail"), [World] { return !World->Outcomes.IsEmpty(); }, [this, World] {
            TestTrue(TEXT("a refused write is a failure"), World->HasLeft(EMythicWorldLeave::Failed));
            TestTrue(TEXT("the world is still open"), World->Saves->HasWorldToSave());
            TestTrue(TEXT("the player still plays the character"),
                     World->Saves->IsCharacterLoadedBy(World->Characters[0], World->Players[0]));
            World->Unblock();
            World->Outcomes.Reset();
            World->Leave();
        });
        Steps.When(TEXT("the second try"), [World] { return !World->Outcomes.IsEmpty(); }, [this, World] {
            TestTrue(TEXT("trying again saves"), World->HasLeft(EMythicWorldLeave::Saved));
        });
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStayingAfterAllTest, "Mythic.SaveSystem.Leaving.StayingAfterAll",
                                 MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicStayingAfterAllTest::RunTest(const FString &) {
    using namespace MythicLeaveWorldTestsPrivate;
    return RunLeaveTest(*this, 1, [this](FSteps &Steps, const TSharedRef<FSavedWorld> &World) {
        Steps.When(TEXT("the character"), [World] { return World->IsSettled(); }, [this, World] {
            auto &Game = *World->Game;
            Game.AskToQuit();
            if (!TestNotNull(TEXT("the leave question opens"), Game.Prompt.Get())) return;
            Game.Prompt->Answer(EMythicPromptAnswer::Confirmed);
            Game.Prompt->Answer(EMythicPromptAnswer::Confirmed);
            TestTrue(TEXT("a repeated accept cannot cancel departure"), Game.Prompt->IsAsking());
        });
        Steps.When(TEXT("the save to start"), [World] { return World->Saves->GetInFlightSaveCount() > 0; },
                   [World] { World->Game->Prompt->RequestBack(); });
        Steps.When(TEXT("that save to finish"), [World] { return World->IsSettled(); }, [this, World] {
            TestTrue(TEXT("back cancels departure"), !World->Game->Prompt->IsActivated()
                && World->Game->Quits == 0 && World->Saves->HasWorldToSave());
            const auto *Index = FMythicSlotFrameFixture::Read(FMythicSlotFrameFixture::Index(World->Slot, 1));
            TestTrue(TEXT("the save that had started is kept"), Index && Index->CheckpointNumber == 1);
            World->LastCheckpoint = 2;
            TGuardValue<double> NoTime(GetMutableDefault<UMythicPersistenceSettings>()->LeaveTimeoutSeconds, 0.);
            World->Leave();
        });
        Steps.When(TEXT("the time limit"), [World] { return !World->Outcomes.IsEmpty(); }, [this, World] {
            TestTrue(TEXT("a save out of time counts as failed"), World->HasLeft(EMythicWorldLeave::Failed));
            TestTrue(TEXT("play goes on"), World->Saves->HasWorldToSave());
        });
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicQuitPromptTest, "Mythic.SaveSystem.Leaving.QuitPrompt",
                                 MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicQuitPromptTest::RunTest(const FString &) {
    using namespace MythicLeaveWorldTestsPrivate;
    return RunLeaveTest(*this, 1, [this](FSteps &Steps, const TSharedRef<FSavedWorld> &World) {
        const auto Failed = [World] { return !World->Game->Prompt->GetConfirmText().IsEmpty(); };
        Steps.When(TEXT("the character"), [World] { return World->IsSettled(); }, [this, World] {
            auto &Game = *World->Game;
            Game.AskToQuit();
            if (!TestNotNull(TEXT("the shipped prompt opens"), Game.Prompt.Get())) return;
            TestFalse(TEXT("the player can quit"), Game.Prompt->GetConfirmText().IsEmpty());
            TestFalse(TEXT("the player can stay"), Game.Prompt->GetDeclineText().IsEmpty());
            Game.Prompt->Answer(EMythicPromptAnswer::Declined);
            TestFalse(TEXT("staying closes the prompt"), Game.Prompt->IsActivated() || Game.Prompt->IsAsking());

            World->Block();
            Game.AskToQuit();
            Game.Prompt->Answer(EMythicPromptAnswer::Confirmed);
            TestTrue(TEXT("the prompt stays while the game saves"), Game.Prompt->IsActivated() && Game.Prompt->IsAsking());
            TestTrue(TEXT("the only choice while saving is to stay"), Game.Prompt->GetConfirmText().IsEmpty());
            TestFalse(TEXT("closing the window waits for the save"), Game.HandleWindowClose());
        });
        Steps.When(TEXT("the failed save"), Failed, [this, World] {
            auto &Game = *World->Game;
            TestEqual(TEXT("a failed save closes nothing"), Game.Quits, 0);
            TestTrue(TEXT("closing the window now quits"), Game.HandleWindowClose());
            Game.Prompt->DeactivateWidget();
            TestTrue(TEXT("backing out returns to the game"), World->Saves->HasWorldToSave());
            TestFalse(TEXT("closing the window later saves again"), Game.HandleWindowClose());
        });
        Steps.When(TEXT("the second failure"), Failed, [this, World] {
            World->Game->Prompt->Answer(EMythicPromptAnswer::Confirmed);
            TestEqual(TEXT("the player can quit without saving"), World->Game->Quits, 1);
            World->Unblock();
            World->Game->SaveAndQuit();
        });
        Steps.When(TEXT("the game to close"), [World] { return World->Game->Quits == 2; }, [this, World] {
            TestFalse(TEXT("the world was saved before the game closed"), World->Saves->HasWorldToSave());
            TestFalse(TEXT("a committed departure has no live Stay action"), World->Game->Prompt->IsAsking());
            World->Game->Prompt->RequestBack();
            TestTrue(TEXT("back cannot uncover play after saving"), World->Game->Prompt->IsActivated());
            World->Game->SaveAndQuit();
            TestEqual(TEXT("with nothing to save the game closes at once"), World->Game->Quits, 3);
        });
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPooledPromptTest, "Mythic.UI.ConfirmPrompt", MythicLeaveWorldTestsPrivate::LeaveTestFlags)

bool FMythicPooledPromptTest::RunTest(const FString &) {
    FMythicNpcTestWorld World;
    auto *Game = NewObject<UMythicLeaveTestGame>(GEngine);
    World.Game.Reset(Game);
    if (!World.Open(*this)) return false;
    auto *Prompt = Game->OpenLeavePrompt();
    if (!TestNotNull(TEXT("the shipped prompt opens"), Prompt)) return false;
    // Standalone test worlds have no viewport player to trigger CommonUI's input setup.
    if (!Prompt->CloseBtn->OnClicked().IsBoundToObject(Prompt)) Prompt->NativeOnInitialized();

    const FText Words = FText::FromString(TEXT("Words"));
    TArray<EMythicPromptAnswer> Answers;
    const auto Record = FMythicPromptAnswered::CreateLambda([&Answers](EMythicPromptAnswer Answer) { Answers.Add(Answer); });
    Prompt->Ask(Words, Words, Words, Words, Record);
    Prompt->OnConfirm.AddDynamic(Game, &UMythicLeaveTestGame::CountConfirmed);
    Prompt->DeactivateWidget();
    TestTrue(TEXT("closing the prompt is an answer"), Answers == TArray{EMythicPromptAnswer::Dismissed});

    Prompt = Game->OpenLeavePrompt();
    Prompt->Ask(Words, Words, Words, Words);
    Prompt->Answer(EMythicPromptAnswer::Confirmed);
    TestEqual(TEXT("an earlier question's listeners do not hear a later yes"), Game->Confirmed + Answers.Num(), 1);
    TestFalse(TEXT("an answer closes the prompt"), Prompt->IsActivated());

    Prompt = Game->OpenLeavePrompt();
    Prompt->SetQuestion(Words, Words, Words, Words);
    Prompt->OnConfirm.AddDynamic(Game, &UMythicLeaveTestGame::CountConfirmed);
    Prompt->Answer(EMythicPromptAnswer::Confirmed);
    Prompt->Answer(EMythicPromptAnswer::Confirmed);
    TestEqual(TEXT("one question takes one answer"), Game->Confirmed, 1);

    Prompt = Game->OpenLeavePrompt();
    Prompt->Ask(Words, Words, FText(), Words);
    TestEqual(TEXT("an acknowledgement has no separate commands"), Prompt->PageHints->GetVisibility(), ESlateVisibility::Collapsed);
    TestTrue(TEXT("the acknowledgement carries the current accept binding"),
        Prompt->CloseBtn->Shortcut && Prompt->ChooseSymbol->GetEnhancedInputAction()
        && Prompt->CloseBtn->Shortcut->GetEnhancedInputAction() == Prompt->ChooseSymbol->GetEnhancedInputAction());
    TestTrue(TEXT("the one button is ready"), Prompt->NativeGetDesiredFocusTarget() == Prompt->CloseBtn.Get());
    Prompt->Answer(EMythicPromptAnswer::Declined);
    Prompt = Game->OpenLeavePrompt();
    int32 Count = 0;
    FMythicPromptChoice Before{Words, nullptr, FSimpleDelegate::CreateLambda([&Count] { ++Count; })};
    Prompt->AskChoices(Words, Words, Words, {Before, Before});
    TestEqual(TEXT("several choices bring the navigation hints back"), Prompt->PageHints->GetVisibility(), ESlateVisibility::HitTestInvisible);
    auto *List = Prompt->ChoiceList.Get();
    if (!TestTrue(TEXT("two options appear"), List && List->GetChildrenCount() == 2)) return false;
    auto *First = CastChecked<UMythicJourneyButton>(List->GetChildAt(0));
    auto *Second = CastChecked<UMythicJourneyButton>(List->GetChildAt(1));
    Prompt->AskChoices(Words, Words, Words, {{Words, nullptr, FSimpleDelegate::CreateLambda([&] {
        Count += 10;
        Prompt->Ask(Words, Words, Words, Words, Record);
    })}});
    if (!TestEqual(TEXT("only the current option remains"), List->GetChildrenCount(), 1)) return false;
    auto *Current = CastChecked<UMythicJourneyButton>(List->GetChildAt(0));
    TestTrue(TEXT("the button is reused"), Current == First || Current == Second);
    TestTrue(TEXT("the choice listens to its own question"), Current->OnClicked().IsBoundToObject(Prompt));
    Prompt->Choose(Current == First ? Second : First);
    TestEqual(TEXT("the retired button is inert"), Count, 0);
    Prompt->Choose(Current);
    Prompt->Choose(Current);
    TestEqual(TEXT("only the current answer fires, once"), Count, 10);
    TestEqual(TEXT("a follow-up question keeps both commands"), Prompt->PageHints->GetVisibility(), ESlateVisibility::HitTestInvisible);
    TestTrue(TEXT("the follow-up stays open on Cancel"), Prompt->IsActivated()
        && Prompt->NativeGetDesiredFocusTarget() == Prompt->CloseBtn.Get());
    Prompt->Answer(EMythicPromptAnswer::Declined);
    TestTrue(TEXT("declining the follow-up reaches the current listener"), Answers ==
        TArray{EMythicPromptAnswer::Dismissed, EMythicPromptAnswer::Declined});
    TestTrue(TEXT("no prompt actions retained"), Prompt->ChoiceActions.IsEmpty());

    return true;
}
#endif
