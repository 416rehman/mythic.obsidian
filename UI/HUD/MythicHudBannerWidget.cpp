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
#include "UI/Menu/MythicProficiencyPageWidget.h"
#include "GameFramework/Pawn.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/SkeletalMeshComponent.h"
#include "World/Death/MythicCorpseConfig.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicIllustration.h"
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
    if (!bDeferred && !bShowing) PlayNext();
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
    if (const UWorld *World = GetWorld()) {
        auto &Timers = World->GetTimerManager();
        if (bShowing && Current.IsAward() && Timers.TimerExists(BannerTimer)) {
            if (auto *PC = GetOwningPlayer<AMythicPlayerController>()) PC->RestoreAward(MoveTemp(Current));
        }
        Timers.ClearTimer(BannerTimer);
    }
    Current = {};
    UMythicUIManagerSubsystem::CancelTransition(BannerRoot);
    bShowing = false;
    Queue.Reset();
    StopSparks();
    Super::NativeDestruct();
}

void UMythicHudBannerWidget::SetInDanger(bool bDanger) {
    if (bInDanger == bDanger) return;
    bInDanger = bDanger;
    if (!bBound) return;
    RefreshFocus();
    if (!bInDanger && !bShowing && !bDeferred) PlayNext();
}

void UMythicHudBannerWidget::RefreshFocus() {
    const auto *PC = GetOwningPlayer<AMythicPlayerController>();
    if (!PC || !GetWorld()) return;
    const auto &Visit = PC->GetContainerVisit();
    const bool bWasDeferred = bDeferred;
    bDeferred = Visit.Container || (bInDanger && bShowing && Current.IsAward())
        || (Menu.IsValid() && Menu->GetActiveWidget()) || (Modal.IsValid() && Modal->GetActiveWidget());
    auto &Timers = GetWorld()->GetTimerManager();
    if (Visit.Container) {
        Queue.RemoveAll([&Visit](const auto &Notice) { return Notice.EndsAt(Visit.Anchor); });
        if (bShowing && Current.EndsAt(Visit.Anchor)) {
            Timers.ClearTimer(BannerTimer);
            return HideCurrent();
        }
    }
    if (bDeferred && Timers.IsTimerActive(BannerTimer)) {
        StopSparks();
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
    if (Notice.IsAward()) {
        if (!bShowing && !bDeferred && !bInDanger) PlayNext();
        return;
    }
    ShowBanner(Notice);
}

void UMythicHudBannerWidget::ShowBanner(const FMythicHudNotice &Notice) {
    if (Notice.IsAward()) {
        if (auto *Player = GetOwningPlayer<AMythicPlayerController>()) Player->RaiseHudNotice(Notice);
        return;
    }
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
    if (!bBound) return;
    if (bShowing) {
        bShowing = false;
        Current = {};
        OnBannerHidden();
    }
    if (bDeferred) return;
    if (const auto *Settings = UMythicUserSettings::Get(); Settings && !Settings->GetAnnounceSightings()) {
        Queue.RemoveAll([](const auto &Notice) { return Notice.bFirstSighting; });
    }
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    if (bInDanger || !Player || !Player->TakeNextAward(Current)) {
        if (Queue.IsEmpty()) return;
        Current = MoveTemp(Queue[0]);
        Queue.RemoveAt(0);
    }
    bShowing = true;
    const auto &Notice = Current;

    PresentCurrent();
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::HitTestInvisible);

    // A queued page should be heard only when it reaches the player.
    using ESound = EMythicInterfaceSound;
    switch (Notice.Kind) {
    case EMythicNoticeKind::Progression:
        UMythicInterfaceAudioSubsystem::Respond(this, Notice.bFirstSighting ? ESound::Page : ESound::Equip);
        break;
    case EMythicNoticeKind::Status: UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change); break;
    default: break;
    }
    OnBannerShown(Notice);
}

