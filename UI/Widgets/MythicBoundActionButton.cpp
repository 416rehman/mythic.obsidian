// Copyright Stellar Games. All Rights Reserved.

#include "MythicBoundActionButton.h"

#include "CommonActionWidget.h"
#include "CommonTextBlock.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"

UMythicBoundActionButton::UMythicBoundActionButton(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    // A represented CommonUI hold binding owns the timing. Mirroring it into the button keeps pointer
    // interaction, Blueprint hold state, and glyph presentation on the same authoritative definition.
    bLinkRequiresHoldToBindingHold = true;
}

void UMythicBoundActionButton::NativeOnInitialized() {
    Super::NativeOnInitialized();

    if (WidgetTree && Glyph && Text_ActionName) {
        HoldIndicator.Attach(*WidgetTree, *Glyph, *Text_ActionName);
    }
    HoldIndicator.SetRestingBackgroundVisible(bActionBarPromptOnly);
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::NativeDestruct() {
    HoldIndicator.SetProgress(0.0f);
    Super::NativeDestruct();
}

void UMythicBoundActionButton::SetRepresentedAction(FUIActionBindingHandle InBindingHandle) {
    MythicBindingHandle = InBindingHandle;
    GlyphAction = nullptr;
    GameplayRequiresHold.Reset();
    HoldIndicator.SetProgress(0.0f);

    // Older Widget Blueprints serialized CommonUI's old false default. Enforce the project-wide contract
    // at the boundary so stale content cannot silently turn a hold prompt back into a tap-style button.
    bLinkRequiresHoldToBindingHold = true;

    Super::SetRepresentedAction(InBindingHandle);

    RefreshInteractionMode();
    RefreshGlyph();
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::SetLabelOverride(const FText &InLabel) {
    LabelOverride = InLabel;
    bHasLabelOverride = true;
    UpdateInputActionWidget();
}

void UMythicBoundActionButton::ClearLabelOverride() {
    LabelOverride = FText::GetEmpty();
    bHasLabelOverride = false;
    UpdateInputActionWidget();
}

void UMythicBoundActionButton::SetActionBarPromptOnly(bool bInPromptOnly) {
    bActionBarPromptOnly = bInPromptOnly;
    HoldIndicator.SetRestingBackgroundVisible(bActionBarPromptOnly);
    RefreshInteractionMode();
}

void UMythicBoundActionButton::RefreshInteractionMode() {
    SetIsFocusable(!bActionBarPromptOnly);
    // The shared WBP defaults to prompt visibility for the global action bar. Screen-local instances
    // must opt back into hit testing or they render like buttons while every mouse click passes through.
    SetVisibility(bActionBarPromptOnly ? ESlateVisibility::SelfHitTestInvisible
                                       : ESlateVisibility::Visible);
}

void UMythicBoundActionButton::SetGlyphEnhancedAction(const UInputAction *InAction) {
    GlyphAction = InAction;
    RefreshGlyph();
    RefreshInteractionMode();
}

void UMythicBoundActionButton::SetGlyphGameplayControl(EMythicControl Control) {
    const AMythicPlayerController *Controller = GetOwningPlayer<AMythicPlayerController>();
    const UMythicControlsComponent *Controls = Controller ? Controller->ControlsComponent.Get() : nullptr;
    SetGlyphEnhancedAction(Controls ? Controls->GetInputAction(Control) : nullptr);
}

void UMythicBoundActionButton::SetGameplayRequiresHold(const bool bInRequiresHold) {
    GameplayRequiresHold = bInRequiresHold;
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::SetGameplayHoldProgress(const float Progress, const float FillDurationSeconds) {
    HoldIndicator.SetProgress(Progress, FillDurationSeconds);
}

void UMythicBoundActionButton::UpdateInputActionWidget() {
    Super::UpdateInputActionWidget();

    if (Text_ActionName) {
        Text_ActionName->SetText(bHasLabelOverride ? LabelOverride : MythicBindingHandle.GetDisplayName());
    }
    RefreshGlyph();
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::UpdateHoldData(ECommonInputType CurrentInputType) {
    Super::UpdateHoldData(CurrentInputType);
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::NativeOnActionProgress(float HeldPercent) {
    Super::NativeOnActionProgress(HeldPercent);
    HoldIndicator.SetProgress(HeldPercent, GetRequiredHoldTime());
}

void UMythicBoundActionButton::NativeOnActionComplete() {
    HoldIndicator.SetProgress(1.0f, GetRequiredHoldTime());
    Super::NativeOnActionComplete();
    HoldIndicator.SetProgress(0.0f);
}

void UMythicBoundActionButton::NativeOnReleased() {
    Super::NativeOnReleased();
    HoldIndicator.SetProgress(0.0f);
}

bool UMythicBoundActionButton::NativeOnHoldProgressRollback(float DeltaTime) {
    const bool bContinue = Super::NativeOnHoldProgressRollback(DeltaTime);
    HoldIndicator.SetProgress(0.0f);
    return bContinue;
}

void UMythicBoundActionButton::RefreshHoldIndicator() {
    HoldIndicator.SetRequiresHold(GameplayRequiresHold.Get(GetRequiresHold()));
}

void UMythicBoundActionButton::RefreshGlyph() {
    if (!Glyph) {
        return;
    }
    if (GlyphAction || !MythicBindingHandle.IsValid()) {
        Glyph->SetEnhancedInputAction(const_cast<UInputAction *>(GlyphAction.Get()));
    } else {
        if (Glyph->GetEnhancedInputAction()) {
            Glyph->SetEnhancedInputAction(nullptr);
        }
        Glyph->SetInputActionBinding(MythicBindingHandle);
    }
}
