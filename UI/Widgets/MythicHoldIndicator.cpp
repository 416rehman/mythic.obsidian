#include "UI/Widgets/MythicHoldIndicator.h"

#include "Blueprint/WidgetTree.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "CommonActionWidget.h"
#include "CommonInputSettings.h"
#include "ICommonInputModule.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInteractionColors.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

void FMythicActionRim::BindNavigation(UCommonActionWidget &Choose, UCommonActionWidget &Back) {
    const auto &Input = ICommonInputModule::GetSettings();
    Attach(Choose);
    Attach(Back);
    Choose.SetEnhancedInputAction(Input.GetEnhancedInputClickAction());
    Back.SetEnhancedInputAction(Input.GetEnhancedInputBackAction());
}

void FMythicActionRim::Attach(UCommonActionWidget &Glyph) {
    const auto &Style = FMythicUIStyle::Get();
    if (const auto *Kit = UMythicUIKit::Get()) {
        const FSlateBrush Brush = Kit->MakeBrush(Style.ActionRim, EMythicUIState::Normal, FVector2D(Style.ActionRimSize));
        Glyph.SetProgressMaterial(Brush, Style.HoldProgressParameter);
        // CommonUI collapses progress for taps. The same material carries the quiet key ground and any live sweep.
        Glyph.SetIconRimBrush(Glyph.ProgressMaterialBrush);
        Glyph.ProgressMaterialBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
    }
}

void FMythicActionRim::SetGesture(UCommonActionWidget &Glyph, const bool bSustained) {
    if (auto *Material = Cast<UMaterialInstanceDynamic>(Glyph.ProgressMaterialBrush.GetResourceObject())) {
        Material->SetScalarParameterValue(FMythicUIStyle::Get().HoldTrackParameter, bSustained ? 1.f : 0.f);
    }
#if WITH_ACCESSIBILITY
    if (const auto Widget = Glyph.GetCachedWidget()) {
        const FText Gesture = bSustained ? NSLOCTEXT("MythicInput", "SustainedPress", "Press and keep down")
                                         : NSLOCTEXT("MythicInput", "SinglePress", "Press once");
        Widget->SetAccessibleBehavior(EAccessibleBehavior::Custom, Gesture);
        Widget->SetAccessibleBehavior(EAccessibleBehavior::Custom, Gesture, EAccessibleType::Summary);
    }
#endif
}

void FMythicHoldWord::Show(UTextBlock &Widget, const FText &Verb, bool bCanCancel) {
    const bool bSame = LastVerb.EqualTo(Verb);
    if (bSame && bCancelling == bCanCancel) return;
    LastVerb = Verb;
    bCancelling = bCanCancel;
    const FText Next = bCanCancel
        ? FText::Format(NSLOCTEXT("Mythic", "CancelActiveAction", "Cancel  ·  {0}"), Verb) : Verb;
    if (!bSame || !Widget.IsVisible()) {
        UMythicUIManagerSubsystem::CancelTransition(&Widget);
        Widget.SetText(Next);
        Widget.SetRenderOpacity(1.f);
        return;
    }
    UMythicUIManagerSubsystem::Transition(&Widget, ESlateVisibility::HitTestInvisible,
        FSimpleDelegate::CreateWeakLambda(&Widget, [&Widget, Next] {
            Widget.SetText(Next);
            UMythicUIManagerSubsystem::Transition(&Widget, ESlateVisibility::HitTestInvisible);
        }), 0.f);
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
            PromptSlot->SetPadding(FMargin(FMythicUIStyle::Get().SpaceXS, 0.0f));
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
        GlyphSlot->SetPadding(FMargin(0.0f, 0.0f, FMythicUIStyle::Get().SpaceXS, 0.0f));
        LabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        LabelSlot->SetPadding(FMargin(0.0f));
    }

    UOverlaySlot *RowSlot = Overlay->AddChildToOverlay(Row);
    RowSlot->SetHorizontalAlignment(HAlign_Fill);
    RowSlot->SetVerticalAlignment(VAlign_Center);
    FMythicActionRim::Attach(Glyph);

    if (bSupportsFailure) {
        const FName ReasonName(*FString::Printf(TEXT("%sFailureReason"), *Glyph.GetName()));
        UTextBlock *Reason = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), ReasonName);
        Reason->SetColorAndOpacity(FSlateColor(MythicInteractionColors::Text));
        Reason->SetVisibility(ESlateVisibility::Collapsed);
        Reason->SetAutoWrapText(true);
        Reason->SetJustification(ETextJustify::Center);
        Reason->SetShadowOffset(Label.GetShadowOffset());
        Reason->SetShadowColorAndOpacity(Label.GetShadowColorAndOpacity());
        UOverlaySlot *ReasonSlot = Overlay->AddChildToOverlay(Reason);
        ReasonSlot->SetHorizontalAlignment(HAlign_Fill);
        ReasonSlot->SetVerticalAlignment(VAlign_Center);
        FailureText = Reason;
    }

    Body = Overlay;
    Content = Row;
    Symbol = &Glyph;
    Verb = &Label;
    SetLabelFont(Label.GetFont());
    SetPromptPadding(true);
}

