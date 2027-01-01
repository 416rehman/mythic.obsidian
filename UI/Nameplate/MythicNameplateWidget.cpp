#include "UI/Nameplate/MythicNameplateWidget.h"
#include "UI/MythicSignalPalette.h"

#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "Components/HorizontalBox.h"
#include "Engine/Texture2D.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "UI/Nameplate/MythicNameplateViewModel.h"
#include "UI/Nameplate/MythicNameplateVisualStyle.h"
#include "UI/Widgets/MythicBarWidget.h"

#define LOCTEXT_NAMESPACE "MythicNameplateWidget"

namespace {
void ApplyOptionalText(UTextBlock *Widget, const FText &Text) {
    if (!Widget) {
        return;
    }
    Widget->SetText(Text);
    Widget->SetVisibility(Text.IsEmpty()
        ? ESlateVisibility::Collapsed
        : ESlateVisibility::SelfHitTestInvisible);
}

void ConfigureSingleLineText(UTextBlock *Widget,
                             const FSlateFontInfo &Font,
                             const FLinearColor &Color) {
    if (!Widget) {
        return;
    }
    Widget->SetFont(Font);
    Widget->SetColorAndOpacity(FSlateColor(Color));
    Widget->SetAutoWrapText(false);
    Widget->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
}

void ApplyOptionalIcon(UImage *Image, USizeBox *Bounds,
                       const FMythicNameplateIconToken *Token,
                       const float LogicalScale = 1.0f) {
    const bool bRenderable = Token && Token->IsRenderable();
    const ESlateVisibility Visibility = bRenderable
        ? ESlateVisibility::SelfHitTestInvisible
        : ESlateVisibility::Collapsed;

    if (Image) {
        Image->SetBrushFromTexture(
            bRenderable ? Token->Texture.Get() : nullptr, false);
        if (bRenderable) {
            Image->SetColorAndOpacity(Token->Tint);
        }
        Image->SetVisibility(Visibility);
    }
    if (Bounds) {
        if (bRenderable) {
            const float SafeScale = FMath::Clamp(LogicalScale,
                                                 0.5f, 2.0f);
            Bounds->SetWidthOverride(Token->LogicalSize.X * SafeScale);
            Bounds->SetHeightOverride(Token->LogicalSize.Y * SafeScale);
        }
        Bounds->SetVisibility(Visibility);
    }
}

bool IsTerminalOrRescueCue(const EMythicNameplatePrimaryCue Cue) {
    return Cue == EMythicNameplatePrimaryCue::Downed
        || Cue == EMythicNameplatePrimaryCue::Dying;
}

bool IsActionableCue(const EMythicNameplatePrimaryCue Cue) {
    return Cue == EMythicNameplatePrimaryCue::DirectedTalk
        || Cue == EMythicNameplatePrimaryCue::QuestTurnIn
        || Cue == EMythicNameplatePrimaryCue::QuestOffer
        || Cue == EMythicNameplatePrimaryCue::Service;
}

const FMythicNameplateIconToken *ResolvePrimarySemanticIcon(
    const UMythicNameplateVisualStyle *Style,
    const FMythicNameplateProjection &Projection) {
    if (!Style) {
        return nullptr;
    }

    // A plate has one emblem slot. Life-state safety, authored rank, danger,
    // and contextual meaning must not accumulate into competing symbols.
    // Viewer attention is deliberately excluded: the reticle and disclosure
    // treatment already communicate focus/target selection.
    if (IsTerminalOrRescueCue(Projection.PrimaryCue)) {
        return Style->ResolveCueIcon(Projection.PrimaryCue);
    }
    if (IsActionableCue(Projection.PrimaryCue)) {
        return Style->ResolveCueIcon(Projection.PrimaryCue);
    }
    if (const FMythicNameplateIconToken *Target =
            Style->ResolveTargetIcon(Projection.AttentionState)) {
        return Target;
    }
    if (const FMythicNameplateIconToken *Rank =
            Style->ResolveRankIcon(Projection.PresentedCombatRank)) {
        return Rank;
    }
    if (const FMythicNameplateIconToken *Threat =
            Style->ResolveThreatIcon(Projection.ThreatBand)) {
        return Threat;
    }

    // A generic action is already represented by the input glyph plus verb
    // in the action rail. Repeating an abstract interaction mark here adds no
    // player-facing meaning.
    if (Projection.PrimaryCue == EMythicNameplatePrimaryCue::OtherAction
        || Projection.PrimaryCue
            == EMythicNameplatePrimaryCue::ObservableActivity) {
        return nullptr;
    }
    return Style->ResolveCueIcon(Projection.PrimaryCue);
}
} // namespace