void UMythicHudBannerWidget::PresentCurrent() {
    const auto &Style = FMythicUIStyle::Get();
    const bool bAward = Current.IsAward();
    const auto Visible = ESlateVisibility::HitTestInvisible;
    const auto Hidden = ESlateVisibility::Collapsed;
    TradeMark->SetVisibility(bAward ? Visible : Hidden);
    Sparks->SetVisibility(bAward ? Visible : Hidden);
    Txt_Title->SetWrapTextAt(bAward ? TradeNameWidth : Rich_Detail->GetWrapTextAt());
    Txt_Title->SetJustification(bAward ? ETextJustify::Left : ETextJustify::Center);
    CastChecked<UHorizontalBoxSlot>(Txt_Title->Slot)->SetSize(
        FSlateChildSize(bAward ? ESlateSizeRule::Automatic : ESlateSizeRule::Fill));
    BannerGold->SetPrice(Current.Gold);
    if (bAward) {
        Rich_Detail->SetVisibility(Hidden);
        PresentAward(FMythicAwardReading(Current));
    } else {
        Rank->SetVisibility(Hidden);
        AwardDetail->SetVisibility(Hidden);
        Grant->SetVisibility(Hidden);
        const auto &Ink = Current.Accent.Equals(FLinearColor::White) ? Style.Ink : Current.Accent;
        FMythicUIStyle::SetOptionalText(Txt_Title, Current.Text, Ink);
        Rich_Detail->SetJustification(ETextJustify::Center);
        Rich_Detail->SetText(Current.Detail);
        Rich_Detail->SetVisibility(Current.Detail.IsEmpty() ? Hidden : Visible);
    }

    auto &Timers = GetWorld()->GetTimerManager();
    Timers.SetTimer(BannerTimer, this, &ThisClass::HideCurrent, FMythicHudNoticeRules::LifetimeFor(Current.Kind), false);
    if (bDeferred) Timers.PauseTimer(BannerTimer);
}

void UMythicHudBannerWidget::PresentAward(const FMythicAwardReading &Reading) {
    const auto &Style = FMythicUIStyle::Get();
    FMythicUIStyle::SetOptionalText(Txt_Title, Reading.Title, Style.Ink);
    FMythicUIStyle::SetOptionalText(Rank, Reading.Rank, Style.Caution);
    FMythicUIStyle::SetOptionalText(AwardDetail, Reading.Detail, Style.Caution);
    const bool bGrant = !Reading.Grant.Description.IsEmptyOrWhitespace();
    Grant->SetVisibility(bGrant ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bGrant) Grant->Present(Reading.Grant, AwardDetail->GetWrapTextAt());

    const bool bBonus = Current.Proficiency && Current.Award.Grant != INDEX_NONE;
    const auto Symbol = bBonus ? Grant->SymbolFor(Reading.Grant) : Reading.Icon;
    const bool bPortrait = (bBonus && TradeTool->SetStat(Reading.Grant.Stat))
        || UMythicIllustration::Paint(TradeTool, Reading.Portrait);
    if (!bPortrait) {
        TradeTool->SetBrushFromTexture(Marks.FindRef(Reading.Mark), false);
        if (!Symbol.IsNull()) TradeTool->SetBrushFromSoftTexture(Symbol, false);
    }
    const bool bGild = !bPortrait && (Symbol.IsNull() || (Current.Proficiency && !bBonus && !Reading.bMajor));
    TradeTool->SetColorAndOpacity(bGild ? Style.Caution : FLinearColor::White);

    const auto *Settings = UMythicUserSettings::Get();
    const bool bQuiet = Settings && (Settings->GetReducedInterfaceMotion() || Settings->GetQuietFlashes());
    Wax->SetVisibility(ESlateVisibility::HitTestInvisible);
    Wax->Reveal();
    Sparks->Reveal();
    if (auto *Ink = Sparks->GetDynamicMaterial()) {
        Ink->SetScalarParameterValue(TEXT("QuietFlashes"), bQuiet ? 1.f : 0.f);
        Ink->SetScalarParameterValue(TEXT("Major"), Reading.bMajor ? 1.f : 0.f);
    }
    UMythicInterfaceAudioSubsystem::Respond(this, Reading.bMajor ? EMythicInterfaceSound::Gilt : EMythicInterfaceSound::Knot);
    APawn *Pawn = GetOwningPlayerPawn();
    if (bQuiet || !Celebration || !Pawn || !Pawn->IsLocallyControlled() || !Pawn->GetRootComponent()) return;

    // Follow the actor without inheriting the spine’s rotation when running or turning.
    const auto *Look = Pawn->FindComponentByClass<UMythicAppearanceRenderer>();
    const auto *Pose = Look ? Look->GetWorldPoseDriver() : nullptr;
    const FName Chest = FMythicCorpseConfig::Get().Bones.Chest;
    if (!Pose || !Pose->DoesSocketExist(Chest)) return;
    PlayerSparks = UNiagaraFunctionLibrary::SpawnSystemAttached(Celebration, Pawn->GetRootComponent(),
        NAME_None, Pose->GetSocketLocation(Chest), FRotator::ZeroRotator, EAttachLocation::KeepWorldPosition, true);
}

void UMythicHudBannerWidget::StopSparks() {
    if (auto *Effect = PlayerSparks.Get()) Effect->Deactivate();
    PlayerSparks.Reset();
}

void UMythicHudBannerWidget::HideCurrent() {
    StopSparks();
    UMythicUIManagerSubsystem::Transition(BannerRoot, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PlayNext));
}
