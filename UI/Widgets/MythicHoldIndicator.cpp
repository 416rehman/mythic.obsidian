#include "UI/Widgets/MythicHoldIndicator.h"

#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "CommonActionWidget.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInteractionColors.h"
#include "UI/Widgets/MythicHoldAudioSubsystem.h"

namespace {
constexpr float BackingCornerRadius = 8.0f;
constexpr float PromptGap = 6.0f;
constexpr float GlyphGap = 4.0f;
constexpr float CaptionGap = 5.0f;
const FMargin PromptPadding(6.0f, 3.0f);
const FLinearColor RestingBackground = MythicInteractionColors::Graphite.CopyWithNewOpacity(0.48f);
}

void FMythicHoldIndicator::Attach(UWidgetTree &Tree, UCommonActionWidget &Glyph, UTextBlock &Label,
                                  const bool bSupportsFailure) {
    UHorizontalBox *Parent = Cast<UHorizontalBox>(Glyph.GetParent());
    if (!Parent || Label.GetParent() != Parent || Body.IsValid()) {
        return;
    }
    const int32 FirstIndex = Parent->GetChildIndex(&Glyph);
    const int32 LastIndex = Parent->GetChildIndex(&Label);
    if (FirstIndex == INDEX_NONE || LastIndex <= FirstIndex) {
        return;
    }

    UOverlay *Overlay = Tree.ConstructWidget<UOverlay>();
    Overlay->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    UHorizontalBox *Row = Parent;
    if (Tree.RootWidget == Parent && FirstIndex == 0 && LastIndex == Parent->GetChildrenCount() - 1) {
        Tree.RootWidget = Overlay;
    } else {
        TArray<TPair<UWidget *, UPanelSlot *>, TInlineAllocator<3>> EntryWidgets;
        for (int32 Index = FirstIndex; Index <= LastIndex; ++Index) {
            UWidget *Child = Parent->GetChildAt(Index);
            EntryWidgets.Emplace(Child, Child->Slot.Get());
        }
        for (int32 Index = LastIndex; Index >= FirstIndex; --Index) {
            Parent->RemoveChildAt(Index);
        }
        UHorizontalBoxSlot *PromptSlot = CastChecked<UHorizontalBoxSlot>(
            Parent->InsertChildAt(FirstIndex, Overlay, EntryWidgets[0].Value));
        PromptSlot->SetVerticalAlignment(VAlign_Center);
        if (bSupportsFailure) {
            PromptSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            PromptSlot->SetPadding(FMargin(PromptGap * 0.5f, 0.0f));
        }
        Row = Tree.ConstructWidget<UHorizontalBox>();
        Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        for (const auto &Entry : EntryWidgets) {
            Row->AddChild(Entry.Key, Entry.Value);
        }
    }

    UHorizontalBoxSlot *GlyphSlot = CastChecked<UHorizontalBoxSlot>(Glyph.Slot);
    UHorizontalBoxSlot *LabelSlot = CastChecked<UHorizontalBoxSlot>(Label.Slot);
    GlyphSlot->SetVerticalAlignment(VAlign_Center);
    LabelSlot->SetVerticalAlignment(VAlign_Center);
    if (bSupportsFailure) {
        GlyphSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        GlyphSlot->SetPadding(FMargin(0.0f, 0.0f, GlyphGap, 0.0f));
        LabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        LabelSlot->SetPadding(FMargin(0.0f));
    }

    const FName BarName(*FString::Printf(TEXT("%sHoldProgress"), *Glyph.GetName()));
    UProgressBar *Bar = Tree.ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), BarName);
    Bar->SetBorderPadding(FVector2D::ZeroVector);
    Bar->SetBarFillType(EProgressBarFillType::LeftToRight);
    UOverlaySlot *BarSlot = Overlay->AddChildToOverlay(Bar);
    BarSlot->SetHorizontalAlignment(HAlign_Fill);
    BarSlot->SetVerticalAlignment(VAlign_Fill);

    if (bSupportsFailure) {
        UImage *Flash = Tree.ConstructWidget<UImage>();
        Flash->SetBrush(FSlateRoundedBoxBrush(FLinearColor::White, BackingCornerRadius));
        Flash->SetVisibility(ESlateVisibility::Collapsed);
        UOverlaySlot *FlashSlot = Overlay->AddChildToOverlay(Flash);
        FlashSlot->SetHorizontalAlignment(HAlign_Fill);
        FlashSlot->SetVerticalAlignment(VAlign_Fill);
        FailureFlash = Flash;
    }

    UOverlaySlot *RowSlot = Overlay->AddChildToOverlay(Row);
    RowSlot->SetHorizontalAlignment(HAlign_Fill);
    RowSlot->SetVerticalAlignment(VAlign_Center);
    Glyph.SetProgressMaterial(FSlateNoResource(), NAME_None);

    const FName CaptionName(*FString::Printf(TEXT("%sHoldCaption"), *Glyph.GetName()));
    UTextBlock *HoldCaption = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), CaptionName);
    HoldCaption->SetColorAndOpacity(FSlateColor(MythicInteractionColors::MutedText));
    HoldCaption->SetText(NSLOCTEXT("MythicInput", "HoldIndicator", "HOLD"));
    UHorizontalBoxSlot *CaptionSlot = Row->AddChildToHorizontalBox(HoldCaption);
    CaptionSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    CaptionSlot->SetVerticalAlignment(VAlign_Center);
    CaptionSlot->SetPadding(FMargin(CaptionGap, 0.0f, 0.0f, 0.0f));

    if (bSupportsFailure) {
        UCanvasPanel *Feedback = Tree.ConstructWidget<UCanvasPanel>();
        Feedback->SetVisibility(ESlateVisibility::HitTestInvisible);
        UOverlaySlot *FeedbackSlot = Overlay->AddChildToOverlay(Feedback);
        FeedbackSlot->SetHorizontalAlignment(HAlign_Fill);
        FeedbackSlot->SetVerticalAlignment(VAlign_Fill);
        const FName ReasonName(*FString::Printf(TEXT("%sFailureReason"), *Glyph.GetName()));
        UTextBlock *Reason = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), ReasonName);
        Reason->SetColorAndOpacity(FSlateColor(MythicInteractionColors::Text));
        Reason->SetVisibility(ESlateVisibility::Collapsed);
        UCanvasPanelSlot *ReasonSlot = Feedback->AddChildToCanvas(Reason);
        ReasonSlot->SetAnchors(FAnchors(0.5f, 1.0f));
        ReasonSlot->SetAlignment(FVector2D(0.5f, 0.0f));
        ReasonSlot->SetPosition(FVector2D(0.0f, 8.0f));
        ReasonSlot->SetAutoSize(true);
        FailureText = Reason;
    }

    Body = Overlay;
    Content = Row;
    Caption = HoldCaption;
    ProgressBar = Bar;
    SetLabelFont(Label.GetFont());
    RefreshBackground();
    RefreshVisibility();
}