void UMythicNameplateWidget::NativeConstruct() {
    Super::NativeConstruct();
    RefreshNativeBindings();
}

void UMythicNameplateWidget::NativeDestruct() {
    ResetStatusBadges();
    Super::NativeDestruct();
}

void UMythicNameplateWidget::SetNameplateViewModel(
    UMythicNameplateViewModel *InViewModel) {
    ViewModel = InViewModel;
}

void UMythicNameplateWidget::SetPresentationStyle(
    UMythicNameplateVisualStyle *InVisualStyle,
    const FMythicNameplateRenderPreferences &InPreferences) {
    FMythicNameplateRenderPreferences Sanitized = InPreferences;
    Sanitized.Scale = FMath::Clamp(Sanitized.Scale, 0.75f, 1.5f);
    const bool bReducedMotionEnabled =
        !RenderPreferences.bReducedMotion && Sanitized.bReducedMotion;
    const bool bPreferencesChanged = RenderPreferences != Sanitized;
    const bool bStyleChanged = VisualStyle != InVisualStyle;
    if (!bPreferencesChanged && !bStyleChanged) {
        return;
    }

    VisualStyle = InVisualStyle;
    RenderPreferences = Sanitized;
    if (bReducedMotionEnabled) {
        StopAllAnimations();
    }
    SetRenderScale(FVector2D(RenderPreferences.Scale));
    RefreshNativeBindings();
    OnNameplateRenderPreferencesChanged();
}

void UMythicNameplateWidget::SetRenderPreferences(
    const FMythicNameplateRenderPreferences &InPreferences) {
    SetPresentationStyle(VisualStyle, InPreferences);
}

void UMythicNameplateWidget::NotifyProjectionChanged() {
    RefreshNativeBindings();
    OnNameplateProjectionChanged();
}

