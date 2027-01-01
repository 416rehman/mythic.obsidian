// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicGameInstance.h"

#include "GameMapsSettings.h"
#include "LoadingScreenManager.h"
#include "CommonSessionSubsystem.h"
#include "UI/MythicUIKit.h"
#include "UI/Settings/MythicUserSettings.h"
#include "System/MythicAssetManager.h"
#include "Engine/AssetManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Mythic.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "Streaming/ServerStreamingLevelsVisibility.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "Player/MythicLocalPlayer.h"
#include "GameModes/MythicGameMode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameInstance)

namespace {
void BeginLocalTravel(UMythicGameInstance &Game, FSimpleDelegate Travel) {
    auto *Loader = Game.GetSubsystem<ULoadingScreenManager>();
    if (!Loader) {
        Travel.ExecuteIfBound();
        return;
    }
    const auto *Settings = UMythicUserSettings::Get();
    const auto *Kit = UMythicUIKit::Get();
    const auto &Style = FMythicUIStyle::Get();
    const float Duration = Kit ? Kit->DepartureSeconds : Style.RevealSeconds;
    const bool bReduced = Settings && Settings->GetReducedInterfaceMotion();
    Loader->BeginDeparture(bReduced ? FMath::Min(Style.ReducedFadeSeconds, Duration) : Duration, MoveTemp(Travel));
}
}

FPrimaryAssetId UMythicGameInstance::GetPlayMapId() {
    return FPrimaryAssetId(UAssetManager::MapType, FName(*UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server)));
}

void UMythicGameInstance::ContinueGame() {
    UWorld *World = GetWorld();
    if (!World || World->IsNetMode(NM_Client) || UMythicAuthorityWorldSubsystem::IsPlayMap(*World)) return;
    // CommonLoadingScreen owns travel and the character's grounding task holds it through arrival.
    BeginLocalTravel(*this, FSimpleDelegate::CreateWeakLambda(World, [World] {
        UGameplayStatics::OpenLevel(World, GetPlayMapId().PrimaryAssetName);
    }));
}

void UMythicGameInstance::ResetGameAndJoinRequestedSession() {
    if (!GetRequestedSession()) return;
    if (GetWorld() && UMythicAuthorityWorldSubsystem::IsPlayMap(*GetWorld())) {
        auto *Prompt = OpenLeavePrompt();
        if (!Prompt) return;
        Prompt->Ask(NSLOCTEXT("Mythic", "LeaveForInvite", "Leave to review the invitation?"), DescribeQuitting(),
            NSLOCTEXT("Mythic", "ReviewInvitation", "Save and leave"), NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
            FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
                if (Answer == EMythicPromptAnswer::Confirmed) SaveAndLeave(ELeaveDestination::Title);
                else SetRequestedSession(nullptr);
            }));
    } else {
        OnInvitation.Broadcast();
    }
}

UMythicGameInstance::FTravelProblem UMythicGameInstance::TakeJourneyError() {
    auto Result = MoveTemp(JourneyError);
    JourneyError = {};
    return Result;
}

void UMythicGameInstance::ReportJourneyError(UWorld *World, const FTravelProblem &Problem) {
    if (!World || World->GetGameInstance() != this || World->GetNetMode() == NM_DedicatedServer) return;
    if (OnJourneyError.IsBound()) OnJourneyError.Broadcast(Problem);
    else JourneyError = Problem;
}

