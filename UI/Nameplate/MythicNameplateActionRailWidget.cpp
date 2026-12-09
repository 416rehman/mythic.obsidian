#include "UI/Nameplate/MythicNameplateActionRailWidget.h"

#include "Components/Border.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInteractionColors.h"
#include "UI/Nameplate/MythicNameplateRules.h"
#include "UI/Nameplate/MythicNameplateVisualStyle.h"
#include "CommonActionWidget.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"

namespace {
constexpr float FailureDuration = 1.45f;
constexpr float FailureFadeStart = 0.90f;
constexpr float FailurePulseDuration = 0.22f;
}

void UMythicNameplateActionRailWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (WidgetTree && PrimaryGlyph && PrimaryActionText) {
        PrimaryIndicator.Attach(*WidgetTree, *PrimaryGlyph, *PrimaryActionText, true);
    }
    if (WidgetTree && SecondaryGlyph && SecondaryActionText) {
        SecondaryIndicator.Attach(*WidgetTree, *SecondaryGlyph, *SecondaryActionText, true);
    }
    Projection.Actions.Reserve(2);
    SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicNameplateActionRailWidget::NativeConstruct() {
    Super::NativeConstruct();
    if (AMythicPlayerController *Controller = GetOwningPlayer<AMythicPlayerController>()) {
        BoundController = Controller;
        Controller->OnContextActionRejected.BindUObject(this, &ThisClass::HandleContextActionRejected);
        BoundControls = Controller->ControlsComponent;
    }
    if (BoundControls.IsValid()) {
        BoundControls->OnInteractionHoldProgress.RemoveAll(this);
        BoundControls->OnInteractionHoldProgress.AddUObject(this, &ThisClass::HandleInteractionHold);
    }
    RefreshEntries();
}

void UMythicNameplateActionRailWidget::NativeDestruct() {
    PrimaryIndicator.SetProgress(0.0f);
    SecondaryIndicator.SetProgress(0.0f);
    ClearFailure();
    if (BoundControls.IsValid()) {
        BoundControls->OnInteractionHoldProgress.RemoveAll(this);
    }
    if (BoundController.IsValid() && BoundController->OnContextActionRejected.IsBoundToObject(this)) {
        BoundController->OnContextActionRejected.Unbind();
    }
    BoundControls.Reset();
    BoundController.Reset();
    Super::NativeDestruct();
}

FMythicHoldIndicator *UMythicNameplateActionRailWidget::FindIndicator(const FGameplayTag Action) {
    if (!Projection.Actions.IsEmpty() && Projection.Actions[0].ActionTag == Action
        && PrimaryActionText && PrimaryActionText->IsVisible()) {
        return &PrimaryIndicator;
    }
    if (ShowsSecondaryAction() && Projection.Actions[1].ActionTag == Action
        && SecondaryActionText && SecondaryActionText->IsVisible()) {
        return &SecondaryIndicator;
    }
    return nullptr;
}

void UMythicNameplateActionRailWidget::HandleInteractionHold(
    const FMythicEntityPresentationInstance &Subject, const FGameplayTag Action, const float Progress,
    const float FillDurationSeconds) {
    if (Projection.Instance == Subject) {
        if (FMythicHoldIndicator *Indicator = FindIndicator(Action)) {
            Indicator->SetProgress(Progress, FillDurationSeconds);
        }
    }
}

bool UMythicNameplateActionRailWidget::HandleContextActionRejected(
    const FMythicEntityPresentationInstance &Subject, const FGameplayTag Action, const FText &Reason,
    const bool bPrecheck) {
    if (!GetWorld() || !IsVisible() || GetRenderOpacity() <= 0.0f || Projection.Instance != Subject) {
        return false;
    }
    FMythicHoldIndicator *Indicator = FindIndicator(Action);
    if (!Indicator) {
        return false;
    }
    ClearFailure();
    FailureAction = Action;
    FailureStartedAt = FPlatformTime::Seconds();
    bShowingPrecheck = bPrecheck;
    Indicator->SetFailureText(bPrecheck ? FText::GetEmpty() : Reason);
    Indicator->SetFailurePresentation(bPrecheck ? 0.0f : 1.0f, 0.0f, 1.0f);
    GetWorld()->GetTimerManager().SetTimer(FailureTimer, this, &ThisClass::UpdateFailure, 1.0f / 60.0f, true);
    return true;
}

