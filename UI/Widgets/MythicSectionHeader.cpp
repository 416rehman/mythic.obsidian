// Copyright Stellar Games. All Rights Reserved.

#include "MythicSectionHeader.h"

#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Engine/Texture2D.h"

void UMythicSectionHeader::SetHeader(const FText &InLabel, const FText &InTrailing, UTexture2D *InIcon) {
    LabelText = InLabel;
    TrailingText = InTrailing;
    IconTexture = InIcon;
    bHasCustomEmblem = false;
    Apply();
}

void UMythicSectionHeader::NativePreConstruct() {
    Super::NativePreConstruct();
    Apply();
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
}
