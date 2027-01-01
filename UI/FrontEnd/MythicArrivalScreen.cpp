// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicArrivalScreen.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "CommonInputSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/NamedSlot.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "LoadingScreenManager.h"
#include "MoviePlayer.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "System/MythicGameInstance.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UObject/ObjectInstancingGraph.h"

bool UMythicArrivalScreen::ShouldShowLoadingScreen(FString &Reason) const {
    if (bRevealed) return false;
    const auto *Player = CastChecked<APlayerController>(GetOwner());
    const auto *State = Player->GetPlayerState<APlayerState>();
    if (!State || !State->IsOnlyASpectator()) {
        if (!IsValid(Player->GetPawn())) {
            OutfitDeadline.Reset();
            Reason = TEXT("Restoring the local player");
            return true;
        }
        const auto *Body = Player->GetPawn<AMythicCharacter_Player>();
        FVector Anchor;
        if (Body && Body->GetPendingSpawnGroundingAnchor(Anchor)) {
            OutfitDeadline.Reset();
            Reason = TEXT("Waiting for safe ground");
            return true;
        }
        if (Body && Body->AppearanceRenderer && !Body->AppearanceRenderer->IsReadyForArrival()) {
            // Placement can take longer than the entire outfit allowance.
            const double Now = GetWorld()->GetRealTimeSeconds();
            if (!OutfitDeadline) OutfitDeadline = Now + GetDefault<UMythicAppearanceSettings>()->ArrivalOutfitSeconds;
            if (Now < *OutfitDeadline) {
                Reason = TEXT("Waiting for the first dressed pose");
                return true;
            }
        }
    }
    // Later outfit changes and mounts must leave play uninterrupted.
    bRevealed = true;
    return false;
}

FText UMythicArrivalScreen::GetLoadingScreenStatus() const {
    if (OutfitDeadline) return NSLOCTEXT("MythicArrival", "Outfit", "Preparing gear");
    // The server assigns a seat after restoring inventory and condition, before choosing a landing.
    const auto *State = CastChecked<APlayerController>(GetOwner())->GetPlayerState<AMythicPlayerState>();
    return State && State->GetPartySeat().Number ? NSLOCTEXT("MythicArrival", "Ground", "Finding safe ground")
        : NSLOCTEXT("MythicArrival", "Restore", "Restoring character");
}

// World Partition can synchronously flush the first cells after MoviePlayer hands back the window.
// Own the engine's pause delegates only while this viewport has its travel layer.
struct FMythicTravelPause {
    explicit FMythicTravelPause(UGameViewportClient &Client)
        : Viewport(&Client), PreviousBegin(GEngine->BeginStreamingPauseDelegate), PreviousEnd(GEngine->EndStreamingPauseDelegate) {
        Begin.BindRaw(this, &FMythicTravelPause::Start);
        End.BindRaw(this, &FMythicTravelPause::Finish);
        GEngine->RegisterBeginStreamingPauseRenderingDelegate(&Begin);
        GEngine->RegisterEndStreamingPauseRenderingDelegate(&End);
    }

    ~FMythicTravelPause() {
        if (!GEngine) return;
        if (GEngine->BeginStreamingPauseDelegate == &Begin) GEngine->RegisterBeginStreamingPauseRenderingDelegate(PreviousBegin);
        if (GEngine->EndStreamingPauseDelegate == &End) GEngine->RegisterEndStreamingPauseRenderingDelegate(PreviousEnd);
    }

private:
    void Start(FViewport *Target) {
        if (++Depth > 1) return;
        bUseDefault = !Viewport.IsValid() || Viewport->Viewport != Target || !Viewport->bDisableWorldRendering;
        if (bUseDefault) {
            if (PreviousBegin) PreviousBegin->ExecuteIfBound(Target);
            return;
        }

        // PlayMovie asks PrepareBlockingView for the current phase. Do not interrupt a movie already in progress.
        auto *Movies = GetMoviePlayer();
        bStarted = Movies && Movies->IsInitialized() && !Movies->IsMovieCurrentlyPlaying()
            && !Movies->LoadingScreenIsPrepared() && Movies->PlayMovie();
    }