void UMythicNameplateWidget::ResetForPool() {
    if (ViewModel) {
        ViewModel->Reset();
    }
    ResetNativeBindings();
    SetRenderTranslation(FVector2D::ZeroVector);
    SetRenderOpacity(0.0f);
    StopAllAnimations();
    OnNameplateReleased();
    SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicNameplateWidget::RefreshNativeBindings() {
    if (!ViewModel || !ViewModel->GetProjection().IsPresentable()) {
        ResetNativeBindings();
        return;
    }

    const FMythicNameplateProjection &Projection =
        ViewModel->GetProjection();
    ApplyVisualStyle(Projection);
    ApplyOptionalText(NameText, Projection.ResolvedName);
    ApplyOptionalText(SubtitleText, Projection.ResolvedSubtitle);
    const auto *Primary = ResolvePrimarySemanticIcon(VisualStyle, Projection);
    ApplyOptionalIcon(SemanticIcon, SemanticIconBox, Primary);
    if (Primary && Primary->IsRenderable() && SemanticIcon && VisualStyle
        && Primary == VisualStyle->ResolveThreatIcon(Projection.ThreatBand)) {
        SemanticIcon->SetColorAndOpacity(FMythicSignalPalette::Signal(EMythicSignalRole::Danger, Primary->Tint));
    }
    ApplyOptionalText(LevelText, Projection.ResolvedLevelText);

    if (HealthBar) {
        HealthBar->PresentHealth(Projection.HealthFraction, Projection.bShowHealth, RenderPreferences.bReducedMotion);
    }
    if (HealthSizeBox) {
        HealthSizeBox->SetVisibility(Projection.bShowHealth
            ? ESlateVisibility::SelfHitTestInvisible
            : ESlateVisibility::Collapsed);
    }

    FNumberFormattingOptions PercentFormat;
    PercentFormat.SetMaximumFractionalDigits(0);
    ApplyOptionalText(
        HealthPercentText,
        Projection.bShowHealth && Projection.bHealthPercentEligible
                && RenderPreferences.bShowHealthPercent
            ? FText::AsPercent(
                  FMath::Clamp(Projection.HealthFraction, 0.0f, 1.0f),
                  &PercentFormat)
            : FText::GetEmpty());

    RefreshStatusBadges(Projection);
}

void UMythicNameplateWidget::ResetNativeBindings() {
    ApplyOptionalText(NameText, FText::GetEmpty());
    ApplyOptionalText(SubtitleText, FText::GetEmpty());
    ApplyOptionalIcon(SemanticIcon, SemanticIconBox, nullptr);
    ApplyOptionalText(LevelText, FText::GetEmpty());
    ApplyOptionalText(HealthPercentText, FText::GetEmpty());
    ResetStatusBadges();
    if (HealthBar) {
        HealthBar->PresentHealth(0.f, false, RenderPreferences.bReducedMotion);
    }
    if (HealthSizeBox) {
        HealthSizeBox->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicNameplateWidget::ApplyVisualStyle(
    const FMythicNameplateProjection &Projection) {
    if (!VisualStyle) {
        return;
    }

    const FMythicNameplateProfileGeometry &Geometry =
        VisualStyle->ResolveGeometry(Projection.DisclosureTier,
                                     Projection.VisualFamily,
                                     Projection.PresentedCombatRank);
    if (PlateSizeBox) {
        PlateSizeBox->SetMaxDesiredWidth(Geometry.MaximumSize.X);
        PlateSizeBox->SetMaxDesiredHeight(Geometry.MaximumSize.Y);
    }
    if (HealthSizeBox) {
        HealthSizeBox->SetWidthOverride(Geometry.HealthBandWidth);
        HealthSizeBox->SetHeightOverride(Geometry.HealthBandHeight);
    }
    FLinearColor PrimaryTextColor = VisualStyle->PrimaryTextColor;
    FLinearColor SecondaryTextColor = VisualStyle->SecondaryTextColor;

    FSlateFontInfo IdentityFont = VisualStyle->IdentityFont;
    IdentityFont.Size = Geometry.IdentityFontSize;
    ConfigureSingleLineText(NameText, IdentityFont, PrimaryTextColor);

    FSlateFontInfo SecondaryFont = VisualStyle->SecondaryFont;
    ConfigureSingleLineText(SubtitleText, SecondaryFont,
                            SecondaryTextColor);
    ConfigureSingleLineText(LevelText, SecondaryFont,
                            SecondaryTextColor);
    ConfigureSingleLineText(HealthPercentText, SecondaryFont,
                            SecondaryTextColor);
    ConfigureSingleLineText(StatusOverflowText, SecondaryFont, SecondaryTextColor);
    for (int32 I = 0, N = ConditionCount(); I < N; ++I) {
        if (auto *Mark = ConditionAt(I)) Mark->SetInk(SecondaryFont, PrimaryTextColor);
    }

    if (HealthBar) {
        const FLinearColor HealthColor = Projection.VisualFamily == EMythicNameplateVisualFamily::AllySafety
            ? FMythicSignalPalette::Signal(EMythicSignalRole::Ally, VisualStyle->AllyHealthFillColor)
            : FMythicSignalPalette::Signal(EMythicSignalRole::Harm, VisualStyle->HealthFillColor);
        HealthBar->SetColorAndOpacity(HealthColor);
    }
}

void UMythicNameplateCondition::SetInk(const FSlateFontInfo &Font, const FLinearColor &Color) {
    ConfigureSingleLineText(Caption, Font, Color);
    ConfigureSingleLineText(Count, Font, Color);
}

void UMythicNameplateCondition::Present(const FMythicNameplateStatusCandidate &Status, bool bShowName) {
    // Only the director can disclose an icon. An unavailable mark uses the resolved label immediately.
    UTexture2D *Texture = Status.Icon.Get();
    if (Icon->GetBrush().GetResourceObject() != Texture) Icon->SetBrushFromTexture(Texture);
    auto Tint = Status.DisplayColor.GetClamped();
    Tint.A = 1.f;
    Icon->SetColorAndOpacity(Tint);
    Bounds->SetVisibility(Texture ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    ApplyOptionalText(Caption, !Texture || bShowName ? Status.ResolvedLabel : FText());
    ApplyOptionalText(Count, Status.StackCount > 1
        ? FText::Format(LOCTEXT("StatusStack", "×{0}"), FText::AsNumber(Status.StackCount)) : FText());
#if WITH_ACCESSIBILITY
    FMythicUIStyle::Describe(*this, Status.StackCount > 1
        ? FText::Format(LOCTEXT("StatusStackReading", "{0}. Stacks {1}"), Status.ResolvedLabel, FText::AsNumber(Status.StackCount))
        : Status.ResolvedLabel);
#endif
    if (!IsVisible()) UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible);
}

void UMythicNameplateCondition::Clear() {
    // The plate fades as a unit. A different subject must never inherit even one frame of this icon.
    if (IsVisible()) {
        UMythicUIManagerSubsystem::CancelTransition(this);
        SetVisibility(ESlateVisibility::Collapsed);
    }
    if (Icon->GetBrush().GetResourceObject()) Icon->SetBrushFromTexture(nullptr);
    Icon->SetColorAndOpacity(FLinearColor::White);
    Bounds->SetVisibility(ESlateVisibility::Collapsed);
    ApplyOptionalText(Caption, FText());
    ApplyOptionalText(Count, FText());
#if WITH_ACCESSIBILITY
    FMythicUIStyle::Describe(*this, FText());
#endif
}

int32 UMythicNameplateWidget::ConditionCount() const {
    return StatusBadgeHost && StatusOverflowText ? StatusBadgeHost->GetChildIndex(StatusOverflowText) : 0;
}

UMythicNameplateCondition *UMythicNameplateWidget::ConditionAt(int32 Index) const {
    return StatusBadgeHost ? Cast<UMythicNameplateCondition>(StatusBadgeHost->GetChildAt(Index)) : nullptr;
}

void UMythicNameplateWidget::RefreshStatusBadges(const FMythicNameplateProjection &Projection) {
    if (!StatusBadgeHost) return;
    for (int32 Index = 0, N = ConditionCount(); Index < N; ++Index) {
        auto *Mark = ConditionAt(Index);
        if (!Mark) continue;
        if (Projection.Statuses.IsValidIndex(Index)) {
            Mark->Present(Projection.Statuses[Index], RenderPreferences.bShowStatusText && Index == 0);
        } else if (Mark->IsVisible()) {
            Mark->Clear();
        }
    }
    const bool bOverflow = Projection.StatusOverflowCount > 0;
    ApplyOptionalText(StatusOverflowText, bOverflow
        ? FText::Format(LOCTEXT("StatusOverflow", "+{0}"), FText::AsNumber(Projection.StatusOverflowCount)) : FText());
    StatusBadgeHost->SetVisibility(!Projection.Statuses.IsEmpty() || bOverflow
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicNameplateWidget::ResetStatusBadges() {
    if (!StatusBadgeHost) return;
    for (int32 I = 0, N = ConditionCount(); I < N; ++I) {
        if (auto *Mark = ConditionAt(I); Mark && Mark->IsVisible()) Mark->Clear();
    }
    ApplyOptionalText(StatusOverflowText, FText());
    StatusBadgeHost->SetVisibility(ESlateVisibility::Collapsed);
}

#undef LOCTEXT_NAMESPACE
