// Copyright Stellar Games. All Rights Reserved.

#include "MythicBoundActionButton.h"

#include "CommonActionWidget.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "ICommonInputModule.h"
#include "Rendering/SlateRenderer.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "CommonTextBlock.h"
#include "Input/CommonUIActionRouterBase.h"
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

    if (Glyph && Text_ActionName) HoldIndicator.Attach(*Glyph, *Text_ActionName);
    HoldIndicator.SetPromptPadding(bActionBarPromptOnly);
    RefreshHoldIndicator();
}

void UMythicBoundActionButton::NativeDestruct() {
    StopWatchingBar();
    HoldIndicator.SetProgress(0.0f);
    Super::NativeDestruct();
}

void UMythicBoundActionButton::SetRepresentedAction(FUIActionBindingHandle InBindingHandle) {
    StopWatchingBar();
    MythicBindingHandle = InBindingHandle;
    if (InBindingHandle.GetDisplayInActionBar()) {
        if (auto *Router = UCommonUIActionRouterBase::Get(*this)) {
            BarChanged = Router->OnBoundActionsUpdated().AddUObject(this, &ThisClass::RefreshBarLabel);
        }
    }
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

void UMythicBoundActionButton::StopWatchingBar() {
    if (!BarChanged.IsValid()) return;
    if (auto *Router = UCommonUIActionRouterBase::Get(*this)) Router->OnBoundActionsUpdated().Remove(BarChanged);
    BarChanged.Reset();
}

void UMythicBoundActionButton::RefreshBarLabel() {
    // Pointer capture can delay rebuilding the bar past a switch from buying to selling.
    if (!MythicBindingHandle.IsValid() || !MythicBindingHandle.GetDisplayInActionBar()) {
        SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    if (!IsVisible()) RefreshInteractionMode();
    RefreshLegend();
}

void UMythicBoundActionButton::RefreshLegend() {
    FText Name = bHasLabelOverride ? LabelOverride : MythicBindingHandle.GetDisplayName();
    const auto *Menu = GetCounter();
    if (ActionCost) ActionCost->SetPrice(Menu ? Menu->GetActionPrice(MythicBindingHandle, Name) : 0);
    const bool bWaiting = Menu && Menu->IsWaitingForReceipt(MythicBindingHandle);
    if (bWaitingForReceipt != bWaiting) {
        bWaitingForReceipt = bWaiting;
        SetIsEnabled(!bWaitingForReceipt);
    }
    RefreshVerbStyle();
    if (Text_ActionName && !Text_ActionName->GetText().EqualTo(Name)) Text_ActionName->SetText(Name);
}

void UMythicBoundActionButton::NativeOnCurrentTextStyleChanged() {
    Super::NativeOnCurrentTextStyleChanged();
    RefreshVerbStyle();
}

void UMythicBoundActionButton::SetRoutedHover(TOptional<bool> Inside) {
    if (ChoiceLight) ChoiceLight->SetRoutedHover(Inside);
}

void UMythicBoundActionButton::SetPrimaryVerb(bool bPrimary) {
    bPrimaryVerb = bPrimary;
    RefreshVerbStyle();
}

void UMythicBoundActionButton::RefreshVerbStyle() {
    if (!Text_ActionName || !PrimaryStyle || !SecondaryStyle) return;
    // The designer can preview an unbound button before CommonInput loads.
    const auto *Confirm = MythicBindingHandle.IsValid() ? ICommonInputModule::GetSettings().GetEnhancedInputClickAction() : nullptr;
    const bool bConfirm = Confirm && MythicBindingHandle.GetActionName() == Confirm->GetFName();
    Text_ActionName->SetStyle(bPrimaryVerb || bConfirm ? PrimaryStyle : SecondaryStyle);

    // CommonUI swaps the entire face on hover. Only the ink may change under the pointer.
    const auto *State = GetCurrentTextStyle();
    if (State && State != GetStyleCDO()->GetNormalTextStyle()) {
        Text_ActionName->SetColorAndOpacity(FSlateColor(State->Color));
    }
}

void UMythicBoundActionButton::SetLabelOverride(const FText &InLabel) {
    LabelOverride = InLabel;
    bHasLabelOverride = true;
    UpdateInputActionWidget();
}

void UMythicBoundActionButton::FitAlternateLabel(const FText &Alternate) {
    if (!Text_ActionName) return;
    float Width = 0.f;
    if (!Alternate.IsEmpty()) {
        const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        const auto &Font = Text_ActionName->GetFont();
        Width = FMath::CeilToFloat(FMath::Max(Measure->Measure(LabelOverride, Font).X, Measure->Measure(Alternate, Font).X));
    }
    if (Text_ActionName->GetMinDesiredWidth() != Width) Text_ActionName->SetMinDesiredWidth(Width);
}

void UMythicBoundActionButton::ClearLabelOverride() {
    LabelOverride = FText::GetEmpty();
    bHasLabelOverride = false;
    UpdateInputActionWidget();
}

void UMythicBoundActionButton::SetActionBarPromptOnly(bool bInPromptOnly) {
    bActionBarPromptOnly = bInPromptOnly;
    HoldIndicator.SetPromptPadding(bActionBarPromptOnly);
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

    RefreshLegend();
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

const UMythicContainerMenuWidget *UMythicBoundActionButton::GetCounter() const {
    return !bHasLabelOverride && MythicBindingHandle.IsValid()
        ? Cast<UMythicContainerMenuWidget>(MythicBindingHandle.GetBoundWidget()) : nullptr;
}

void UMythicBoundActionButton::NativeOnPressed() {
    const auto *Menu = GetCounter();
    PressedRevision = Menu ? Menu->CommandRevision(MythicBindingHandle) : 0;
    Super::NativeOnPressed();
}

void UMythicBoundActionButton::NativeOnClicked() {
    if (const auto *Menu = GetCounter()) {
        if (Menu->CommandRevision(MythicBindingHandle) && !Menu->CheckPress(PressedRevision)) return;
    }
    Super::NativeOnClicked();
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
