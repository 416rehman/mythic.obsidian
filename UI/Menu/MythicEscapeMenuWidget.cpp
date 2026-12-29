// Copyright Stellar Games. All Rights Reserved.

#include "MythicEscapeMenuWidget.h"

#include "CommonActionWidget.h"
#include "CommonButtonBase.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonTextBlock.h"
#include "Kismet/GameplayStatics.h"
#include "System/MythicGameInstance.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Widgets/CommonActivatableWidgetContainer.h"

#define LOCTEXT_NAMESPACE "MythicEscape"

void UMythicEscapeMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::BindNavigation(*ChooseSymbol, *DismissSymbol);
    const auto Bind = [this](UCommonButtonBase *Button, const FText &Caption, auto Action) {
        FMythicUIStyle::SetCommand(Button, Caption);
        Button->OnClicked().AddWeakLambda(this, [this, Button, Action] {
            if (!IsActivated() || ContentStack->GetNumWidgets()) return;
            ReturnFocus = Button;
            Action();
        });
        Button->OnFocusReceived().AddWeakLambda(this, [this, Button] { ReturnFocus = Button; });
    };
    Bind(ResumeBtn, LOCTEXT("Resume", "Resume"), [this] { DeactivateWidget(); });
    Bind(PartyBtn, LOCTEXT("Party", "Party"), [this] { OpenPage(PartyScreenClass); });
    Bind(SettingsBtn, LOCTEXT("Settings", "Settings"), [this] { OpenSettings(); });
    Bind(MainMenuBtn, LOCTEXT("Return", "Return to title"), [this] { GetGameInstance<UMythicGameInstance>()->AskToReturnToTitle(); });
    Bind(QuitBtn, LOCTEXT("Quit", "Quit to desktop"), [this] { GetGameInstance<UMythicGameInstance>()->AskToQuit(); });

    ContentStack->OnDisplayedWidgetChanged().AddWeakLambda(this, [this](UCommonActivatableWidget *) {
        HandleStackTransition();
    });
}

void UMythicEscapeMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    if (GetWorld()->GetNetMode() == NM_Standalone && !UGameplayStatics::IsGamePaused(this)) {
        bPausedHere = UGameplayStatics::SetGamePaused(this, true);
    }
    Txt_Title->SetText(UGameplayStatics::IsGamePaused(this) ? LOCTEXT("Paused", "Paused") : LOCTEXT("Live", "Game menu"));
    ReturnFocus = ResumeBtn;
    HandleStackTransition();
}

void UMythicEscapeMenuWidget::NativeOnDeactivated() {
    UMythicUIManagerSubsystem::CancelTransition(PausePlate);
    if (bPausedHere) {
        bPausedHere = false;
        UGameplayStatics::SetGamePaused(this, false);
    }
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    Super::NativeOnDeactivated();
}

void UMythicEscapeMenuWidget::OpenSettings() {
    ReturnFocus = SettingsBtn;
    OpenPage(SettingsScreenClass);
}

void UMythicEscapeMenuWidget::Reveal() {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Unfold || (Settings && Settings->GetReducedInterfaceMotion())) {
        UMythicUIManagerSubsystem::Transition(PausePlate, ESlateVisibility::SelfHitTestInvisible);
        return;
    }

    // The authored track restores the opacity it found before the first key.
    UMythicUIManagerSubsystem::CancelTransition(PausePlate);
    PausePlate->SetRenderOpacity(1.f);
    PausePlate->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    PlayAnimation(Unfold);
}

UWidget *UMythicEscapeMenuWidget::NativeGetDesiredFocusTarget() const {
    if (ContentStack && ContentStack->GetNumWidgets() > 0) return nullptr;
    if (UWidget *Last = ReturnFocus.Get(); Last && Last->GetIsEnabled() && Last->IsVisible()) return Last;
    return ResumeBtn;
}

void UMythicEscapeMenuWidget::OpenPage(TSubclassOf<UCommonActivatableWidget> Page) {
    if (!Page || !ContentStack->AddWidget(Page)) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }
    HandleStackTransition();
}

void UMythicEscapeMenuWidget::HandleStackTransition() {
    const bool bHasPage = ContentStack->GetNumWidgets() > 0;
    ContentStack->SetVisibility(bHasPage ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (bHasPage) {
        if (Unfold && IsAnimationPlaying(Unfold)) StopAnimation(Unfold);
        UMythicUIManagerSubsystem::Transition(PausePlate, ESlateVisibility::Collapsed);
    } else if (IsActivated()) {
        Reveal();
        RequestRefreshFocus();
    }
}

#undef LOCTEXT_NAMESPACE
