#include "World/Harvesting/MythicHarvestPromptWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "CommonActionWidget.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInteractionColors.h"
#include "UI/Widgets/MythicInteractionPromptTransition.h"
#include "UI/Settings/MythicUserSettings.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"

namespace {
constexpr float PromptAnimationInterval = 1.0f / 60.0f;
constexpr float UnavailableFeedbackDuration = 0.22f;
constexpr float FeedbackNudge = 4.0f;
}

void UMythicHarvestPromptWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    UPanelWidget *IconParent = ToolIcon ? ToolIcon->GetParent() : nullptr;
    if (!IconParent || !WidgetTree) {
        return;
    }

    const int32 IconIndex = IconParent->GetChildIndex(ToolIcon);
    if (IconIndex == INDEX_NONE) {
        return;
    }
    UOverlay *IconSlot = WidgetTree->ConstructWidget<UOverlay>();
    UPanelSlot *SlotTemplate = ToolIcon->Slot;
    IconParent->RemoveChildAt(IconIndex);
    IconParent->InsertChildAt(IconIndex, IconSlot, SlotTemplate);
    PrimaryGlyph = WidgetTree->ConstructWidget<UCommonActionWidget>();
    USizeBox *GlyphBox = WidgetTree->ConstructWidget<USizeBox>();
    GlyphBox->SetMaxDesiredWidth(24.0f);
    GlyphBox->SetMaxDesiredHeight(18.0f);
    GlyphBox->SetContent(PrimaryGlyph);
    UWidget *Icons[] = {ToolIcon.Get(), GlyphBox};
    for (UWidget *Icon : Icons) {
        UOverlaySlot *GlyphSlot = IconSlot->AddChildToOverlay(Icon);
        GlyphSlot->SetHorizontalAlignment(HAlign_Center);
        GlyphSlot->SetVerticalAlignment(VAlign_Center);
    }
}

void UMythicHarvestPromptWidget::NativeDestruct() {
    ResetReveal();
    ResetUnavailableFeedback();
    Super::NativeDestruct();
}

void UMythicHarvestPromptWidget::SetFocusPresentation(const FMythicHarvestFocusPresentation &InFocus) {
    // Collapsed rather than Hidden: a hidden prompt still costs a Slate pre-pass for every child on a surface the
    // player is not looking at.
    const ESlateVisibility TargetVisibility = InFocus.bHasFocus
        ? ESlateVisibility::HitTestInvisible
        : ESlateVisibility::Collapsed;
    if (GetVisibility() != TargetVisibility) {
        SetVisibility(TargetVisibility);
    }
    bShowingUnavailable = InFocus.IsUnavailable();
    if (!bShowingUnavailable) {
        ResetUnavailableFeedback();
    }
    if (!InFocus.bHasFocus) {
        ResetReveal();
        return;
    }

    if (PromptLabel) {
        PromptLabel->SetText(InFocus.PromptText);
        PromptLabel->SetColorAndOpacity(FSlateColor(MythicInteractionColors::Text));
    }
    const bool bShowGlyph = PrimaryGlyph && InFocus.ContextAction;
    if (PrimaryGlyph) {
        PrimaryGlyph->SetEnhancedInputAction(InFocus.ContextAction);
        PrimaryGlyph->SetVisibility(bShowGlyph ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        PrimaryGlyph->SetRenderOpacity(bShowingUnavailable ? 0.58f : 1.0f);
    }
    if (ToolIcon) {
        const UMythicHarvestToolTypeDefinition *ToolType = InFocus.RequiredToolType;
        UObject *Icon = ToolType ? ToolType->Icon.Get() : nullptr;
        if (Icon) {
            ToolIcon->SetBrushResourceObject(Icon);
        }
        ToolIcon->SetVisibility(Icon && !bShowGlyph
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }

    OnFocusPresentationChanged(InFocus);
    if (PromptLabel && bShowingUnavailable) {
        if (UnavailableFeedbackTimer.IsValid()) {
            UpdateUnavailableFeedback();
        }
        else {
            PromptLabel->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().Negative));
        }
    }
}

void UMythicHarvestPromptWidget::SetFocusPresentationWithReveal(
    const FMythicHarvestFocusPresentation &InFocus, const bool bReveal) {
    if (bReveal) {
        ResetReveal();
    }
    SetFocusPresentation(InFocus);

    UWorld *World = GetWorld();
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    if (!bReveal || !InFocus.bHasFocus || !World
        || (Settings && Settings->GetReducedNameplateMotion())) {
        return;
    }
    RestingScale = GetRenderTransform().Scale;
    RestingOpacity = GetRenderOpacity();
    RevealStartedAt = FPlatformTime::Seconds();
    World->GetTimerManager().SetTimer(RevealTimer, this,
        &ThisClass::UpdateReveal, PromptAnimationInterval, true);
    UpdateReveal();
}

void UMythicHarvestPromptWidget::UpdateReveal() {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const float Progress = MythicInteractionPromptTransition::Progress(
        FPlatformTime::Seconds(), RevealStartedAt, Settings && Settings->GetReducedNameplateMotion());
    if (Progress >= 1.0f) {
        ResetReveal();
        return;
    }
    SetRenderScale(RestingScale * MythicInteractionPromptTransition::Scale(Progress));
    SetRenderOpacity(RestingOpacity * Progress);
}

void UMythicHarvestPromptWidget::ResetReveal() {
    if (!RevealTimer.IsValid()) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RevealTimer);
    }
    RevealTimer.Invalidate();
    SetRenderScale(RestingScale);
    SetRenderOpacity(RestingOpacity);
}

bool UMythicHarvestPromptWidget::TryPlayUnavailableFeedback() {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    UWorld *World = GetWorld();
    if (!World || !PromptLabel || !bShowingUnavailable || !IsVisible()
        || (Settings && !Settings->GetShowHarvestPrompts())) {
        return false;
    }
    if (!UnavailableFeedbackTimer.IsValid()) {
        RestingTranslation = GetRenderTransform().Translation;
    }
    FeedbackStartedAt = FPlatformTime::Seconds();
    World->GetTimerManager().SetTimer(UnavailableFeedbackTimer, this,
        &ThisClass::UpdateUnavailableFeedback, PromptAnimationInterval, true);
    UpdateUnavailableFeedback();
    return true;
}

void UMythicHarvestPromptWidget::UpdateUnavailableFeedback() {
    const float Progress = static_cast<float>((FPlatformTime::Seconds() - FeedbackStartedAt) / UnavailableFeedbackDuration);
    if (Progress >= 1.0f) {
        ResetUnavailableFeedback();
        return;
    }
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const float Offset = Settings && Settings->GetReducedNameplateMotion()
        ? 0.0f : FMath::Sin(2.0f * UE_PI * Progress) * (1.0f - Progress) * FeedbackNudge;
    SetRenderTranslation(RestingTranslation + FVector2D(Offset, 0.0f));
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    PromptLabel->SetColorAndOpacity(FSlateColor(FMath::Lerp(
        Style.Negative, MythicInteractionColors::Text, 0.3f * (1.0f - Progress))));
}

void UMythicHarvestPromptWidget::ResetUnavailableFeedback() {
    if (!UnavailableFeedbackTimer.IsValid()) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(UnavailableFeedbackTimer);
    }
    UnavailableFeedbackTimer.Invalidate();
    SetRenderTranslation(RestingTranslation);
    if (PromptLabel) {
        PromptLabel->SetColorAndOpacity(bShowingUnavailable
            ? FSlateColor(FMythicUIStyle::Get().Negative) : FSlateColor(MythicInteractionColors::Text));
    }
}
