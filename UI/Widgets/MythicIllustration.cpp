// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicIllustration.h"
#include "Engine/Texture2D.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "UI/MythicUIKit.h"

bool UMythicIllustration::Paint(UImage *Image, const FSoftObjectPath &Definition) {
    const auto *Kit = Image && Definition.IsValid() ? UMythicUIKit::Get() : nullptr;
    if (!Kit) return false;
    const auto *Art = Kit->ItemPortraits.Find(TSoftObjectPtr<UItemDefinition>(Definition));
    if (!Art) return false;
    Image->SetBrush(*Art);
    return true;
}

bool UMythicIllustration::SetStat(FGameplayTag Stat) {
    const auto *Kit = Stat.IsValid() ? UMythicUIKit::Get() : nullptr;
    const auto *Mark = Kit ? Kit->StatMarks.Find(Stat) : nullptr;
    if (!Mark || !Mark->GetResourceObject()) return false;
    SetBrush(*Mark);
    return true;
}

void UMythicIllustration::SetItem(const UItemDefinition *Definition) {
    if (Definition && Paint(this, FSoftObjectPath(Definition))) return;
    SetBrush(FSlateBrush());
    if (Definition && !Definition->Icon2d.IsNull()) SetIcon(Definition->Icon2d);
}

bool UMythicIllustration::TryPainting(const FSlateBrush &InBrush, const TSoftObjectPtr<UTexture2D> &Texture) {
    const auto *Kit = Texture.IsNull() ? nullptr : UMythicUIKit::Get();
    const auto *Art = Kit ? Kit->Illustrations.Find(Texture) : nullptr;
    if (!Art) return false;
    FSlateBrush Painted = InBrush;
    Painted.SetResourceObject(Art->GetResourceObject());
    const FBox2f Region = Art->GetUVRegion();
    Painted.SetUVRegion(Region);
    Super::SetBrush(Painted);
    return true;
}

void UMythicIllustration::SetIcon(const TSoftObjectPtr<UTexture2D> &Icon) {
    CancelImageStreaming();
    // A resident painting can be measured immediately, before its source texture has streamed in.
    if (TryPainting(GetBrush(), Icon)) return;
    SetBrushFromTexture(nullptr);
    if (!Icon.IsNull()) SetBrushFromSoftTexture(Icon, false);
}

void UMythicIllustration::SetBrush(const FSlateBrush &InBrush) {
    CancelImageStreaming();
    const auto Texture = TSoftObjectPtr<UTexture2D>(Cast<UTexture2D>(InBrush.GetResourceObject()));
    if (!TryPainting(InBrush, Texture)) Super::SetBrush(InBrush);
}

void UMythicIllustration::SetBrushFromTexture(UTexture2D *Texture, bool bMatchSize) {
    // A recycled cell may have pointed into an atlas on its previous use.
    FSlateBrush Next = GetBrush();
    Next.SetUVRegion(FBox2f(ForceInit));
    Next.SetResourceObject(Texture);
    if (bMatchSize && Texture) Next.SetImageSize(FVector2D(Texture->GetSizeX(), Texture->GetSizeY()));
    SetBrush(Next);
}