void UMythicGameInstance::Init() {
    Super::Init();
    if (auto *Sessions = GetSubsystem<UCommonSessionSubsystem>()) {
        Sessions->OnTravelReady.BindWeakLambda(this, [this](FSimpleDelegate Start) {
            BeginLocalTravel(*this, MoveTemp(Start));
        });
    }
#if WITH_EDITOR
    // Some stats start at a number from project settings, which may have changed since the last play session.
    UMythicAssetManager::Get().ForgetStatRules();
#endif
    if (GEngine) {
        GEngine->OnTravelFailure().AddWeakLambda(this, [this](UWorld *World, ETravelFailure::Type Kind, const FString &) {
            const bool bConnecting = Kind == ETravelFailure::PendingNetGameCreateFailure;
            const auto Reason = bConnecting ? NSLOCTEXT("Mythic", "ConnectionStartError", "Could not start a connection.")
                : NSLOCTEXT("Mythic", "TravelError", "Could not open the world. Check that it is installed.");
            ReportJourneyError(World, {Reason, bConnecting});
        });
        GEngine->OnNetworkFailure().AddWeakLambda(this, [this](UWorld *World, UNetDriver *Driver, ENetworkFailure::Type Kind,
                                                             const FString &) {
            // The reservation client reports its own refusal. The player is still in the directory.
            if (Driver && Driver->GetNetDriverDefinition() == NAME_BeaconNetDriver) return;
            // The pending driver can time out before it has a world. Route it to only its own game.
            const FWorldContext *Pending = Driver ? GEngine->GetWorldContextFromPendingNetGameNetDriver(Driver) : nullptr;
            if (Pending && Pending->OwningGameInstance != this) return;
            // Closing the connection also fires generic failures. The next controller shows the host's reason.
            const auto *Local = Cast<UMythicLocalPlayer>(GetFirstGamePlayer());
            if (!Pending && World && World->GetGameInstance() == this && Local && Local->HasVisitNotice()) {
                JourneyError = {FText(), true};
                return;
            }
            FText Reason;
            if (Kind == ENetworkFailure::OutdatedClient || Kind == ENetworkFailure::OutdatedServer) {
                Reason = NSLOCTEXT("Mythic", "NetworkVersion", "Everyone needs the same game version.");
            } else if (Pending || Kind == ENetworkFailure::PendingConnectionFailure) {
                Reason = NSLOCTEXT("Mythic", "JoinFailed", "Game unreachable.");
            } else {
                Reason = NSLOCTEXT("Mythic", "NetworkLost", "Connection lost. Check your connection.");
            }

            // HandleDisconnect replaces the standalone title. The outgoing widget would lose this message.
            if (Pending && Pending->WorldType == EWorldType::Game) JourneyError = {Reason, true};
            else ReportJourneyError(Pending ? Pending->World() : World, {Reason, true});
        });
    }
    FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnWorldBeginTearDown);
}

void UMythicGameInstance::OnStart() {
    Super::OnStart();
    // Network PIE assigns identities before play. A second EOS login races the listen session's AutoLogin.
    const UWorld *World = GetWorld();
    const bool bNetworkPreview = World && World->WorldType == EWorldType::PIE && World->GetNetMode() != NM_Standalone;
    if (auto *Player = Cast<UMythicLocalPlayer>(GetFirstGamePlayer()); Player && !bNetworkPreview) {
        Player->LoginToOnlineService();
    }
    if (auto *Viewport = GetGameViewportClient()) {
        Viewport->OnWindowCloseRequested().BindUObject(this, &ThisClass::HandleWindowClose);
    }
}

void UMythicGameInstance::Shutdown() {
    if (auto *Sessions = GetSubsystem<UCommonSessionSubsystem>()) Sessions->OnTravelReady.Unbind();
    if (GEngine) {
        GEngine->OnNetworkFailure().RemoveAll(this);
        GEngine->OnTravelFailure().RemoveAll(this);
    }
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
        return NSLOCTEXT("Mythic", "NoWorldSlot", "This world won’t be saved.");
    }
    const int32 Guests = World->GetNumPlayerControllers() - GetNumLocalPlayers();
    if (Guests <= 0) return NSLOCTEXT("Mythic", "QuitAlone", "Your world and character are saved first.");
    return FText::Format(NSLOCTEXT("Mythic", "QuitAsHost",
        "Your world and everyone in it are saved first. {0}|plural(one=The other player returns,other=The other {0} players return) to the main menu."),
        Guests);
}

void UMythicGameInstance::AskToQuit() {
    AskToLeave(ELeaveDestination::Desktop);
}

void UMythicGameInstance::AskToReturnToTitle() {
    AskToLeave(ELeaveDestination::Title);
}

