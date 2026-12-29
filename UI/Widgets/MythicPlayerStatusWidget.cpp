// Copyright Stellar Games. All Rights Reserved.

#include "MythicPlayerStatusWidget.h"

#include "CommonTextBlock.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Pawn.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "TimerManager.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIStyle.h"
#include "UI/ViewModels/MythicPlayerStatusViewModel.h"
#include "UI/Widgets/MythicRuneHudCellWidget.h"

namespace {
constexpr int32 MaxBindAttempts = 20;
constexpr float BindRetryInterval = 0.25f;
constexpr float ChipTickInterval = 1.0f / 30.0f;
constexpr float RuneTickInterval = 0.1f;
constexpr int32 RuneCellCount = 4;

// The radial's lit sweep: an Active window drains as it runs out, a cooldown fills as it comes back.
float RuneProgress(const FMythicRuneBadgeEntry &Entry, double Now) {
    if (Entry.EndTimeSeconds <= 0.0) {
        return 0.0f;
    }
    const double Span = Entry.EndTimeSeconds - Entry.StartTimeSeconds;
    const float Remaining = Span > 0.0 ? static_cast<float>(FMath::Clamp((Entry.EndTimeSeconds - Now) / Span, 0.0, 1.0)) : 0.0f;
    return Entry.State == EMythicRuneHudState::Cooldown ? 1.0f - Remaining : Remaining;
}

const FName Vitals_Percent(TEXT("Percent"));
const FName Vitals_ChipPercent(TEXT("ChipPercent"));
const FName Vitals_FillStart(TEXT("FillColorStart"));
const FName Vitals_FillEnd(TEXT("FillColorEnd"));
const FName Vitals_HitFlash(TEXT("HitFlash"));
const FName Vitals_HealGlow(TEXT("HealGlow"));
const FName Vitals_Background(TEXT("BackgroundColor"));
const FName Vitals_ChipColor(TEXT("ChipColor"));
const FName Vitals_ChipAlpha(TEXT("ChipAlpha"));
const FName Vitals_HealFrom(TEXT("HealFrom"));
const FName Vitals_HealColor(TEXT("HealColor"));
const FName Vitals_LowPulse(TEXT("LowPulse"));
const FName Vitals_Pulse(TEXT("Pulse"));
const FName Vitals_PulseStart(TEXT("PulseStart"));

constexpr float StateEpsilon = 0.01f;

constexpr float FillDropSpeed = 16.0f;
constexpr float FillRiseSpeed = 14.0f;

constexpr float ChipEaseSpeed = 11.0f;
constexpr float ChipSnapEpsilon = 0.002f;

constexpr float HealHoldSeconds = 0.26f;

constexpr float LowHealthFraction = 0.25f;
constexpr float LowHealthClearFraction = 0.30f;

constexpr float FillEdgeValue = 0.42f;
constexpr float FillStartValue = 0.20f;
constexpr float ChipValue = 0.19f;
constexpr float TrackValue = 0.008f;
constexpr float HealthDepth = 1.0f;
constexpr float StaminaDepth = 0.60f;
constexpr float ShieldDepth = 0.80f;

constexpr float VitalsDimTint = 0.78f;


UMaterialInstanceDynamic *FindImageMID(UUserWidget *Owner, const FName &WidgetName) {
    if (!Owner) {
        return nullptr;
    }
    if (UImage *Img = Cast<UImage>(Owner->GetWidgetFromName(WidgetName))) {
        return Img->GetDynamicMaterial();
    }
    return nullptr;
}

void Vitals_EnsureCap(UUserWidget *Owner, const FName &GroupName, const FName &CapName, float SizePx, EHorizontalAlignment HAlign,
                      float Tint) {
    if (!Owner || Owner->GetWidgetFromName(CapName)) {
        return;
    }
    UOverlay *Group = Cast<UOverlay>(Owner->GetWidgetFromName(GroupName));
    if (!Group || !Owner->WidgetTree) {
        return;
    }
    static const FSoftObjectPath GemPath(TEXT("/Game/Mythic/UI/Globals/materials/kit/MI_UI_Gem_Terminal.MI_UI_Gem_Terminal"));
    UMaterialInterface *Gem = Cast<UMaterialInterface>(GemPath.TryLoad());
    if (!Gem) {
        return;
    }
    UImage *Cap = Owner->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), CapName);
    FSlateBrush Brush;
    Brush.SetResourceObject(Gem);
    Brush.ImageSize = FVector2D(SizePx, SizePx);
    Cap->SetBrush(Brush);
    Cap->SetColorAndOpacity(FLinearColor(Tint, Tint, Tint, 1.0f));
    Cap->SetVisibility(ESlateVisibility::HitTestInvisible);
    if (UOverlaySlot *Slot = Group->AddChildToOverlay(Cap)) {
        Slot->SetHorizontalAlignment(HAlign);
        Slot->SetVerticalAlignment(VAlign_Center);
        const float Half = -SizePx * 0.5f;
        Slot->SetPadding(HAlign == HAlign_Left ? FMargin(Half, 0.0f, 0.0f, 0.0f) : FMargin(0.0f, 0.0f, Half, 0.0f));
    }
}

