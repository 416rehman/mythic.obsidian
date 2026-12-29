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
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "UI/Widgets/MythicClothImage.h"
#include "TimerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/RichTextBlock.h"

void UMythicHudBannerWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    TradeNameWidth = Txt_Title->GetWrapTextAt();
}

void UMythicHudBannerWidget::NativeConstruct() {
    Super::NativeConstruct();

    BannerRoot->SetVisibility(ESlateVisibility::Collapsed);
    auto *PC = GetOwningPlayer<AMythicPlayerController>();
    if (bBound || !PC) return;
    PC->OnHudNotice.AddDynamic(this, &ThisClass::HandleNotice);
    PC->GetProficiencyComponent()->OnTradeRead.AddUObject(this, &ThisClass::ReadTrade);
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
        PC->GetProficiencyComponent()->OnTradeRead.RemoveAll(this);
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
    ReadThrough.Reset();
    Queue.Reset();
    Super::NativeDestruct();
}

void UMythicHudBannerWidget::ReadTrade(FGameplayTag Track, int32 Level) {
    // The reliable notice and the owner's XP can arrive in either order.
    int32 &Read = ReadThrough.FindOrAdd(Track);
    if (Read >= Level) return;
    Read = Level;
    Queue.RemoveAll([Track, Level](auto &Entry) { return Entry.RetireReadLevels(Track, Level); });
    if (!bShowing || !Current.Proficiency || Current.Proficiency->TrackTag != Track) return;
    if (Current.PreviousLevel >= Level) return;
    if (Current.RetireReadLevels(Track, Level)) {
        GetWorld()->GetTimerManager().ClearTimer(BannerTimer);
        HideCurrent();
    } else {
        PresentCurrent();
    }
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
    if (Notice.Proficiency) {
        const auto Track = Notice.Proficiency->TrackTag;
        auto Gain = Notice;
        if (Gain.RetireReadLevels(Track, ReadThrough.FindRef(Track))) return;
        if (bShowing && GetWorld()->GetTimerManager().TimerExists(BannerTimer) && Current.CombineLevels(Gain)) {
            PresentCurrent();
            return;
        }
        FMythicHudNoticeRules::QueueBanner(Queue, Gain, MaxQueued);
    } else {
        FMythicHudNoticeRules::QueueBanner(Queue, Notice, MaxQueued);
    }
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

    PresentCurrent();
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::HitTestInvisible);

    // A queued page should be heard only when it reaches the player.
    using ESound = EMythicInterfaceSound;
    switch (Notice.Kind) {
    case EMythicNoticeKind::Progression:
        UMythicInterfaceAudioSubsystem::Respond(this, Notice.Proficiency
            ? (Notice.Detail.IsEmpty() ? ESound::Stroke : ESound::Seal)
            : (Notice.bFirstSighting ? ESound::Page : ESound::Equip));
        break;
    case EMythicNoticeKind::Celebration: UMythicInterfaceAudioSubsystem::Respond(this, ESound::Receipt); break;
    case EMythicNoticeKind::Status: UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change); break;
    default: break;
    }
    OnBannerShown(Notice);
}

void UMythicHudBannerWidget::PresentCurrent() {
    const auto &Style = FMythicUIStyle::Get();
    const auto *Trade = Current.Proficiency.Get();
    const bool bMilestone = Trade && !Current.Detail.IsEmpty();
    const auto Visible = ESlateVisibility::HitTestInvisible;
    const auto Hidden = ESlateVisibility::Collapsed;
    const auto Align = Trade ? ETextJustify::Left : ETextJustify::Center;
    TradeMark->SetVisibility(Trade ? Visible : Hidden);
    UMythicUIManagerSubsystem::Transition(Wax, bMilestone ? Visible : Hidden);
    Rank->SetVisibility(Trade ? Visible : Hidden);
    if (Trade) {
        Rank->SetText(FText::Format(NSLOCTEXT("MythicProficiencies", "Level", "Level {0}"), FText::AsNumber(Current.NewLevel)));
        Rank->SetColorAndOpacity(Style.Caution);
        TradeTool->SetBrushFromSoftTexture(Trade->Icon, false);
        TradeTool->SetColorAndOpacity(bMilestone ? Style.Caution : Style.Ink);
    }
    const auto &Ink = Current.Accent.Equals(FLinearColor::White) ? Style.Ink : Current.Accent;
    FMythicUIStyle::SetOptionalText(Txt_Title, Current.Text, Ink);
    Txt_Title->SetWrapTextAt(Trade ? TradeNameWidth : Rich_Detail->GetWrapTextAt());
    Txt_Title->SetJustification(Align);
    CastChecked<UHorizontalBoxSlot>(Txt_Title->Slot)->SetSize(
        FSlateChildSize(Trade ? ESlateSizeRule::Automatic : ESlateSizeRule::Fill));
    BannerGold->SetPrice(Current.Gold);
    Rich_Detail->SetJustification(Align);
    Rich_Detail->SetText(Current.BannerDetail(TitleLimit));
    Rich_Detail->SetVisibility(Current.Detail.IsEmpty() ? Hidden : Visible);

    auto &Timers = GetWorld()->GetTimerManager();
    Timers.SetTimer(BannerTimer, this, &ThisClass::HideCurrent, FMythicHudNoticeRules::LifetimeFor(Current.Kind), false);
    if (bDeferred) Timers.PauseTimer(BannerTimer);
}

void UMythicHudBannerWidget::HideCurrent() {
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PlayNext));
}