void FMythicHoldIndicator::SetRequiresHold(const bool bRequired) {
    if (bRequiresHold != bRequired) {
        bRequiresHold = bRequired;
        SetProgress(0.0f);
    }
    if (auto *Glyph = Symbol.Get()) FMythicActionRim::SetGesture(*Glyph, bRequired);
}

void FMythicHoldIndicator::SetProgress(const float Percent, const float FillDurationSeconds) {
    const float Progress = bRequiresHold && FMath::IsFinite(Percent) ? FMath::Clamp(Percent, 0.0f, 1.0f) : 0.0f;
    if (auto *Glyph = Symbol.Get(); Glyph && Body.IsValid()) {
        FMythicActionRim::Fill(*Glyph, *Body.Get(), Progress, FillDurationSeconds);
    }
}

void FMythicActionRim::Fill(UCommonActionWidget &Glyph, const UWidget &Source, float Progress, float Seconds) {
    Glyph.OnActionProgress(Progress);
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(Source.GetOwningLocalPlayer())) {
        Audio->SetProgress(Source, Source.IsVisible() ? Progress : 0.f, Seconds);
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

void FMythicHoldIndicator::SetPromptPadding(const bool bVisible) {
    if (UWidget *Row = Content.Get()) {
        if (auto *Slot = Cast<UOverlaySlot>(Row->Slot)) {
            const auto &Style = FMythicUIStyle::Get();
            Slot->SetPadding(bVisible ? FMargin(Style.SpaceS, Style.SpaceXS) : FMargin(0.f));
        }
    }
}

void FMythicHoldIndicator::SetLabelFont(const FSlateFontInfo &Font) {
    if (UTextBlock *Reason = FailureText.Get()) Reason->SetFont(Font);
}

void FMythicHoldIndicator::SetFailureText(const FText &Reason) {
    if (UTextBlock *ReasonText = FailureText.Get()) {
        ReasonText->SetText(Reason);
    }
}

void FMythicHoldIndicator::SetFailurePresentation(
    const float TextOpacity, const float Rise, const float FlashOpacity, const float Nudge) {
    const auto *Preferences = UMythicUserSettings::Get();
    const bool bStill = Preferences && Preferences->GetReducedInterfaceMotion();
    if (UOverlay *Overlay = Body.Get()) {
        Overlay->SetRenderTranslation(FVector2D(bStill ? 0.f : Nudge, 0.f));
    }
    if (UTextBlock *Label = Verb.Get()) {
        const auto &Style = FMythicUIStyle::Get();
        Label->SetShadowColorAndOpacity(FMath::Lerp(MythicInteractionColors::Graphite, Style.Negative,
            bStill || (Preferences && Preferences->GetQuietFlashes()) ? 0.f : FMath::Clamp(FlashOpacity, 0.f, 1.f)));
    }
    if (UTextBlock *Reason = FailureText.Get()) {
        const bool bExplain = TextOpacity > 0.f && !Reason->GetText().IsEmpty();
        if (UWidget *Row = Content.Get()) {
            // Keep the row in layout so a refusal never pushes the second action away from the pointer.
            Row->SetRenderOpacity(bExplain ? 0.f : 1.f);
        }
        Reason->SetRenderOpacity(bStill ? 1.f : TextOpacity);
        Reason->SetRenderTranslation(FVector2D(0.f, bStill ? 0.f : -Rise));
        Reason->SetVisibility(bExplain ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}