void Vitals_PlaceReadout(UCommonTextBlock *Text, float InsetPx) {
    if (!Text) {
        return;
    }
    if (UOverlaySlot *Slot = Cast<UOverlaySlot>(Text->Slot)) {
        Slot->SetHorizontalAlignment(HAlign_Right);
        Slot->SetVerticalAlignment(VAlign_Center);
        Slot->SetPadding(FMargin(0.0f, 0.0f, InsetPx, 1.0f));
    }
}
}

void UMythicPlayerStatusWidget::NativeConstruct() {
    Super::NativeConstruct();

    HelpButton->SetControl(EMythicControl::Ping);
    GiveInButton->SetControl(EMythicControl::Interact);
    GiveInButton->SetGesture(true, false);
    GiveInWord->SetText(NSLOCTEXT("Mythic", "GiveIn", "Give in"));
    GiveInWord->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().InkSubtle));
    if (auto *PC = GetOwningPlayer()) {
        RescueInput = PC->FindComponentByClass<UMythicControlsComponent>();
        if (auto *Controls = RescueInput.Get()) {
            GiveInHandle = Controls->OnGiveInProgress.AddUObject(GiveInButton.Get(), &UMythicControlGlyph::SetHoldProgress);
        }
        Signals = PC->FindComponentByClass<UMythicCombatUtilityComponent>();
        if (auto *Utility = Signals.Get()) {
            Utility->OnUtilityProjectionChanged.AddUniqueDynamic(this, &ThisClass::RefreshHelp);
        }
    }

    Vitals_EnsureCap(this, TEXT("HealthBarGroup"), TEXT("Terminal_Health_R"), 14.0f, HAlign_Right, 0.80f);
    Vitals_EnsureCap(this, TEXT("StaminaBarGroup"), TEXT("Terminal_Stamina"), 12.0f, HAlign_Left, 0.70f);
    if (StaminaBar) {
        StaminaBar->SetDesiredSizeOverride(FVector2D(430.0f, 6.0f));
    }
    if (UImage *StaminaFrame = Cast<UImage>(GetWidgetFromName(TEXT("Frame_StaminaBar")))) {
        StaminaFrame->SetDesiredSizeOverride(FVector2D(430.0f, 12.0f));
    }
    Vitals_PlaceReadout(Txt_Health, 10.0f);
    if (Txt_Health) {
        Txt_Health->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().Ink));
    }

    InitBar(Health, HealthBar, HealthStart, HealthEnd, HealthDepth);
    InitBar(Stamina, StaminaBar, StaminaStart, StaminaEnd, StaminaDepth);
    InitBar(Shield, ShieldBar, ShieldStart, ShieldEnd, ShieldDepth);

    if (Health.Material) {
        Health.Material->SetScalarParameterValue(Vitals_ChipAlpha, 1.0f);
        Health.Material->SetScalarParameterValue(Vitals_HealFrom, 1.0f);
        Health.Material->SetScalarParameterValue(Vitals_LowPulse, 0.0f);
    }
    if (UMaterialInstanceDynamic *Plate = FindImageMID(this, TEXT("VitalsPlate"))) {
        Plate->SetScalarParameterValue(Vitals_HitFlash, 0.0f);
    }
    if (UMaterialInstanceDynamic *Gem = FindImageMID(this, TEXT("Terminal_Health"))) {
        Gem->SetScalarParameterValue(Vitals_Pulse, 0.0f);
    }
    for (const TCHAR *Cap : {TEXT("Terminal_Health_R"), TEXT("Terminal_Stamina")}) {
        if (UMaterialInstanceDynamic *Gem = FindImageMID(this, Cap)) {
            Gem->SetScalarParameterValue(Vitals_Pulse, 0.0f);
        }
    }

    if (UMythicHUDLayout *Layout = FindHUDLayout()) {
        Layout->RegisterHUDElement(this, EMythicHUDSalience::Hidden);
        Layout->SetElementDimTint(this, VitalsDimTint);
    }

    if (!BindToLocalPlayer()) {
        RetryBind();
    }
}

void UMythicPlayerStatusWidget::NativeDestruct() {
    if (auto *Owner = GetOwningPlayer()) Owner->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::FollowPawn);
    if (Life.IsValid()) Life->OnLifePhaseChanged.RemoveAll(this);
    Life.Reset();
    if (auto *Controls = RescueInput.Get()) Controls->OnGiveInProgress.Remove(GiveInHandle);
    if (auto *Utility = Signals.Get()) Utility->OnUtilityProjectionChanged.RemoveDynamic(this, &ThisClass::RefreshHelp);
    GiveInButton->SetHoldProgress(0.f, 0.f);
    UMythicUIManagerSubsystem::CancelTransition(HelpWord);
    UMythicUIManagerSubsystem::CancelTransition(HelpButton);
    UMythicUIManagerSubsystem::CancelTransition(HelpReceipt);
    UMythicUIManagerSubsystem::CancelTransition(HelpProgress);
    UMythicUIManagerSubsystem::CancelTransition(RescueActions);
    UMythicUIManagerSubsystem::CancelTransition(RescueRow);
    UMythicUIManagerSubsystem::CancelTransition(VitalsStack);
    UMythicUIManagerSubsystem::CancelTransition(RescueTime);
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) Audio->SetFallen(false);
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(BindRetryTimer);
        World->GetTimerManager().ClearTimer(ChipTimer);
        World->GetTimerManager().ClearTimer(RuneTimer);
        World->GetTimerManager().ClearTimer(RecoveryTimer);
    }
    if (ViewModel) {
        ViewModel->RemoveAllFieldValueChangedDelegates(this);
        ViewModel->OnHealthDamaged.RemoveAll(this);
        ViewModel->OnVitalProjectionStarted.RemoveAll(this);
    }
    if (UMythicHUDLayout *Layout = HUDLayout.Get()) {
        Layout->UnregisterHUDElement(this);
        if (RuneRow) {
            Layout->UnregisterHUDElement(RuneRow);
        }
    }
    bAnimatingBars = false;
    Super::NativeDestruct();
}

void UMythicPlayerStatusWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    StatusPool.ReleaseAllSlateResources();
}

void UMythicPlayerStatusWidget::InitBar(FMythicVitalBar &Bar, UImage *Image, const FLinearColor &Start, const FLinearColor &End,
                                        float Depth) {
    Bar.Image = Image;
    if (!Image) {
        return;
    }
    Image->SetVisibility(ESlateVisibility::HitTestInvisible);

    Bar.Material = Image->GetDynamicMaterial();
    if (!Bar.Material) {
        return;
    }
    const FLinearColor Base = Start.LinearRGBToHSV();
    const float Hue = Base.R;
    const float Sat = FMath::Clamp(Base.G, 0.55f, 1.0f);
    const float D = FMath::Clamp(Depth, 0.2f, 1.0f);
    auto Shade = [Hue](float S, float V, float A) {
        FLinearColor C = FLinearColor(Hue, S, V).HSVToLinearRGB();
        C.A = A;
        return C;
    };

    Bar.Material->SetVectorParameterValue(Vitals_Background, Shade(Sat * 0.90f, TrackValue, 0.85f));
    Bar.Material->SetVectorParameterValue(Vitals_ChipColor, Shade(Sat * 0.90f, ChipValue * D, 1.0f));
    Bar.Material->SetVectorParameterValue(Vitals_FillStart, Shade(Sat, FillStartValue * D, 1.0f));
    Bar.Material->SetVectorParameterValue(Vitals_FillEnd, Shade(Sat, FillEdgeValue * D, 1.0f));
    Bar.Material->SetVectorParameterValue(Vitals_HealColor, Shade(Sat * 0.72f, FMath::Min(0.72f * D + 0.1f, 0.9f), 1.0f));
    Bar.Material->SetScalarParameterValue(Vitals_Percent, 1.0f);
    Bar.Material->SetScalarParameterValue(Vitals_ChipPercent, 1.0f);
    Bar.Material->SetScalarParameterValue(Vitals_HitFlash, 0.0f);
    Bar.Material->SetScalarParameterValue(Vitals_HealGlow, 0.0f);
}

void UMythicPlayerStatusWidget::SetBarPercent(FMythicVitalBar &Bar, float Percent) {
    const float Previous = Bar.Target;
    Bar.Target = FMath::Clamp(Percent, 0.0f, 1.0f);
    if (!Bar.Material) {
        return;
    }

    if (&Bar == &Health && Bar.Target - Previous >= HealGlowMinJump) {
        float Shown = Previous;
        Bar.Material->GetScalarParameterValue(FMaterialParameterInfo(Vitals_Percent), Shown);
        float From = FMath::Clamp(Shown, 0.0f, 1.0f);
        if (Bar.HealGlow > 0.0f) {
            float Existing = From;
            Bar.Material->GetScalarParameterValue(FMaterialParameterInfo(Vitals_HealFrom), Existing);
            From = FMath::Min(From, Existing);
        }
        Bar.Material->SetScalarParameterValue(Vitals_HealFrom, From);
        Bar.HealGlow = 1.0f + HealHoldSeconds * HealGlowDecayPerSecond;
        Bar.Material->SetScalarParameterValue(Vitals_HealGlow, Bar.HealGlow);
        SetChipTicking(true);
    }
    if (!bUpdatingProjection) SetChipTicking(true);
    if (Bar.Chip < Bar.Target) {
        Bar.Chip = Bar.Target;
        Bar.Material->SetScalarParameterValue(Vitals_ChipPercent, Bar.Chip);
    }
}

void UMythicPlayerStatusWidget::RetryBind() {
    const UWorld *World = GetWorld();
    if (!World || ++BindAttempts > MaxBindAttempts) {
        return;
    }
    World->GetTimerManager().SetTimer(BindRetryTimer, FTimerDelegate::CreateWeakLambda(this, [this]() {
        if (!BindToLocalPlayer()) {
            RetryBind();
        }
    }), BindRetryInterval, false);
}