void UMythicGameInstance::ReturnFromVisit() {
    JourneyError = {FText(), true};
    BeginLocalTravel(*this, FSimpleDelegate::CreateUObject(this, &ThisClass::ReturnToMainMenu));
}

void UMythicGameInstance::AskToLeave(ELeaveDestination Destination) {
    auto *Prompt = OpenLeavePrompt();
    if (!Prompt) return;

    const bool bTitle = Destination == ELeaveDestination::Title;
    Prompt->Ask(bTitle ? NSLOCTEXT("Mythic", "ReturnTitle", "Return to title?")
                       : NSLOCTEXT("Mythic", "QuitPromptTitle", "Quit to desktop?"),
        DescribeQuitting(), bTitle ? NSLOCTEXT("Mythic", "LeaveWorld", "Leave")
                                   : NSLOCTEXT("Mythic", "QuitPromptYes", "Quit"),
        NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this, Destination](EMythicPromptAnswer Answer) {
            if (Answer == EMythicPromptAnswer::Confirmed) SaveAndLeave(Destination);
        }));
}

void UMythicGameInstance::SaveAndQuit() {
    SaveAndLeave(ELeaveDestination::Desktop);
}

void UMythicGameInstance::SaveAndLeave(ELeaveDestination Destination) {
    auto *Saves = GetSubsystem<UMythicSaveGameSubsystem>();
    bSaveFailed = false;
    if (Saves->HasWorldToSave()) {
        if (auto *Prompt = OpenLeavePrompt()) {
            LeavePrompt = Prompt;
            Prompt->AwaitSave(NSLOCTEXT("Mythic", "SavingTitle", "Saving your game"),
                Destination == ELeaveDestination::Title
                    ? NSLOCTEXT("Mythic", "SavingToTitle", "You’ll return to the title screen when the save finishes.")
                    : NSLOCTEXT("Mythic", "SavingBody", "The game closes when this is done."),
                NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
                FMythicPromptAnswered::CreateWeakLambda(Saves, [Saves](EMythicPromptAnswer) { Saves->CancelLeaving(); }));
        }
    }
    Saves->LeaveWorld(FMythicWorldLeft::CreateUObject(this, &ThisClass::FinishLeaving, Destination));
}

void UMythicGameInstance::FinishLeaving(EMythicWorldLeave Outcome, ELeaveDestination Destination) {
    if (Outcome != EMythicWorldLeave::Failed) {
        if (auto *Prompt = LeavePrompt.Get()) Prompt->CommitDeparture();
        if (Destination == ELeaveDestination::Title) {
            // Give guests the host's fade to leave while the connection can still carry the save result.
            if (auto *World = GetWorld(); World && Outcome == EMythicWorldLeave::Saved) {
                if (auto *Mode = World->GetAuthGameMode<AMythicGameMode>()) Mode->SendPlayersHome(Outcome);
            }
            BeginLocalTravel(*this, FSimpleDelegate::CreateUObject(this, &ThisClass::ReturnToMainMenu));
        } else {
            QuitToDesktop();
        }
        return;
    }
    bSaveFailed = Destination == ELeaveDestination::Desktop;
    auto *Prompt = OpenLeavePrompt();
    if (!Prompt) {
        UE_LOG(Myth, Error, TEXT("The game could not be saved and there is no screen to ask on. It stays open."));
        return;
    }
    if (Destination == ELeaveDestination::Title) {
        Prompt->Ask(NSLOCTEXT("Mythic", "ReturnFailedTitle", "Your game could not be saved"),
            NSLOCTEXT("Mythic", "ReturnFailedBody", "Your world is still open. Check the free space on your drive."),
            NSLOCTEXT("Mythic", "SaveFailedRetry", "Try Again"), NSLOCTEXT("Mythic", "QuitPromptNo", "Stay"),
            FMythicPromptAnswered::CreateWeakLambda(this, [this, Destination](EMythicPromptAnswer Answer) {
                bSaveFailed = false;
                if (Answer == EMythicPromptAnswer::Confirmed) SaveAndLeave(Destination);
            }));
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