void FMythicHoldIndicator::SetRequiresHold(const bool bRequired) {
    if (bRequiresHold != bRequired) {
        bRequiresHold = bRequired;
        SetProgress(0.0f);
        RefreshVisibility();
    }
}

void FMythicHoldIndicator::SetProgress(const float Percent, const float FillDurationSeconds) {
    const float Progress = bRequiresHold && FMath::IsFinite(Percent) ? FMath::Clamp(Percent, 0.0f, 1.0f) : 0.0f;
    if (UProgressBar *Bar = ProgressBar.Get()) {
        Bar->SetPercent(Progress);
    }
    if (const UOverlay *Overlay = Body.Get()) {
        if (ULocalPlayer *Player = Overlay->GetOwningLocalPlayer()) {
            if (UMythicHoldAudioSubsystem *Audio = Player->GetSubsystem<UMythicHoldAudioSubsystem>()) {
                Audio->SetProgress(*Overlay, Overlay->IsVisible() ? Progress : 0.0f, FillDurationSeconds);
            }
        }
    }
}

void FMythicHoldIndicator::SetVisible(const bool bVisible) {
    if (UOverlay *Overlay = Body.Get()) {
        Overlay->SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (!bVisible) {
        SetProgress(0.0f);
    }
}

void FMythicHoldIndicator::SetRestingBackgroundVisible(const bool bVisible) {
    if (bRestingBackgroundVisible != bVisible) {
        bRestingBackgroundVisible = bVisible;
        RefreshBackground();
        RefreshVisibility();
    }
}

void FMythicHoldIndicator::SetLabelFont(const FSlateFontInfo &Font) {
    FSlateFontInfo DetailFont = Font;
    DetailFont.OutlineSettings.OutlineSize = 1;
    DetailFont.OutlineSettings.OutlineColor = MythicInteractionColors::Graphite;
    if (UTextBlock *HoldCaption = Caption.Get()) {
        DetailFont.Size = 10.0f;
        HoldCaption->SetFont(DetailFont);
    }
    if (UTextBlock *Reason = FailureText.Get()) {
        DetailFont.Size = 12.0f;
        Reason->SetFont(DetailFont);
    }
}

void FMythicHoldIndicator::SetFailureText(const FText &Reason) {
    if (UTextBlock *ReasonText = FailureText.Get()) {
        ReasonText->SetText(Reason);
    }
}

void FMythicHoldIndicator::SetFailurePresentation(
    const float TextOpacity, const float Rise, const float FlashOpacity, const float Nudge) {
    if (UOverlay *Overlay = Body.Get()) {
        Overlay->SetRenderTranslation(FVector2D(Nudge, 0.0f));
    }
    if (UImage *Flash = FailureFlash.Get()) {
        FLinearColor Tint = FMythicUIStyle::Get().Negative;
        Tint.A *= FlashOpacity * 0.45f;
        Flash->SetColorAndOpacity(Tint);
        Flash->SetVisibility(FlashOpacity > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (UTextBlock *Reason = FailureText.Get()) {
        Reason->SetRenderOpacity(TextOpacity);
        Reason->SetRenderTranslation(FVector2D(0.0f, -Rise));
        Reason->SetVisibility(TextOpacity > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

void FMythicHoldIndicator::RefreshBackground() {
    if (UProgressBar *Bar = ProgressBar.Get()) {
        const FLinearColor Backdrop = bRestingBackgroundVisible ? RestingBackground : FLinearColor::Transparent;
        Bar->SetWidgetStyle(FProgressBarStyle()
            .SetBackgroundImage(FSlateRoundedBoxBrush(Backdrop, BackingCornerRadius))
            .SetFillImage(FSlateRoundedBoxBrush(MythicInteractionColors::HoldFill, BackingCornerRadius))
            .SetEnableFillAnimation(false));
    }
    if (UWidget *Row = Content.Get()) {
        if (UOverlaySlot *RowSlot = Cast<UOverlaySlot>(Row->Slot)) {
            RowSlot->SetPadding(bRestingBackgroundVisible ? PromptPadding : FMargin(0.0f));
        }
    }
}

void FMythicHoldIndicator::RefreshVisibility() {
    if (UTextBlock *HoldCaption = Caption.Get()) {
        HoldCaption->SetVisibility(bRequiresHold ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (UProgressBar *Bar = ProgressBar.Get()) {
        Bar->SetVisibility(bRequiresHold || bRestingBackgroundVisible
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}