bool UMythicPlayerStatusWidget::BindToLocalPlayer() {
    APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return false;
    }

    UMythicCombatComponent *ASC = nullptr;
    if (APlayerState *PS = PC->PlayerState) {
        ASC = UMythicCombatComponent::Find(PS);
    }
    if (!ASC) {
        if (APawn *Pawn = PC->GetPawn()) {
            ASC = UMythicCombatComponent::Find(Pawn);
        }
    }
    if (!ASC) {
        return false;
    }

    if (!ViewModel) {
        ViewModel = NewObject<UMythicPlayerStatusViewModel>(this);
    }
    else {
        ViewModel->RemoveAllFieldValueChangedDelegates(this);
        ViewModel->OnHealthDamaged.RemoveAll(this);
        ViewModel->OnVitalProjectionStarted.RemoveAll(this);
    }

    ViewModel->InitializeForASC(ASC);
    PC->OnPossessedPawnChanged.AddUniqueDynamic(this, &ThisClass::FollowPawn);
    FollowPawn(nullptr, PC->GetPawn());
    PrepareStatusBadges();

    const INotifyFieldValueChanged::FFieldValueChangedDelegate Delegate =
        INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(this, &UMythicPlayerStatusWidget::HandleFieldChanged);

    using FDesc = UMythicPlayerStatusViewModel::FFieldNotificationClassDescriptor;
    ViewModel->AddFieldValueChangedDelegate(FDesc::HealthPercent, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::StaminaPercent, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::ShieldPercent, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::bInCombat, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::bExhausted, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::StatusBadges, Delegate);
    ViewModel->AddFieldValueChangedDelegate(FDesc::RuneBadges, Delegate);

    ViewModel->OnVitalProjectionStarted.AddUObject(this, &ThisClass::SetChipTicking, true);
    ViewModel->OnHealthDamaged.AddDynamic(this, &UMythicPlayerStatusWidget::HandleHealthDamaged);

    Health.Chip = ViewModel->GetHealthPercent();
    RefreshAll();
    RefreshRuneBadges();
    return true;
}

void UMythicPlayerStatusWidget::FollowPawn(APawn *OldBody, APawn *NewBody) {
    auto *Next = UMythicLifeComponent::FindHealthComponent(NewBody);
    if (Next && Life.Get() == Next) return;
    if (Life.IsValid()) Life->OnLifePhaseChanged.RemoveAll(this);
    Life = Next;
    if (Life.IsValid()) Life->OnLifePhaseChanged.AddUObject(this, &ThisClass::RefreshLife);
    RefreshLife();
}

void UMythicPlayerStatusWidget::RefreshLife() {
    bDowned = Life.IsValid() && Life->IsDowned();
    bFallen = bDowned || (Life.IsValid() && Life->GetLifeState().IsDead());
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) Audio->SetFallen(bFallen);
    if (bFallen) {
        UWidget *Outgoing = RescueRow->IsVisible() ? RescueRow.Get() : VitalsStack.Get();
        UMythicUIManagerSubsystem::Transition(Outgoing, ESlateVisibility::Collapsed, FSimpleDelegate::CreateUObject(this, &ThisClass::ShowLife));
    }
    else {
        UMythicUIManagerSubsystem::Transition(RescueRow, ESlateVisibility::Collapsed, FSimpleDelegate::CreateWeakLambda(this, [this] {
            if (!bFallen) UMythicUIManagerSubsystem::Transition(VitalsStack, ESlateVisibility::HitTestInvisible);
        }));
    }
    UpdateProjectionTimer();
    RefreshSalience();
}

