// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicGameInstance.h"

#include "Blueprint/UserWidget.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Mythic.h"
#include "MythicAssetManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Streaming/LevelStreamingDelegates.h"
#include "Streaming/ServerStreamingLevelsVisibility.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "World/GameDirector/MythicGamePlayerSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameInstance)

UMythicGameInstance::UMythicGameInstance(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    LoadingScreenWidget = nullptr;
}

void UMythicGameInstance::Init() {
    Super::Init();
    auto &Assets = UMythicAssetManager::Get();
#if WITH_EDITOR
    // Some stats start at a number from project settings, which may have changed since the last play session.
    Assets.ForgetStatRules();
#endif
    Assets.LoadCues();
    FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnWorldBeginTearDown);
}

void UMythicGameInstance::OnStart() {
    Super::OnStart();
    if (auto *Viewport = GetGameViewportClient()) {
        Viewport->OnWindowCloseRequested().BindUObject(this, &ThisClass::HandleWindowClose);
    }
}

void UMythicGameInstance::Shutdown() {
    FWorldDelegates::OnWorldBeginTearDown.RemoveAll(this);
    Super::Shutdown();
}

void UMythicGameInstance::OnWorldBeginTearDown(UWorld *World) {
    if (World->GetGameInstance() != this) return;
    if (auto *Saves = World->GetSubsystem<UMythicWorldSaveSubsystem>()) Saves->Close();
    if (!World->IsNetMode(NM_ListenServer)) return;

    // UE 5.9 drops the listen driver before unloading levels. Its visibility actor requires server net mode.
    if (const auto *Visibility = World->GetServerStreamingLevelsVisibility(); IsValid(Visibility)) {
        World->DestroyActor(const_cast<AServerStreamingLevelsVisibility*>(Visibility));
    }
}

FText UMythicGameInstance::DescribeQuitting() const {
    const UWorld *World = GetWorld();
    if (World->GetNetMode() == NM_Client) {
        return NSLOCTEXT("Mythic", "QuitAsGuest", "Your character is saved when you leave.");
    }
    if (!UMythicAuthorityWorldSubsystem::IsPlayMap(*World)) {
        return NSLOCTEXT("Mythic", "QuitFromMenu", "Your progress is already saved.");
    }
    if (!GetSubsystem<UMythicSaveGameSubsystem>()->HasWorldToSave()) {
        return NSLOCTEXT("Mythic", "QuitUnsaved", "Nothing in this world is saved.");
    }
    const int32 Guests = World->GetNumPlayerControllers() - GetNumLocalPlayers();
    if (Guests <= 0) return NSLOCTEXT("Mythic", "QuitAlone", "Your world and character are saved first.");
    return FText::Format(NSLOCTEXT("Mythic", "QuitAsHost",
        "Your world and everyone in it are saved first. {0}|plural(one=The other player returns,other=The other {0} players return) to the main menu."),
        Guests);
}

void UMythicGameInstance::AskToQuit() {
    auto *Prompt = OpenLeavePrompt();
    if (!Prompt) {
        SaveAndQuit();
        return;
    }
    Prompt->Ask(NSLOCTEXT("Mythic", "QuitPromptTitle", "Quit to Desktop?"), DescribeQuitting(),
        NSLOCTEXT("Mythic", "QuitPromptYes", "Quit"), NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
            if (Answer == EMythicPromptAnswer::Confirmed) SaveAndQuit();
        }));
}

void UMythicGameInstance::SaveAndQuit() {
    auto *Saves = GetSubsystem<UMythicSaveGameSubsystem>();
    if (!Saves->HasWorldToSave()) {
        QuitToDesktop();
        return;
    }
    bSaveFailed = false;
    if (auto *Prompt = OpenLeavePrompt()) {
        Prompt->Ask(NSLOCTEXT("Mythic", "SavingTitle", "Saving Your Game"),
            NSLOCTEXT("Mythic", "SavingBody", "The game closes when this is done."), {},
            NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
            FMythicPromptAnswered::CreateWeakLambda(Saves, [Saves](EMythicPromptAnswer) { Saves->CancelLeaving(); }));
    }
    Saves->LeaveWorld(FMythicWorldLeft::CreateUObject(this, &ThisClass::FinishLeaving));
}

