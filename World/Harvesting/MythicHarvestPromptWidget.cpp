#include "World/Harvesting/MythicHarvestPromptWidget.h"

#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "CommonActionWidget.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"

void UMythicHarvestPromptWidget::NativeDestruct() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    ResetUnavailableFeedback();
    Super::NativeDestruct();
}

void UMythicHarvestPromptWidget::Retire(FSimpleDelegate WhenHidden) {
    bShowingUnavailable = false;
    ResetUnavailableFeedback();
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed, MoveTemp(WhenHidden));
}

void UMythicHarvestPromptWidget::SetFocusPresentation(const FMythicHarvestFocusPresentation &InFocus) {
    if (!InFocus.bHasFocus || InFocus.PromptText.IsEmptyOrWhitespace()) {
        Retire();
        return;
    }

    bShowingUnavailable = InFocus.IsUnavailable();
    if (!bShowingUnavailable) ResetUnavailableFeedback();
    const auto &Style = FMythicUIStyle::Get();
    PromptLabel->SetText(InFocus.PromptText);
    PromptLabel->SetColorAndOpacity(FSlateColor(bShowingUnavailable ? Style.Caution : Style.Ink));
    const bool bOfferAction = InFocus.ContextAction && !bShowingUnavailable;
    PrimaryGlyph->SetEnhancedInputAction(bOfferAction ? InFocus.ContextAction.Get() : nullptr);
    PrimaryGlyph->SetVisibility(bOfferAction ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (ToolIcon) {
        const auto *Tool = InFocus.RequiredToolType.Get();
        UObject *Icon = bShowingUnavailable && Tool ? Tool->Icon.Get() : nullptr;
        if (Icon) ToolIcon->SetBrushResourceObject(Icon);
        ToolIcon->SetVisibility(Icon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    OnFocusPresentationChanged(InFocus);
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible);
}

bool UMythicHarvestPromptWidget::TryPlayUnavailableFeedback() {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    if (!PromptLabel || !bShowingUnavailable || !IsVisible() || RestingTranslation.IsSet()
        || (Settings && !Settings->GetShowHarvestPrompts())) return false;
    if (!UMythicUIManagerSubsystem::BeginRefusal(*this, false,
        FMythicRefusalResponse::CreateUObject(this, &ThisClass::UpdateUnavailableFeedback))) return false;
    RestingTranslation = GetRenderTransform().Translation;
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    return true;
}

void UMythicHarvestPromptWidget::UpdateUnavailableFeedback(const FMythicRefusalFrame &Frame) {
    if (!RestingTranslation.IsSet()) return;
    if (Frame.bFinished) {
        ResetUnavailableFeedback();
        return;
    }
    const auto *Settings = UMythicUserSettings::Get();
    const bool bStill = Settings && (Settings->GetReducedNameplateMotion() || Settings->GetReducedInterfaceMotion());
    SetRenderTranslation(*RestingTranslation + FVector2D(bStill ? 0.f : Frame.Nudge, 0.f));
    const auto &Style = FMythicUIStyle::Get();
    const float Pulse = Settings && Settings->GetQuietFlashes() ? 0.f : Frame.Pulse;
    PromptLabel->SetColorAndOpacity(FSlateColor(FMath::Lerp(Style.Caution, Style.Negative, Pulse)));
}

void UMythicHarvestPromptWidget::ResetUnavailableFeedback() {
    if (!RestingTranslation.IsSet()) return;
    UMythicUIManagerSubsystem::CancelRefusal(*this);
    SetRenderTranslation(*RestingTranslation);
    RestingTranslation.Reset();
    if (PromptLabel) {
        const auto &Style = FMythicUIStyle::Get();
        PromptLabel->SetColorAndOpacity(FSlateColor(bShowingUnavailable ? Style.Caution : Style.Ink));
    }
}