void UMythicPlayerStatusWidget::ShowLife() {
    if (!bFallen) return;
    const auto &Style = FMythicUIStyle::Get();
    DownMark->SetColorAndOpacity(Style.Negative);
    DeathMark->SetColorAndOpacity(Style.InkSubtle);
    LifeWord->SetColorAndOpacity(FSlateColor(Style.Ink));
    RescueTime->SetColorAndOpacity(FSlateColor(Style.InkSubtle));
    DownMark->SetVisibility(bDowned ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    DeathMark->SetVisibility(bDowned ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::CancelTransition(RescueTime);
    RescueTime->SetVisibility(ESlateVisibility::Collapsed);
    SecondsShown = INDEX_NONE;
    NextBeat = 0.;
    RescueActions->SetVisibility(ESlateVisibility::Collapsed);
    if (bDowned) {
        if (const auto *Kit = UMythicUIKit::Get()) {
            if (const auto *Signal = Kit->Signals.Find(EMythicPingIntent::NeedHelp)) {
                HelpReceipt->SetBrush(Signal->Symbol);
                HelpReceipt->SetDesiredSizeOverride(FVector2D(Style.ActionRimSize));
            }
        }
        LifeWord->SetText(NSLOCTEXT("Mythic", "DownedPlayer", "Downed"));
        ProjectRescue();
    }
    else LifeWord->SetText(NSLOCTEXT("Mythic", "FallenPlayer", "Fallen"));
    UMythicUIManagerSubsystem::Transition(RescueRow, ESlateVisibility::HitTestInvisible);
}

void UMythicPlayerStatusWidget::RefreshHelp() {
    if (bDowned && Life.IsValid()) UpdateHelp(Life->GetReviveProgress01(), false);
}

void UMythicPlayerStatusWidget::UpdateHelp(float Progress, bool bFirst) {
    const EHelp Next = Progress > 0.f ? EHelp::InProgress
        : Signals.IsValid() && Signals->HasSentHelp() ? EHelp::Sent : EHelp::Available;
    if (!bFirst && Next == Help) return;
    Help = Next;
    if (bFirst) {
        ShowHelp();
        return;
    }
    UMythicUIManagerSubsystem::Transition(HelpWord, ESlateVisibility::HitTestInvisible,
        FSimpleDelegate::CreateUObject(this, &ThisClass::ShowHelp), 0.f);
}

void UMythicPlayerStatusWidget::ShowHelp() {
    if (!bDowned) return;
    const auto &Style = FMythicUIStyle::Get();
    const bool bHelping = Help == EHelp::InProgress;
    const bool bCanCall = Help == EHelp::Available;
    DownMark->SetColorAndOpacity(bHelping ? Style.Positive : Style.Negative);
    HelpWord->SetText(bHelping ? NSLOCTEXT("Mythic", "RevivingPlayer", "Being helped")
        : bCanCall ? NSLOCTEXT("Mythic", "PingHelp", "Need help") : NSLOCTEXT("Mythic", "HelpSent", "Help sent"));
    HelpWord->SetColorAndOpacity(FSlateColor(bCanCall ? Style.Ink : Style.Positive));
    UMythicUIManagerSubsystem::Transition(HelpWord, ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(HelpButton, bCanCall ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(HelpReceipt, bCanCall ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(HelpProgress, bHelping ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicPlayerStatusWidget::ProjectRescue() {
    if (!Life.IsValid()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const int32 Seconds = FMath::CeilToInt(Life->GetBleedOutRemaining(Now));
    const bool bFirst = SecondsShown == INDEX_NONE;
    if (Seconds != SecondsShown) {
        SecondsShown = Seconds;
        if (Seconds > 0) {
            RescueTime->SetText(FText::Format(NSLOCTEXT("Mythic", "RescueSeconds", "{0} s"), FText::AsNumber(Seconds)));
        }
        const auto Visible = Seconds > 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
        UMythicUIManagerSubsystem::Transition(RescueTime, Visible);
        UMythicUIManagerSubsystem::Transition(RescueActions, Visible);
    }
    const float Progress = Life->GetReviveProgress01();
    if (bFirst || (Progress > 0.f) != (Help == EHelp::InProgress)) UpdateHelp(Progress, bFirst);
    if (Progress > 0.f) {
        if (auto *Ring = HelpProgress->GetDynamicMaterial()) {
            Ring->SetScalarParameterValue(FMythicUIStyle::Get().HoldProgressParameter, Progress);
        }
    }
    if (Seconds > 0 && Now >= NextBeat) {
        if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
            NextBeat = Now + Audio->PlayHeartbeat(Life->GetBleedOutFraction(Now));
        }
    }
}

void UMythicPlayerStatusWidget::HandleFieldChanged(UObject *Object, UE::FieldNotification::FFieldId FieldId) {
    using FDesc = UMythicPlayerStatusViewModel::FFieldNotificationClassDescriptor;
    if (FieldId == FDesc::StatusBadges) {
        const bool bHadStatuses = bStatusesShown;
        RefreshStatusBadges();
        if (bHadStatuses != bStatusesShown) RefreshSalience();
        return;
    }
    if (bUpdatingProjection) return;
    if (FieldId == FDesc::HealthPercent || FieldId == FDesc::ShieldPercent || FieldId == FDesc::StaminaPercent) {
        if (UWorld *World = GetWorld()) {
            World->GetTimerManager().SetTimer(RecoveryTimer, this, &ThisClass::RefreshSalience, RecoveryHoldSeconds);
        }
        RefreshBars();
        RefreshSalience();
        return;
    }
    if (FieldId == FDesc::RuneBadges) {
        RefreshRuneBadges();
        RefreshStatusBadges();
        RefreshSalience();
        return;
    }
    RefreshAll();
}

void UMythicPlayerStatusWidget::HandleHealthDamaged(float Delta, float NewPercent) {
    ChipHoldRemaining = ChipHoldSeconds;
    Health.HitFlash = 1.0f;
    Health.HealGlow = 0.0f;
    if (Health.Material) {
        Health.Material->SetScalarParameterValue(Vitals_HitFlash, 1.0f);
        Health.Material->SetScalarParameterValue(Vitals_HealGlow, 0.0f);
    }
    if (UMaterialInstanceDynamic *Plate = FindImageMID(this, TEXT("VitalsPlate"))) {
        Plate->SetScalarParameterValue(Vitals_HitFlash, 1.0f);
    }
    SetChipTicking(true);
    OnHealthDamaged(Delta, NewPercent);
}

bool UMythicPlayerStatusWidget::DecayStates(FMythicVitalBar &Bar, float DeltaSeconds) {
    if (!Bar.Material) {
        return false;
    }

    bool bAlive = false;

    {
        float Shown = Bar.Target;
        static const FName PercentName = Vitals_Percent;
        if (Bar.Material->GetScalarParameterValue(FMaterialParameterInfo(PercentName), Shown)) {
            const float Delta = Bar.Target - Shown;
            if (FMath::Abs(Delta) > StateEpsilon * 0.1f) {
                const float Speed = (Delta < 0.0f) ? FillDropSpeed : FillRiseSpeed;
                const float Next = FMath::FInterpTo(Shown, Bar.Target, DeltaSeconds, Speed);
                Bar.Material->SetScalarParameterValue(Vitals_Percent, Next);
                bAlive = true;
            }
            else if (!FMath::IsNearlyEqual(Shown, Bar.Target)) {
                Bar.Material->SetScalarParameterValue(Vitals_Percent, Bar.Target);
            }
        }
    }

    if (Bar.HitFlash > 0.0f) {
        Bar.HitFlash = FMath::Max(0.0f, Bar.HitFlash - HitFlashDecayPerSecond * DeltaSeconds);
        Bar.Material->SetScalarParameterValue(Vitals_HitFlash, Bar.HitFlash);
        if (&Bar == &Health) {
            if (UMaterialInstanceDynamic *Plate = FindImageMID(this, TEXT("VitalsPlate"))) {
                Plate->SetScalarParameterValue(Vitals_HitFlash, Bar.HitFlash);
            }
        }
        bAlive |= Bar.HitFlash > StateEpsilon;
    }
    if (Bar.HealGlow > 0.0f) {
        Bar.HealGlow = FMath::Max(0.0f, Bar.HealGlow - HealGlowDecayPerSecond * DeltaSeconds);
        Bar.Material->SetScalarParameterValue(Vitals_HealGlow, Bar.HealGlow);
        bAlive |= Bar.HealGlow > StateEpsilon;
    }
    return bAlive;
}

void UMythicPlayerStatusWidget::SetChipTicking(bool bEnabled) {
    if (bAnimatingBars == bEnabled) return;
    bAnimatingBars = bEnabled;
    for (const FMythicVitalBar *Bar : {&Health, &Stamina, &Shield}) {
        if (Bar->Image) Bar->Image->ForceVolatile(bEnabled);
    }
    UpdateProjectionTimer();
}

void UMythicPlayerStatusWidget::UpdateProjectionTimer() {
    UWorld *World = GetWorld();
    if (!World) return;
    auto &Timers = World->GetTimerManager();
    if (!bDowned && !bAnimatingBars && !(ViewModel && ViewModel->IsProjectingBuildup())) {
        Timers.ClearTimer(ChipTimer);
    }
    else if (!Timers.IsTimerActive(ChipTimer)) {
        Timers.SetTimer(ChipTimer, FTimerDelegate::CreateUObject(this, &ThisClass::TickChip, ChipTickInterval), ChipTickInterval, true);
    }
}

void UMythicPlayerStatusWidget::TickChip(float DeltaSeconds) {
    if (bDowned && RescueRow->IsVisible()) ProjectRescue();
    bool bStatesAlive = false;
    if (ViewModel) {
        TGuardValue<bool> Guard(bUpdatingProjection, true);
        const bool bProjecting = ViewModel->ProjectBuildups();
        if (!bAnimatingBars) {
            if (!bDowned && !bProjecting) UpdateProjectionTimer();
            return;
        }
        bStatesAlive |= ViewModel->ProjectVitals();
        if (Health.Target != ViewModel->GetHealthPercent() || Stamina.Target != ViewModel->GetStaminaPercent()
            || Shield.Target != ViewModel->GetShieldPercent()) {
            const float Previous = FMath::Min(Health.Target, Stamina.Target);
            RefreshBars();
            const float Current = FMath::Min(Health.Target, Stamina.Target);
            if ((Previous < UrgentVitalFraction) != (Current < UrgentVitalFraction)
                || (Previous < 0.999f) != (Current < 0.999f)) RefreshSalience();
        }
    }
    bStatesAlive |= DecayStates(Health, DeltaSeconds);
    bStatesAlive |= DecayStates(Stamina, DeltaSeconds);
    bStatesAlive |= DecayStates(Shield, DeltaSeconds);

    const bool bHoldingHealth = ChipHoldRemaining > 0.0f;
    if (bHoldingHealth) {
        ChipHoldRemaining -= DeltaSeconds;
    }

    bool bChipAlive = false;
    auto DrainChip = [&](FMythicVitalBar &Bar, bool bHold, float Rate) {
        if (!Bar.Material || bHold) {
            return;
        }
        if (Bar.Chip <= Bar.Target + KINDA_SMALL_NUMBER) {
            if (!FMath::IsNearlyEqual(Bar.Chip, Bar.Target)) {
                Bar.Chip = Bar.Target;
                Bar.Material->SetScalarParameterValue(Vitals_ChipPercent, Bar.Chip);
            }
            return;
        }
        Bar.Chip = FMath::Max(Bar.Target, Bar.Chip - Rate * DeltaSeconds);
        Bar.Material->SetScalarParameterValue(Vitals_ChipPercent, Bar.Chip);
        bChipAlive = true;
    };

    if (Health.Material && !bHoldingHealth && Health.Chip > Health.Target + KINDA_SMALL_NUMBER) {
        const float Next = FMath::FInterpTo(Health.Chip, Health.Target, DeltaSeconds, ChipEaseSpeed);
        Health.Chip = (Next - Health.Target <= ChipSnapEpsilon) ? Health.Target : Next;
        Health.Material->SetScalarParameterValue(Vitals_ChipPercent, Health.Chip);
        bChipAlive |= Health.Chip > Health.Target;
    }
    else {
        DrainChip(Health, bHoldingHealth, ChipDrainPerSecond);
    }
    DrainChip(Stamina, false, ChipDrainPerSecond * 6.0f);
    DrainChip(Shield, false, ChipDrainPerSecond * 6.0f);

    if (!bChipAlive && !bStatesAlive && !bHoldingHealth) {
        SetChipTicking(false);
    }
}

void UMythicPlayerStatusWidget::RefreshAll() {
    if (!ViewModel) {
        return;
    }

    RefreshBars();
    ApplyFlag(Icon_Exhausted, ViewModel->GetExhausted());
    RefreshStatusBadges();
    RefreshSalience();
}

void UMythicPlayerStatusWidget::RefreshBars() {
    const float HealthPct = ViewModel->GetHealthPercent();
    const bool bRefreshPulse = !bUpdatingProjection
        || (Health.Target >= LowHealthFraction && HealthPct < LowHealthFraction)
        || (Health.Target < LowHealthClearFraction && HealthPct >= LowHealthClearFraction);
    SetBarPercent(Health, HealthPct);
    SetBarPercent(Stamina, ViewModel->GetStaminaPercent());

    if (UMaterialInstanceDynamic *Gem = bRefreshPulse ? FindImageMID(this, TEXT("Terminal_Health")) : nullptr) {
        float Pulsing = 0.0f;
        Gem->GetScalarParameterValue(FMaterialParameterInfo(Vitals_Pulse), Pulsing);
        if (Pulsing < 0.5f && HealthPct < LowHealthFraction) {
            Gem->SetScalarParameterValue(Vitals_PulseStart, static_cast<float>(FApp::GetCurrentTime() - GStartTime));
            Gem->SetScalarParameterValue(Vitals_Pulse, 1.0f);
            if (Health.Material) {
                Health.Material->SetScalarParameterValue(Vitals_LowPulse, 1.0f);
            }
        }
        else if (Pulsing >= 0.5f && HealthPct >= LowHealthClearFraction) {
            Gem->SetScalarParameterValue(Vitals_Pulse, 0.0f);
            if (Health.Material) {
                Health.Material->SetScalarParameterValue(Vitals_LowPulse, 0.0f);
            }
        }
    }

    const float ShieldPct = ViewModel->GetShieldPercent();
    SetBarPercent(Shield, ShieldPct);
    const ESlateVisibility ShieldVis = ShieldPct > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    if (ShieldGroup) {
        ShieldGroup->SetVisibility(ShieldVis);
    }
    else if (Shield.Image) {
        Shield.Image->SetVisibility(ShieldVis);
    }

    const auto Readout = [this](UCommonTextBlock *Text, FMythicVitalBar &Bar, float Current) {
        const int32 Value = FMath::RoundToInt(Current);
        if (!Text || (bUpdatingProjection && Bar.PresentedValue == Value)) return;
        Bar.PresentedValue = Value;
        Text->SetText(FText::AsNumber(Value));
    };
    const int32 Current = FMath::RoundToInt(ViewModel->GetCurrentHealth());
    const int32 Maximum = FMath::RoundToInt(ViewModel->GetMaxHealth());
    if (Txt_Health && (!bUpdatingProjection || Current != Health.PresentedValue || Maximum != PresentedMaxHealth)) {
        Health.PresentedValue = Current;
        PresentedMaxHealth = Maximum;
        Txt_Health->SetText(FText::Format(NSLOCTEXT("Mythic", "HealthReadout", "{0} / {1}"),
                                          FText::AsNumber(Current), FText::AsNumber(Maximum)));
    }
    Readout(Txt_Stamina, Stamina, ViewModel->GetCurrentStamina());
    Readout(Txt_Shield, Shield, ViewModel->GetCurrentShield());
}

void UMythicPlayerStatusWidget::PrepareStatusBadges() {
    if (!StatusCell) return;
    auto *Row = Cast<UHorizontalBox>(StatusCell->GetParent());
    const auto *Prototype = Cast<UHorizontalBoxSlot>(StatusCell->Slot);
    if (!Row || !Prototype) return;
    const int32 Count = ViewModel->GetStatusBadges().Num();
    while (StatusPool.GetActiveWidgets().Num() + 1 < Count) {
        auto *Cell = StatusPool.GetOrCreateInstance<UMythicRuneHudCellWidget>(StatusCell->GetClass());
        if (!Cell) break;
        ApplyFlag(Cell, false);
        auto *Placement = Row->AddChildToHorizontalBox(Cell);
        Placement->SetPadding(Prototype->GetPadding());
        Placement->SetVerticalAlignment(Prototype->GetVerticalAlignment());
        Placement->SetHorizontalAlignment(Prototype->GetHorizontalAlignment());
    }
}

void UMythicPlayerStatusWidget::RefreshStatusBadges() {
    if (!ViewModel || !StatusCell) return;
    const auto &Badges = ViewModel->GetStatusBadges();
    const auto &Extra = StatusPool.GetActiveWidgets();
    bStatusesShown = false;
    for (int32 Index = 0; Index <= Extra.Num(); ++Index) {
        auto *Cell = Index == 0 ? StatusCell.Get() : CastChecked<UMythicRuneHudCellWidget>(Extra[Index - 1]);
        const bool bShow = Badges.IsValidIndex(Index) && ViewModel->ShouldShowStatus(Badges[Index], RuneCellCount);
        if (bShow) {
            Cell->SetStatus(Badges[Index]);
            bStatusesShown = true;
        }
        if (Cell->IsVisible() != bShow) ApplyFlag(Cell, bShow);
    }
    if (!bUpdatingProjection) UpdateProjectionTimer();
}

void UMythicPlayerStatusWidget::ApplyFlag(UWidget *Widget, bool bActive) {
    if (Widget) {
        Widget->SetVisibility(bActive ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

UMythicRuneHudCellWidget *UMythicPlayerStatusWidget::RuneCell(int32 SlotIndex) const {
    switch (SlotIndex) {
    case 0:
        return RuneCell_0;
    case 1:
        return RuneCell_1;
    case 2:
        return RuneCell_2;
    case 3:
        return RuneCell_3;
    default:
        return nullptr;
    }
}

void UMythicPlayerStatusWidget::RefreshRuneBadges() {
    if (!ViewModel) {
        return;
    }
    const UWorld *World = GetWorld();
    const double Now = World ? World->GetTimeSeconds() : 0.0;
    const TArray<FMythicRuneBadgeEntry> &Badges = ViewModel->GetRuneBadges();

    bool bAnyShown = false;
    bool bAnyLit = false;
    bool bAnyPending = false;
    for (int32 SlotIndex = 0; SlotIndex < RuneCellCount; SlotIndex++) {
        const FMythicRuneBadgeEntry *Entry =
            Badges.FindByPredicate([SlotIndex](const FMythicRuneBadgeEntry &Badge) { return Badge.SlotIndex == SlotIndex; });
        if (Entry) {
            bAnyShown = true;
            bAnyLit |= Entry->State == EMythicRuneHudState::Ready || Entry->State == EMythicRuneHudState::Active;
            bAnyPending |= Entry->EndTimeSeconds > Now;
        }
        UMythicRuneHudCellWidget *Cell = RuneCell(SlotIndex);
        if (!Cell) {
            continue;
        }
        if (Entry) {
            Cell->SetEntry(*Entry);
            Cell->SetProgress(RuneProgress(*Entry, Now));
            Cell->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        else {
            Cell->Clear();
            Cell->SetVisibility(ESlateVisibility::Collapsed);
        }
    }

    if (RuneRow) {
        const EMythicHUDSalience Want = bAnyLit ? EMythicHUDSalience::Lit : bAnyShown ? EMythicHUDSalience::Dim : EMythicHUDSalience::Hidden;
        if (UMythicHUDLayout *Layout = FindHUDLayout()) {
            Layout->SetElementSalience(RuneRow, Want);
        }
        else {
            ApplyFlag(RuneRow, bAnyShown);
        }
    }
    SetRuneTicking(bAnyPending);
}

void UMythicPlayerStatusWidget::TickRunes() {
    const UWorld *World = GetWorld();
    if (!ViewModel || !World) {
        SetRuneTicking(false);
        return;
    }
    const double Now = World->GetTimeSeconds();
    bool bAnyPending = false;
    for (const FMythicRuneBadgeEntry &Entry : ViewModel->GetRuneBadges()) {
        if (Entry.EndTimeSeconds <= 0.0) {
            continue;
        }
        if (UMythicRuneHudCellWidget *Cell = RuneCell(Entry.SlotIndex)) {
            Cell->SetProgress(RuneProgress(Entry, Now));
        }
        bAnyPending |= Now < Entry.EndTimeSeconds;
    }
    if (!bAnyPending) {
        SetRuneTicking(false);
    }
}

void UMythicPlayerStatusWidget::SetRuneTicking(bool bEnabled) {
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (bEnabled) {
        if (!World->GetTimerManager().IsTimerActive(RuneTimer)) {
            World->GetTimerManager().SetTimer(RuneTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { TickRunes(); }),
                                              RuneTickInterval, true);
        }
    }
    else {
        World->GetTimerManager().ClearTimer(RuneTimer);
    }
    for (int32 SlotIndex = 0; SlotIndex < RuneCellCount; SlotIndex++) {
        if (UMythicRuneHudCellWidget *Cell = RuneCell(SlotIndex)) {
            Cell->SetTicking(bEnabled);
        }
    }
}

UMythicHUDLayout *UMythicPlayerStatusWidget::FindHUDLayout() {
    if (UMythicHUDLayout *Cached = HUDLayout.Get()) {
        return Cached;
    }
    if (UMythicHUDLayout *Outer = GetTypedOuter<UMythicHUDLayout>()) {
        HUDLayout = Outer;
        return Outer;
    }
    if (const APlayerController *PC = GetOwningPlayer()) {
        for (TObjectIterator<UMythicHUDLayout> It; It; ++It) {
            UMythicHUDLayout *Layout = *It;
            if (IsValid(Layout) && !Layout->HasAnyFlags(RF_ClassDefaultObject) && Layout->GetOwningPlayer() == PC) {
                HUDLayout = Layout;
                return Layout;
            }
        }
    }
    return nullptr;
}

void UMythicPlayerStatusWidget::RefreshSalience() {
    UMythicHUDLayout *Layout = FindHUDLayout();
    if (!Layout || !ViewModel) {
        return;
    }

    const float LowestVital = FMath::Min(ViewModel->GetHealthPercent(), ViewModel->GetStaminaPercent());
    const bool bAfflicted = ViewModel->GetExhausted() || bStatusesShown;

    EMythicHUDSalience Want = EMythicHUDSalience::Hidden;
    if (bFallen || ViewModel->GetInCombat() || LowestVital < UrgentVitalFraction || bAfflicted) {
        Want = EMythicHUDSalience::Lit;
    }
    else if (ViewModel->GetStaminaPercent() < 0.999f || (GetWorld() && GetWorld()->GetTimerManager().GetTimerRemaining(RecoveryTimer) > 0.f)) {
        Want = EMythicHUDSalience::Dim;
    }

    Layout->SetElementSalience(this, Want);
}
