// Copyright Stellar Games. All Rights Reserved.

#include "MythicHudBannerWidget.h"
#include "UI/Widgets/MythicGoldAmount.h"

#include "CommonTextBlock.h"
#include "CommonActivatableWidget.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "PrimaryGameLayout.h"
#include "UI/MythicTags_UI.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "UI/MythicUIStyle.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Components/RichTextBlock.h"

void UMythicHudBannerWidget::NativeConstruct() {
    Super::NativeConstruct();

    BannerRoot->SetVisibility(ESlateVisibility::Collapsed);
    auto *PC = GetOwningPlayer<AMythicPlayerController>();
    if (bBound || !PC) return;
    PC->OnHudNotice.AddDynamic(this, &ThisClass::HandleNotice);
    PC->OnContainerVisitChanged.AddUObject(this, &ThisClass::RefreshFocus);
    if (auto *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(PC)) {
        Menu = Layout->GetLayerWidget(UI_LAYER_MENU);
        Modal = Layout->GetLayerWidget(UI_LAYER_MODAL);
        for (auto *Layer : {Menu.Get(), Modal.Get()}) {
            if (Layer) Layer->OnDisplayedWidgetChanged().AddWeakLambda(this, [this](UCommonActivatableWidget *) { RefreshFocus(); });
        }
    }
    bBound = true;
    RefreshFocus();
}

void UMythicHudBannerWidget::NativeDestruct() {
    if (auto *PC = GetOwningPlayer<AMythicPlayerController>()) {
        PC->OnHudNotice.RemoveDynamic(this, &ThisClass::HandleNotice);
        PC->OnContainerVisitChanged.RemoveAll(this);
    }
    for (auto *Layer : {Menu.Get(), Modal.Get()}) {
        if (Layer) Layer->OnDisplayedWidgetChanged().RemoveAll(this);
    }
    Menu.Reset();
    Modal.Reset();
    bBound = false;
    bDeferred = false;
    Current = {};
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(BannerTimer);
    }
    UMythicUIManagerSubsystem::CancelTransition(BannerRoot);
    bShowing = false;
    Queue.Reset();
    Super::NativeDestruct();
}

void UMythicHudBannerWidget::RefreshFocus() {
    const auto *PC = GetOwningPlayer<AMythicPlayerController>();
    if (!PC || !GetWorld()) return;
    const auto &Visit = PC->GetContainerVisit();
    const bool bWasDeferred = bDeferred;
    bDeferred = Visit.Container || (Menu.IsValid() && Menu->GetActiveWidget()) || (Modal.IsValid() && Modal->GetActiveWidget());
    auto &Timers = GetWorld()->GetTimerManager();
    if (Visit.Container) {
        Queue.RemoveAll([&Visit](const auto &Notice) { return Notice.EndsAt(Visit.Anchor); });
        if (bShowing && Current.EndsAt(Visit.Anchor)) {
            Timers.ClearTimer(BannerTimer);
            return HideCurrent();
        }
    }
    if (bDeferred && Timers.IsTimerActive(BannerTimer)) {
        Timers.PauseTimer(BannerTimer);
        UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::Collapsed);
    } else if (!bDeferred && bWasDeferred) {
        // CommonUI can replace a conversation with a counter in the same frame.
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::Resume));
    }
}

void UMythicHudBannerWidget::Resume() {
    if (!bBound || bDeferred || !GetWorld()) return;
    if (!bShowing) return PlayNext();
    auto &Timers = GetWorld()->GetTimerManager();
    if (!Timers.IsTimerPaused(BannerTimer)) return;
    Timers.UnPauseTimer(BannerTimer);
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::HitTestInvisible);
}

void UMythicHudBannerWidget::HandleNotice(const FMythicHudNotice &Notice) {
    if (!FMythicHudNoticeRules::GoesToBanner(Notice.Kind)) {
        return;
    }
    ShowBanner(Notice);
}

void UMythicHudBannerWidget::ShowBanner(const FMythicHudNotice &Notice) {
    if (Notice.bFirstSighting) {
        const auto *Preferences = UMythicUserSettings::Get();
        if (!Preferences || !Preferences->GetAnnounceSightings()) return;
    }
    if (Notice.bUntilVisit) {
        const auto *PC = GetOwningPlayer<AMythicPlayerController>();
        if (PC && PC->GetContainerVisit().Container && Notice.EndsAt(PC->GetContainerVisit().Anchor)) return;
        if (bDeferred && bShowing && Current.EndsAt(Notice.VisitPoint)) {
            // A second completion during a menu supersedes the paused report for this bench.
            GetWorld()->GetTimerManager().ClearTimer(BannerTimer);
            HideCurrent();
        }
    }
    FMythicHudNoticeRules::QueueBanner(Queue, Notice, MaxQueued);
    if (!bShowing && !bDeferred) PlayNext();
}

void UMythicHudBannerWidget::PlayNext() {
    if (bShowing) {
        bShowing = false;
        Current = {};
        OnBannerHidden();
    }
    if (bDeferred) return;
    if (const auto *Settings = UMythicUserSettings::Get(); Settings && !Settings->GetAnnounceSightings()) {
        Queue.RemoveAll([](const auto &Notice) { return Notice.bFirstSighting; });
    }
    if (Queue.IsEmpty()) return;
    Current = MoveTemp(Queue[0]);
    Queue.RemoveAt(0);
    bShowing = true;
    const auto &Notice = Current;

    const FLinearColor Ink = Notice.Accent.Equals(FLinearColor::White) ? FMythicUIStyle::Get().Ink : Notice.Accent;
    FMythicUIStyle::SetOptionalText(Txt_Title, Notice.Text, Ink);
    BannerGold->SetPrice(Notice.Gold);
    Rich_Detail->SetText(Notice.Detail);
    Rich_Detail->SetVisibility(Notice.Detail.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::HitTestInvisible);

    // A queued page should be heard only when it reaches the player.
    using ESound = EMythicInterfaceSound;
    switch (Notice.Kind) {
    case EMythicNoticeKind::Progression:
        UMythicInterfaceAudioSubsystem::Respond(this, Notice.bFirstSighting ? ESound::Page : ESound::Equip);
        break;
    case EMythicNoticeKind::Celebration: UMythicInterfaceAudioSubsystem::Respond(this, ESound::Receipt); break;
    case EMythicNoticeKind::Status: UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change); break;
    default: break;
    }
    OnBannerShown(Notice);

    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimer(BannerTimer, this, &ThisClass::HideCurrent,
                                          FMythicHudNoticeRules::LifetimeFor(Notice.Kind), false);
    }
}

void UMythicHudBannerWidget::HideCurrent() {
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PlayNext));
}
