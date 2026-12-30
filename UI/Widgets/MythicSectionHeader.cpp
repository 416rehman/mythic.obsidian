// Copyright Stellar Games. All Rights Reserved.

#include "MythicSectionHeader.h"

#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Engine/Texture2D.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIManagerSubsystem.h"

void UMythicSectionHeader::SetHeader(const FText &InLabel, const FText &InTrailing, UTexture2D *InIcon) {
    LabelText = InLabel;
    TrailingText = InTrailing;
    IconTexture = InIcon;
    bHasCustomEmblem = false;
    Apply();
}

void UMythicSectionHeader::SetCollapsible(bool bInCollapsible) {
    bCollapsible = bInCollapsible;
    SetIsFocusable(bCollapsible);
    Apply();
}

void UMythicSectionHeader::SetCollapsed(bool bInCollapsed) {
    bCollapsed = bInCollapsed;
    Apply();
}

void UMythicSectionHeader::NativePreConstruct() {
    Super::NativePreConstruct();
    Apply();
}

FReply UMythicSectionHeader::NativeOnMouseButtonDown(const FGeometry &InGeometry, const FPointerEvent &InMouseEvent) {
    if (bCollapsible && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton) {
        OnToggled.Broadcast(this);
        return FReply::Handled();
    }
    return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

void UMythicSectionHeader::NativeOnMouseEnter(const FGeometry &InGeometry, const FPointerEvent &InMouseEvent) {
    Super::NativeOnMouseEnter(InGeometry, InMouseEvent);
    bPointerOver = true;
    ApplyHoverBacking();
}

void UMythicSectionHeader::NativeOnMouseLeave(const FPointerEvent &InMouseEvent) {
    Super::NativeOnMouseLeave(InMouseEvent);
    bPointerOver = false;
    ApplyHoverBacking();
}

void UMythicSectionHeader::NativeOnAddedToFocusPath(const FFocusEvent &Event) {
    Super::NativeOnAddedToFocusPath(Event);
    bInFocusPath = true;
    ApplyHoverBacking();
}

void UMythicSectionHeader::NativeOnRemovedFromFocusPath(const FFocusEvent &Event) {
    Super::NativeOnRemovedFromFocusPath(Event);
    bInFocusPath = false;
    ApplyHoverBacking();
}

void UMythicSectionHeader::SetEmblem(const FSlateBrush *Brush) {
    if (!Img_Emblem) return;
    // The image keeps the entire brush, including its atlas region, through a Slate rebuild.
    bHasCustomEmblem = Brush && Brush->GetResourceObject();
    if (bHasCustomEmblem) Img_Emblem->SetBrush(*Brush);
    ApplyEmblem();
}

void UMythicSectionHeader::ApplyEmblem() {
    if (!Img_Emblem) return;
    if (!bHasCustomEmblem && IconTexture) Img_Emblem->SetBrushFromTexture(IconTexture, false);
    Img_Emblem->SetVisibility(bHasCustomEmblem || IconTexture ? ESlateVisibility::HitTestInvisible
                                                            : ESlateVisibility::Collapsed);
}

void UMythicSectionHeader::ApplyHoverBacking() {
    if (!Img_HoverBacking) {
        return;
    }
    UMythicUIManagerSubsystem::Transition(Img_HoverBacking,
        bCollapsible && (bPointerOver || bInFocusPath) ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicSectionHeader::Apply() {
    if (Txt_Label) {
        Txt_Label->SetText(LabelText);
    }

    ApplyEmblem();

    if (Txt_Trailing) {
        Txt_Trailing->SetText(TrailingText);
        Txt_Trailing->SetVisibility(TrailingText.IsEmpty() ? ESlateVisibility::Collapsed
                                                           : ESlateVisibility::HitTestInvisible);
    }

    if (Img_Chevron) {
        Img_Chevron->SetRenderTransformAngle(bCollapsed ? 0.f : 90.f);
        Img_Chevron->SetVisibility(bCollapsible ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }

    if (Img_HoverBacking) {
        if (const UMythicUIKit *Kit = UMythicUIKit::Get()) {
            Img_HoverBacking->SetBrush(Kit->MakeBrush(TEXT("Focus.Row"), EMythicUIState::Normal,
                                                      FVector2D(360.0, 36.0)));
        }
        ApplyHoverBacking();
    }
}