void UMythicGameInstance::FinishLeaving(const EMythicWorldLeave Outcome) {
    if (Outcome != EMythicWorldLeave::Failed) {
        QuitToDesktop();
        return;
    }
    bSaveFailed = true;
    auto *Prompt = OpenLeavePrompt();
    if (!Prompt) {
        UE_LOG(Myth, Error, TEXT("The game could not be saved and there is no screen to ask on. It stays open."));
        return;
    }
    Prompt->Ask(NSLOCTEXT("Mythic", "SaveFailedTitle", "Your Game Could Not Be Saved"),
        NSLOCTEXT("Mythic", "SaveFailedBody",
                  "Check that the drive has free space, then try again. Quitting now loses everything since your last save."),
        NSLOCTEXT("Mythic", "SaveFailedQuit", "Quit Anyway"), NSLOCTEXT("Mythic", "SaveFailedRetry", "Try Again"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
            if (Answer == EMythicPromptAnswer::Confirmed) QuitToDesktop();
            if (Answer == EMythicPromptAnswer::Declined) SaveAndQuit();
            if (Answer == EMythicPromptAnswer::Dismissed) bSaveFailed = false;
        }));
}

bool UMythicGameInstance::HandleWindowClose() {
    // Closing the window again after a failed save is the player's answer to the prompt.
    if (bSaveFailed || !GetSubsystem<UMythicSaveGameSubsystem>()->HasWorldToSave()) return true;
    SaveAndQuit();
    return false;
}

void UMythicGameInstance::QuitToDesktop() {
    UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, false);
}

UMythicConfirmPromptWidget *UMythicGameInstance::OpenLeavePrompt() {
    // A prompt pushed this frame may not have opened yet.
    if (!LeavePrompt.IsValid() || (!LeavePrompt->IsActivated() && !LeavePrompt->IsAsking())) {
        LeavePrompt = FMythicUIStyle::PushConfirmPrompt(GetFirstGamePlayer());
    }
    return LeavePrompt.Get();
}

bool UMythicGameInstance::CanJoinRequestedSession() const {
    if (!Super::CanJoinRequestedSession()) {
        return false;
    }
    return true;
}

void UMythicGameInstance::LoadLevel(FName LevelName, TSoftClassPtr<UUserWidget> LoadingScreenWidgetClass) {
    MapName = LevelName;

    UMythicAssetManager::LoadAsync(this, LoadingScreenWidgetClass,
                                   [this](TSubclassOf<UUserWidget> LoadedClass) {
                                       OnLoadingScreenClassLoaded(LoadedClass);
                                   });
}

void UMythicGameInstance::OnLoadingScreenClassLoaded(TSubclassOf<UUserWidget> LoadedClass) {
    if (LoadedClass) {
        LoadingScreenWidget = CreateWidget<UUserWidget>(this, LoadedClass);
        if (LoadingScreenWidget) {
            auto ViewPort = GetGameViewportClient();
            if (ViewPort) {
                ViewPort->AddViewportWidgetForPlayer(GetFirstGamePlayer(), LoadingScreenWidget->TakeWidget(), 1);
            }
            else {
                LoadingScreenWidget->AddToViewport();
            }
        }
    }

    ULocalPlayer *LocalPlayer = GetFirstGamePlayer();
    UMythicGamePlayerSubsystem *GamePlayerSubsystem = LocalPlayer ? LocalPlayer->GetSubsystem<UMythicGamePlayerSubsystem>() : nullptr;
    if (GamePlayerSubsystem) {
        FLevelStreamingDelegates::OnLevelStreamingStateChanged.AddUObject(this, &UMythicGameInstance::OnLevelLoaded);
        UGameplayStatics::OpenLevel(GetWorld(), MapName, true, "");
    }
    else {
        UE_LOG(LogTemp, Error, TEXT("Failed to get the game player subsystem"));
    }
}

void UMythicGameInstance::OnLevelLoaded(UWorld *World, const ULevelStreaming *LevelStreaming, ULevel *Level, ELevelStreamingState OldState,
                                        ELevelStreamingState NewState) {
    auto IncomingMap = World->GetName();
    if (IncomingMap == MapName && NewState == ELevelStreamingState::LoadedVisible) {
        FLevelStreamingDelegates::OnLevelStreamingStateChanged.RemoveAll(this);

        if (LoadingScreenWidget) {
            LoadingScreenWidget->RemoveFromParent();
            LoadingScreenWidget = nullptr;
        }
    }
}