    void Finish() {
        if (Depth == 0 || --Depth > 0) return;
        if (bUseDefault) {
            if (PreviousEnd) PreviousEnd->ExecuteIfBound();
        } else if (bStarted) {
            bStarted = false;
            GetMoviePlayerRef().WaitForMovieToFinish();
        }
    }

    TWeakObjectPtr<UGameViewportClient> Viewport;
    FBeginStreamingPauseDelegate *PreviousBegin;
    FEndStreamingPauseDelegate *PreviousEnd;
    FBeginStreamingPauseDelegate Begin;
    FEndStreamingPauseDelegate End;
    int32 Depth = 0;
    bool bUseDefault = false;
    bool bStarted = false;
};

void UMythicTravelScreen::NativeConstruct() {
    Super::NativeConstruct();
    if (DefaultStatus.IsEmpty()) DefaultStatus = TravelState->GetText();
    Loader = UGameInstance::GetSubsystem<ULoadingScreenManager>(GetGameInstance());
    if (Loader.IsValid()) {
        Loader->OnLoadingStatusChanged.AddUObject(this, &ThisClass::ChangeStatus);
        Loader->OnConnectionAvailabilityChanged.AddUObject(this, &ThisClass::UpdateCancel);
        if (Loader->IsDeparting()) {
            Loader->OnDepartureBlend.AddWeakLambda(this, [this](float Cover) {
                // The departing page can still have input hints under this caption.
                Marker->SetRenderOpacity(FMath::SmoothStep(.5f, 1.f, Cover));
            });
        }
    }
    ReadJourney();
    PresentStatus();
    UpdateCancel();
    if (IsMoviePlayerEnabled()) {
        GetMoviePlayerRef().OnPrepareLoadingScreen().AddUObject(this, &ThisClass::PrepareBlockingView);
        if (!GIsEditor && GEngine && GEngine->GameViewport && GEngine->GameViewport == GetGameInstance()->GetGameViewportClient()) {
            StreamingPause = MakeShared<FMythicTravelPause>(*GEngine->GameViewport);
        }
    }
}

void UMythicTravelScreen::UpdateCancel() {
    if (!Loader.IsValid() || !Loader->CanCancelConnection()) {
        if (CancelButton) {
            CancelButton->SetIsEnabled(false);
            UMythicUIManagerSubsystem::Transition(ConnectionArea, ESlateVisibility::Collapsed,
                FSimpleDelegate::CreateUObject(this, &ThisClass::ReleaseCancel));
        }
        return;
    }
    if (CancelButton) {
        CancelButton->SetIsEnabled(true);
        UMythicUIManagerSubsystem::Transition(ConnectionArea, ESlateVisibility::SelfHitTestInvisible);
        return;
    }
    auto *Controller = GetGameInstance()->GetFirstLocalPlayerController();
    if (!Controller) return;
    // CommonLoadingScreen belongs to the game instance, before the destination has a local player.
    CommandPool.SetWorld(Controller->GetWorld());
    CommandPool.SetDefaultPlayerController(Controller);
    const auto ButtonClass = FMythicUIStyle::Get().ActionButtonClass.LoadSynchronous();
    CancelButton = CommandPool.GetOrCreateInstance<UMythicBoundActionButton>(ButtonClass);
    if (!CancelButton) return;

    ConnectionSlot->SetContent(CancelButton);
    CancelButton->SetIsEnabled(true);
    CancelButton->SetPrimaryVerb(true);
    CancelButton->SetActionBarPromptOnly(false);
    CancelButton->SetLabelOverride(NSLOCTEXT("MythicArrival", "Cancel", "Cancel"));
    CancelButton->SetGlyphEnhancedAction(ICommonInputModule::GetSettings().GetEnhancedInputBackAction());
    // The loading input processor owns Back. Pointer focus must not latch after dragging off the only command.
    CancelButton->SetIsFocusable(false);
    CancelButton->OnClicked().AddUObject(Loader.Get(), &ULoadingScreenManager::CancelConnection);
    Loader->ConnectionControl = CancelButton->TakeWidget();
    // After a gamepad warp, the first real move can reach the loader without a CommonUI hover.
    CancelButton->SetRoutedHover(false);
    Loader->OnConnectionPointer.BindWeakLambda(this, [this](bool bInside) {
        if (!CancelButton || !CancelButton->GetIsEnabled()) return;
        if (bInside) {
            if (auto *Input = UCommonInputSubsystem::Get(CancelButton->GetOwningLocalPlayer())) {
                Input->SetCurrentInputType(ECommonInputType::MouseAndKeyboard);
            }
        }
        CancelButton->SetRoutedHover(bInside);
    });
    Loader->OnLoadingKey.BindWeakLambda(this, [this](const FKey &Key) {
        if (CancelButton) CancelButton->SetRoutedHover(false);
        auto *Player = GetGameInstance()->GetFirstGamePlayer();
        const auto *Router = ULocalPlayer::GetSubsystem<UMythicUIActionRouter>(Player);
        if (Loader.IsValid() && (Key == EKeys::Escape || (Router && Router->IsBackKey(Key)))) Loader->CancelConnection();
    });
    UMythicUIManagerSubsystem::Transition(ConnectionArea, ESlateVisibility::SelfHitTestInvisible);
}