void UMythicNameplateActionRailWidget::UpdateFailure() {
    FMythicHoldIndicator *Indicator = FindIndicator(FailureAction);
    const float Elapsed = static_cast<float>(FPlatformTime::Seconds() - FailureStartedAt);
    const float Duration = bShowingPrecheck ? FailurePulseDuration : FailureDuration;
    if (!Indicator || !IsVisible() || Elapsed >= Duration) {
        ClearFailure();
        return;
    }
    const float Pulse = FMath::SmoothStep(0.0f, FailurePulseDuration, Elapsed);
    if (bShowingPrecheck) {
        const float Nudge = RenderPreferences.bReducedMotion ? 0.0f
            : 3.0f * (1.0f - Pulse) * FMath::Sin(Elapsed * 2.0f * PI / FailurePulseDuration);
        Indicator->SetFailurePresentation(0.0f, 0.0f, 1.0f - Pulse, Nudge);
        return;
    }
    Indicator->SetFailurePresentation(
        1.0f - FMath::SmoothStep(FailureFadeStart, FailureDuration, Elapsed),
        RenderPreferences.bReducedMotion ? 0.0f : 5.0f * Pulse,
        1.0f - Pulse);
}

void UMythicNameplateActionRailWidget::ClearFailure() {
    if (!FailureAction.IsValid()) {
        return;
    }
    FailureAction = FGameplayTag();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(FailureTimer);
    }
    for (FMythicHoldIndicator *Indicator : {&PrimaryIndicator, &SecondaryIndicator}) {
        Indicator->SetFailurePresentation(0.0f, 0.0f, 0.0f);
        Indicator->SetFailureText(FText::GetEmpty());
    }
}

void UMythicNameplateActionRailWidget::ApplyProjection(
    const FMythicNameplateActionRailProjection &InProjection) {
    if (!InProjection.IsPresentable()) {
        ResetForPool();
        return;
    }

    if (Projection.Instance != InProjection.Instance) {
        ClearFailure();
    }
    if (!FMythicNameplateRules::AreActionRailProjectionsEquivalent(Projection, InProjection)) {
        PrimaryIndicator.SetProgress(0.0f);
        SecondaryIndicator.SetProgress(0.0f);
    }
    const FMythicHoldIndicator *FailedIndicator = FailureAction.IsValid()
        ? FindIndicator(FailureAction) : nullptr;
    Projection.Instance = InProjection.Instance;
    Projection.Actions.Reset();
    for (const FMythicNameplateActionProjection &Action :
         InProjection.Actions) {
        if (Projection.Actions.Num() >= 2) {
            break;
        }
        if (Action.InputActionTag.IsValid()
            && !Action.ResolvedLabel.IsEmpty()) {
            Projection.Actions.Add(Action);
        }
    }
    Projection.bInspectAvailable = InProjection.bInspectAvailable
        && InProjection.InspectInputActionTag.IsValid()
        && !InProjection.ResolvedInspectLabel.IsEmpty();
    Projection.InspectInputActionTag = Projection.bInspectAvailable
        ? InProjection.InspectInputActionTag : FGameplayTag();
    Projection.ResolvedInspectLabel = Projection.bInspectAvailable
        ? InProjection.ResolvedInspectLabel : FText::GetEmpty();
    if (Projection.Actions.IsEmpty()
        && !Projection.bInspectAvailable) {
        ResetForPool();
        return;
    }
    RefreshEntries();
    if (FailedIndicator && FailedIndicator != FindIndicator(FailureAction)) {
        ClearFailure();
    }

    SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    OnActionRailProjectionChanged();
}

void UMythicNameplateActionRailWidget::SetPresentationStyle(
    UMythicNameplateVisualStyle *InStyle,
    const FMythicNameplateRenderPreferences &InPreferences) {
    const bool bReducedMotionEnabled =
        !RenderPreferences.bReducedMotion
        && InPreferences.bReducedMotion;
    VisualStyle = InStyle;
    RenderPreferences = InPreferences;
    RenderPreferences.Scale = FMath::Clamp(RenderPreferences.Scale,
                                            0.75f, 1.5f);
    if (bReducedMotionEnabled) {
        StopAllAnimations();
    }
    SetRenderScale(FVector2D(RenderPreferences.Scale));

    for (UTextBlock *Text : {PrimaryActionText.Get(),
                             SecondaryActionText.Get()}) {
        if (Text) {
            Text->SetAutoWrapText(false);
            Text->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
        }
    }
    if (!VisualStyle) {
        return;
    }

    if (RailSizeBox) {
        RailSizeBox->SetMaxDesiredWidth(
            VisualStyle->ActionRailMaximumSize.X);
        RailSizeBox->SetMaxDesiredHeight(
            VisualStyle->ActionRailMaximumSize.Y);
    }
    if (RailSurface) {
        // Keep the focused action prompt visually attached to the world, not
        // rendered as a second panel beneath the nameplate.
        RailSurface->SetBrushColor(FLinearColor::Transparent);
    }
    FSlateFontInfo ActionFont = VisualStyle->SecondaryFont;
    ActionFont.Size = 13;
    for (UTextBlock *Text : {PrimaryActionText.Get(),
                             SecondaryActionText.Get()}) {
        if (Text) {
            Text->SetFont(ActionFont);
        }
    }
    PrimaryIndicator.SetLabelFont(ActionFont);
    SecondaryIndicator.SetLabelFont(ActionFont);
    RefreshEntries();
}

