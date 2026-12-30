#include "UI/Nameplate/MythicNameplateActionRailWidget.h"

#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "UI/MythicUIStyle.h"
#include "UI/Nameplate/MythicNameplateRules.h"
#include "UI/Nameplate/MythicNameplateVisualStyle.h"
#include "CommonActionWidget.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"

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
    if (Projection.ShowsSecondVerb() && Projection.Actions[1].ActionTag == Action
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
            const bool bContinuing = BoundControls.IsValid() && BoundControls->IsContinuingAction(Action);
            if (bContinuing != (ContinuingAction == Action)) {
                ContinuingAction = bContinuing ? Action : FGameplayTag();
                RefreshEntries();
            }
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
    const auto &Style = FMythicUIStyle::Get();
    GetWorld()->GetTimerManager().SetTimer(FailureTimer, this, &ThisClass::UpdateFailure,
        1.0f / FMath::Max(Style.RefusalFramesPerSecond, 1), true);
    return true;
}

void UMythicNameplateActionRailWidget::UpdateFailure() {
    FMythicHoldIndicator *Indicator = FindIndicator(FailureAction);
    const float Elapsed = static_cast<float>(FPlatformTime::Seconds() - FailureStartedAt);
    const auto &Style = FMythicUIStyle::Get();
    const float FailurePulseDuration = Style.RefusalPulseSeconds;
    const float Duration = bShowingPrecheck ? FailurePulseDuration : Style.RefusalSeconds + FailurePulseDuration;
    if (!Indicator || !IsVisible() || Elapsed >= Duration) {
        ClearFailure();
        return;
    }
    const float Pulse = FMath::SmoothStep(0.0f, FailurePulseDuration, Elapsed);
    if (bShowingPrecheck) {
        const float Nudge = RenderPreferences.bReducedMotion ? 0.0f
            : Style.SpaceXS * (1.0f - Pulse) * FMath::Sin(Elapsed * 2.0f * PI / FailurePulseDuration);
        Indicator->SetFailurePresentation(0.0f, 0.0f, 1.0f - Pulse, Nudge);
        return;
    }
    Indicator->SetFailurePresentation(
        1.0f - FMath::SmoothStep(Style.RefusalSeconds, Duration, Elapsed),
        RenderPreferences.bReducedMotion ? 0.0f : Style.SpaceXS * (1.f - Pulse),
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
        ContinuingAction = {};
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

    if (!VisualStyle) return;
    if (RailSizeBox) {
        RailSizeBox->SetMaxDesiredWidth(VisualStyle->ActionRowSize.X);
        RailSizeBox->SetMaxDesiredHeight(VisualStyle->ActionRowSize.Y * 2.f);
    }
    for (UTextBlock *Text : {PrimaryActionText.Get(), SecondaryActionText.Get()}) {
        if (Text) {
            Text->SetAutoWrapText(false);
            Text->SetWrapTextAt(VisualStyle->ActionRowSize.X - FMythicUIStyle::Get().ActionRimSize - 2.f * FMythicUIStyle::Get().SpaceM);
            Text->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
            Text->SetFont(VisualStyle->ActionFont);
        }
    }
    PrimaryIndicator.SetLabelFont(VisualStyle->ActionFont);
    SecondaryIndicator.SetLabelFont(VisualStyle->ActionFont);
    RefreshEntries();
}

bool UMythicNameplateActionRailWidget::HasVisibleInteractionActions() const {
    return IsVisible() && GetRenderOpacity() > 0.0f && !Projection.Actions.IsEmpty();
}

void UMythicNameplateActionRailWidget::ResetForPool() {
    ClearFailure();
    ContinuingAction = {};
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
    // A closed stall can explain itself without advertising a button that cannot work.
    const bool bActionable = bVisible && bAvailable;
    Indicator.SetRequiresHold(bActionable && bRequiresHold);
    Indicator.SetVisible(bVisible);
    if (Glyph) {
        const UInputAction *InputAction = nullptr;
        if (bActionable && BoundControls.IsValid()) {
            if (InputTag.MatchesTagExact(FGameplayTag::RequestGameplayTag(TEXT("UI.Action.ContextPrimary"), false))) {
                const bool bAlternate = bRequiresHold && BoundControls->SplitsInteraction(Projection);
                InputAction = BoundControls->GetInputAction(bAlternate ? EMythicControl::Inspect : EMythicControl::Interact);
            }
            else if (InputTag.MatchesTagExact(FGameplayTag::RequestGameplayTag(TEXT("UI.Action.InspectEntity"), false))) {
                InputAction = BoundControls->GetInputAction(EMythicControl::Inspect);
            }
        }
        Glyph->SetEnhancedInputAction(const_cast<UInputAction *>(InputAction));
        Glyph->SetVisibility(bActionable ? ESlateVisibility::SelfHitTestInvisible
                                      : ESlateVisibility::Collapsed);
    }
    if (Text) {
        const bool bCanCancel = bActionable && bRequiresHold && ContinuingAction.IsValid()
            && FindIndicator(ContinuingAction) == &Indicator;
        Indicator.Word.Show(*Text, bVisible ? Label : FText::GetEmpty(), bCanCancel);
        const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
        const FLinearColor Color = VisualStyle ? VisualStyle->PrimaryTextColor : Style.Ink;
        Text->SetColorAndOpacity(FSlateColor(bAvailable ? Color : Style.InkSubtle));
        Text->SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible
                                     : ESlateVisibility::Collapsed);
    }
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
    const FMythicNameplateActionProjection *Secondary = Projection.ShowsSecondVerb() ? &Projection.Actions[1] : nullptr;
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