void UMythicTravelScreen::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    CommandPool.ReleaseAllSlateResources();
}

void UMythicTravelScreen::ReleaseCancel() {
    if (!CancelButton) return;
    if (Loader.IsValid()) {
        Loader->ConnectionControl.Reset();
        Loader->OnLoadingKey.Unbind();
        Loader->OnConnectionPointer.Unbind();
        CancelButton->OnClicked().RemoveAll(Loader.Get());
    }
    UMythicUIManagerSubsystem::CancelTransition(ConnectionArea);
    ConnectionArea->SetVisibility(ESlateVisibility::Collapsed);
    CancelButton->SetRoutedHover({});
    ConnectionSlot->SetContent(nullptr);
    CommandPool.Release(CancelButton, true);
    CancelButton = nullptr;
}

bool UMythicTravelScreen::ReadJourney() {
    const auto *Game = Cast<UMythicGameInstance>(GetGameInstance());
    const auto *World = GetWorld();
    const bool bLeavingWorld = Loader.IsValid() && Loader->IsDeparting() && World && UMythicAuthorityWorldSubsystem::IsPlayMap(*World);
    if (!bLeavingWorld && !(Game && Game->IsReturningToJoin())) return false;
    // The title consumes the reason before the loading layer fully dissolves.
    DefaultStatus = NSLOCTEXT("MythicArrival", "Returning", "Returning");
    return true;
}