bool UMythicNameplateActionRailWidget::HasVisibleInteractionActions() const {
    return IsVisible() && GetRenderOpacity() > 0.0f && !Projection.Actions.IsEmpty();
}

void UMythicNameplateActionRailWidget::ResetForPool() {
    ClearFailure();
    Projection.Instance.Reset();
    Projection.Actions.Reset();
    Projection.bInspectAvailable = false;
    Projection.InspectInputActionTag = FGameplayTag();
    Projection.ResolvedInspectLabel = FText::GetEmpty();
    RefreshEntries();
    StopAllAnimations();
    SetRenderTranslation(FVector2D::ZeroVector);
    SetRenderOpacity(0.0f);
    OnActionRailReleased();
    SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicNameplateActionRailWidget::ApplyEntry(
    UCommonActionWidget *Glyph, UTextBlock *Text, FMythicHoldIndicator &Indicator,
    const FGameplayTag &InputTag, const FText &Label, const bool bRequiresHold, const bool bAvailable) {
    const bool bVisible = InputTag.IsValid() && !Label.IsEmpty();
    Indicator.SetRequiresHold(bVisible && bRequiresHold && bAvailable);
    Indicator.SetVisible(bVisible);
    if (Glyph) {
        const UInputAction *InputAction = nullptr;
        if (bVisible && BoundControls.IsValid()) {
            if (InputTag.MatchesTagExact(FGameplayTag::RequestGameplayTag(TEXT("UI.Action.ContextPrimary"), false))) {
                InputAction = BoundControls->GetInputAction(EMythicControl::Interact);
            }
            else if (InputTag.MatchesTagExact(FGameplayTag::RequestGameplayTag(TEXT("UI.Action.InspectEntity"), false))) {
                InputAction = BoundControls->GetInputAction(EMythicControl::Inspect);
            }
        }
        Glyph->SetEnhancedInputAction(const_cast<UInputAction *>(InputAction));
        Glyph->SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible
                                      : ESlateVisibility::Collapsed);
    }
    if (Text) {
        Text->SetText(bVisible ? Label : FText::GetEmpty());
        const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
        Text->SetColorAndOpacity(FSlateColor(bAvailable ? MythicInteractionColors::Text : Style.Negative));
        Text->SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible
                                     : ESlateVisibility::Collapsed);
    }
}

bool UMythicNameplateActionRailWidget::ShowsSecondaryAction() const {
    return Projection.Actions.Num() > 1
        && (!Projection.bInspectAvailable
            || Projection.Actions[0].InputActionTag == Projection.Actions[1].InputActionTag);
}

void UMythicNameplateActionRailWidget::RefreshEntries() {
    if (!Projection.IsPresentable()) {
        ApplyEntry(PrimaryGlyph, PrimaryActionText, PrimaryIndicator, FGameplayTag(), FText::GetEmpty());
        ApplyEntry(SecondaryGlyph, SecondaryActionText, SecondaryIndicator, FGameplayTag(), FText::GetEmpty());
        return;
    }

    const FMythicNameplateActionProjection *Primary =
        Projection.Actions.IsEmpty() ? nullptr : &Projection.Actions[0];
    const FGameplayTag PrimaryInputTag =
        Primary ? Primary->InputActionTag : FGameplayTag();
    ApplyEntry(PrimaryGlyph, PrimaryActionText, PrimaryIndicator, PrimaryInputTag,
               Primary ? (Primary->bAvailable ? Primary->ResolvedLabel : Primary->UnavailableReason) : FText::GetEmpty(),
               Primary && Primary->HoldDurationSeconds > 0.0f, !Primary || Primary->bAvailable);
    const FMythicNameplateActionProjection *Secondary = ShowsSecondaryAction() ? &Projection.Actions[1] : nullptr;
    if (Projection.bInspectAvailable && !Secondary) {
        ApplyEntry(SecondaryGlyph, SecondaryActionText, SecondaryIndicator,
                   Projection.InspectInputActionTag,
                   Projection.ResolvedInspectLabel);
    } else {
        const FGameplayTag SecondaryInputTag =
            Secondary ? Secondary->InputActionTag : FGameplayTag();
        ApplyEntry(SecondaryGlyph, SecondaryActionText, SecondaryIndicator, SecondaryInputTag,
                   Secondary ? (Secondary->bAvailable ? Secondary->ResolvedLabel : Secondary->UnavailableReason) : FText::GetEmpty(),
                   Secondary && Secondary->HoldDurationSeconds > 0.0f, !Secondary || Secondary->bAvailable);
    }
}
