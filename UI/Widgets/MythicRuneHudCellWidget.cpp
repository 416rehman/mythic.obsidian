// Copyright Stellar Games. All Rights Reserved.

#include "MythicRuneHudCellWidget.h"

#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace {
const FName RuneCell_Progress(TEXT("Progress"));
}

void UMythicRuneHudCellWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    for (UWidget *Child : {static_cast<UWidget *>(Icon.Get()), static_cast<UWidget *>(Radial.Get()), static_cast<UWidget *>(Stacks.Get())}) {
        if (Child) {
            Child->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

const FLinearColor &UMythicRuneHudCellWidget::TintFor(EMythicRuneHudState State) const {
    switch (State) {
    case EMythicRuneHudState::Cooldown:
        return CooldownTint;
    case EMythicRuneHudState::Active:
        return ActiveTint;
    default:
        return ReadyTint;
    }
}

void UMythicRuneHudCellWidget::SetArtwork(const TSoftObjectPtr<UTexture2D> &Texture, const FLinearColor &Tint, bool bShowRing) {
    if (Icon) {
        const FSoftObjectPath IconPath = Texture.ToSoftObjectPath();
        if (IconPath != ShownIcon) {
            ShownIcon = IconPath;
            // An empty brush paints a white quad.
            if (IconPath.IsNull()) {
                Icon->SetVisibility(ESlateVisibility::Collapsed);
            }
            else {
                Icon->SetBrushFromSoftTexture(Texture, false);
                Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
            }
        }
        if (Icon->GetColorAndOpacity() != Tint) {
            Icon->SetColorAndOpacity(Tint);
        }
    }
    if (Radial && bHasRing != bShowRing) {
        bHasRing = bShowRing;
        Radial->SetVisibility(bHasRing ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

void UMythicRuneHudCellWidget::SetStatus(const FMythicStatusBadgeEntry &Entry) {
    SetArtwork(Entry.Icon, Entry.bActive ? ActiveTint : CooldownTint, true);
    SetProgress(Entry.bActive ? 1.f : Entry.BuildupFraction);
}

void UMythicRuneHudCellWidget::SetEntry(const FMythicRuneBadgeEntry &Entry) {
    SetArtwork(Entry.Icon, TintFor(Entry.State), Entry.EndTimeSeconds > 0.0);
    if (Stacks && ShownStacks != Entry.Stacks) {
        ShownStacks = Entry.Stacks;
        if (Entry.Stacks > 0) {
            Stacks->SetText(FText::AsNumber(Entry.Stacks));
            Stacks->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        else {
            Stacks->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicRuneHudCellWidget::SetProgress(float Progress) {
    if (!bHasRing || Progress == ShownProgress) {
        return;
    }
    if (!RadialMaterial && Radial) {
        RadialMaterial = Radial->GetDynamicMaterial();
    }
    if (RadialMaterial) {
        ShownProgress = Progress;
        RadialMaterial->SetScalarParameterValue(RuneCell_Progress, FMath::Clamp(Progress, 0.0f, 1.0f));
    }
}

void UMythicRuneHudCellWidget::Clear() {
    ShownIcon.Reset();
    ShownProgress = -1.f;
    ShownStacks = INDEX_NONE;
    bHasRing = false;
    SetTicking(false);
    for (UWidget *Child : {static_cast<UWidget *>(Icon.Get()), static_cast<UWidget *>(Radial.Get()), static_cast<UWidget *>(Stacks.Get())}) {
        if (Child) {
            Child->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicRuneHudCellWidget::SetTicking(bool bTicking) {
    if (Radial) {
        Radial->ForceVolatile(bTicking && bHasRing);
    }
}