void UMythicTravelScreen::PrepareBlockingView() {
    // The loading thread can paint material time while LoadMap owns the game thread.
    // Give it an independent root without a UUserWidget tick or the live status fade.
    if (!IsInGameThread() || !WidgetTree || !WidgetTree->RootWidget) return;
    ReleaseCancel();
    if (ReadJourney()) {
        TravelState->SetText(DefaultStatus);
        TravelDestination->SetVisibility(ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::CancelTransition(Marker);
        Marker->SetRenderOpacity(1.f);
        Marker->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    if (!BlockingView) {
        FObjectInstancingGraph Graph;
        BlockingView = NewObject<UWidgetTree>(this, WidgetTree->GetClass(), NAME_None, RF_Transient,
            WidgetTree, false, &Graph);
    }
    // A later flush reuses this tree after the destination and phase may have changed.
    const FText Status = Loader.IsValid() ? Loader->GetLoadingStatus() : FText();
    if (auto *Label = Cast<UCommonTextBlock>(BlockingView->FindWidget(TravelState->GetFName()))) {
        Label->SetText(Status.IsEmpty() ? DefaultStatus : Status);
    }
    if (auto *Name = Cast<UCommonTextBlock>(BlockingView->FindWidget(TravelDestination->GetFName()))) {
        Name->SetText(TravelDestination->GetText());
        Name->SetVisibility(Status.IsEmpty() ? ESlateVisibility::Collapsed : TravelDestination->GetVisibility());
    }
    if (auto *Block = BlockingView->FindWidget(Marker->GetFName())) {
        Block->SetRenderOpacity(1.f);
        Block->SetVisibility(Status.IsEmpty() && Loader.IsValid() && Loader->IsStartupCover()
            ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
    FLoadingScreenAttributes Screen;
    Screen.WidgetLoadingScreen = BlockingView->RootWidget->TakeWidget();
    auto &Movies = GetMoviePlayerRef();
    Movies.SetViewportDPIScale(UWidgetLayoutLibrary::GetViewportScale(this));
    Movies.SetupLoadingScreen(Screen);
}

void UMythicTravelScreen::NativeDestruct() {
    StreamingPause.Reset();
    ReleaseCancel();
    if (auto *Movies = IsMoviePlayerEnabled() ? GetMoviePlayer() : nullptr) {
        Movies->OnPrepareLoadingScreen().RemoveAll(this);
    }
    if (BlockingView) {
        BlockingView->RootWidget->ReleaseSlateResources(true);
        BlockingView = nullptr;
    }
    if (Loader.IsValid()) {
        Loader->OnLoadingStatusChanged.RemoveAll(this);
        Loader->OnConnectionAvailabilityChanged.RemoveAll(this);
        Loader->OnDepartureBlend.RemoveAll(this);
    }
    Loader.Reset();
    UMythicUIManagerSubsystem::CancelTransition(Marker);
    Super::NativeDestruct();
}

void UMythicTravelScreen::ChangeStatus() {
    if (Loader.IsValid() && Loader->IsRevealingWorld()) {
        UMythicUIManagerSubsystem::CancelTransition(Marker);
        UMythicUIManagerSubsystem::Transition(Marker, ESlateVisibility::Collapsed);
        return;
    }
    // The movie may already have shown the return caption before the live tree gets its next event.
    if (Loader.IsValid() && Loader->GetLoadingStatus().IsEmpty() && Marker->IsVisible()
        && !TravelDestination->IsVisible() && TravelState->GetText().IdenticalTo(DefaultStatus)) {
        UMythicUIManagerSubsystem::Transition(Marker, ESlateVisibility::HitTestInvisible);
        return;
    }
    UMythicUIManagerSubsystem::Transition(Marker, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PresentStatus));
}

void UMythicTravelScreen::PresentStatus() {
    // The dots share the caption's fade, including when a phase finishes before its first paint.
    const FText Status = Loader.IsValid() ? Loader->GetLoadingStatus() : FText::GetEmpty();
    if (Status.IsEmpty() && Loader.IsValid() && Loader->IsStartupCover()) {
        Marker->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    TravelState->SetText(Status.IsEmpty() ? DefaultStatus : Status);
    const UWorld *World = GetWorld();
    const FText &Name = GetDefault<UMythicSessionSettings>()->StartingWorldName;
    const bool bKnown = !Status.IsEmpty() && !Name.IsEmpty() && World && UMythicAuthorityWorldSubsystem::IsPlayMap(*World);
    TravelDestination->SetText(Name);
    TravelDestination->SetVisibility(bKnown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Loader.IsValid() && Loader->IsDeparting()) {
        Marker->SetRenderOpacity(0.f);
        Marker->SetVisibility(ESlateVisibility::HitTestInvisible);
        return;
    }
    UMythicUIManagerSubsystem::Transition(Marker, ESlateVisibility::HitTestInvisible);
}
