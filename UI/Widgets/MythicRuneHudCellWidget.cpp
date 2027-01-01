// Copyright Stellar Games. All Rights Reserved.

#include "MythicRuneHudCellWidget.h"

#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/AssetManager.h"
#include "Engine/Texture2D.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"

namespace {
const FName RuneCell_Progress(TEXT("Progress"));
}

void UMythicRuneHudCellWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Clear();
}

void UMythicRuneHudCellWidget::NativeDestruct() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    Clear();
    Super::NativeDestruct();
}

void UMythicRuneHudCellWidget::Reveal() {
    if (bPresented) return;
    bPresented = true;
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible);
}

void UMythicRuneHudCellWidget::Retire() {
    if (!bPresented) return;
    bPresented = false;
    SetTicking(false);
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::Clear));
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

void UMythicRuneHudCellWidget::SetArtwork(const TSoftObjectPtr<UTexture2D> &Texture, const FLinearColor &Tint) {
    if (Icon) {
        if (ShownIcon != Texture) {
            if (PendingIcon) PendingIcon->CancelHandle();
            PendingIcon.Reset();
            ShownIcon = Texture;
            // Never show a previous rune or an empty white brush while the replacement is streaming.
            if (Texture.IsValid()) {
                ShowIcon();
            } else {
                UMythicUIManagerSubsystem::CancelTransition(Icon);
                Icon->SetVisibility(ESlateVisibility::Collapsed);
                if (Icon->GetBrush().GetResourceObject()) Icon->SetBrushFromTexture(nullptr);
                if (!Texture.IsNull()) {
                    PendingIcon = UAssetManager::GetStreamableManager().RequestAsyncLoad(Texture.ToSoftObjectPath(),
                        FStreamableDelegate::CreateUObject(this, &ThisClass::ShowIcon));
                }
            }
        }
        if (Icon->GetColorAndOpacity() != Tint) {
            Icon->SetColorAndOpacity(Tint);
        }
    }
}

void UMythicRuneHudCellWidget::ShowIcon() {
    PendingIcon.Reset();
    if (UTexture2D *Texture = ShownIcon.Get()) {
        Icon->SetBrushFromTexture(Texture);
        UMythicUIManagerSubsystem::Transition(Icon, ESlateVisibility::HitTestInvisible);
    }
}

void UMythicRuneHudCellWidget::SetStatus(const FMythicStatusBadgeEntry &Entry) {
#if WITH_ACCESSIBILITY
    if (!bPresented || bActiveStatus != Entry.bActive || !LastCondition.IdenticalTo(Entry.DisplayName)) {
        LastCondition = Entry.DisplayName;
        bActiveStatus = Entry.bActive;
        FMythicUIStyle::Describe(*this, Entry.bActive ? Entry.DisplayName :
            FText::Format(NSLOCTEXT("Mythic", "StatusBuilding", "{0} building up"), Entry.DisplayName));
    }
#endif
    Reveal();
    const bool bBuilding = !Entry.bActive && Entry.BuildupFraction > 0.f;
    SetArtwork(Entry.Icon, Entry.bActive ? ActiveTint : CooldownTint);
    ShowMeter(bBuilding, Entry.BuildupFraction);
}

void UMythicRuneHudCellWidget::SetEntry(const FMythicRuneBadgeEntry &Entry, double Now) {
    Reveal();
    SetArtwork(Entry.Icon, TintFor(Entry.State));
    UpdateWindow(Entry, Now);
#if WITH_ACCESSIBILITY
    const FText State = Entry.State == EMythicRuneHudState::Cooldown ? NSLOCTEXT("Mythic", "RuneCooling", "On cooldown")
        : Entry.State == EMythicRuneHudState::Active ? NSLOCTEXT("Mythic", "RuneWorking", "Active")
                                                     : NSLOCTEXT("Mythic", "RuneReady", "Ready");
    FMythicUIStyle::Describe(*this, Entry.Stacks > 0
        ? FText::Format(NSLOCTEXT("Mythic", "ReadRuneCount", "{0}. {1}. Stacks {2}"), Entry.Name, State, FText::AsNumber(Entry.Stacks))
        : FText::Format(NSLOCTEXT("Mythic", "ReadRune", "{0}. {1}"), Entry.Name, State));
#endif
    if (Stacks && ShownStacks != Entry.Stacks) {
        ShownStacks = Entry.Stacks;
        if (Entry.Stacks > 0) {
            Stacks->SetText(FText::AsNumber(Entry.Stacks));
            UMythicUIManagerSubsystem::Transition(Stacks, ESlateVisibility::HitTestInvisible);
        }
        else {
            UMythicUIManagerSubsystem::Transition(Stacks, ESlateVisibility::Collapsed);
        }
    }
}

void UMythicRuneHudCellWidget::UpdateWindow(const FMythicRuneBadgeEntry &Entry, double Now) {
    const bool bRunning = Entry.bTimed && Now < Entry.EndTimeSeconds;
    ShowMeter(bRunning, Entry.ProgressAt(Now));
}

void UMythicRuneHudCellWidget::ShowMeter(bool bRunning, float Progress) {
    if (!Radial) return;
    if (bHasRing != bRunning) {
        bHasRing = bRunning;
        UMythicUIManagerSubsystem::Transition(Radial,
            bHasRing ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    SetTicking(bRunning);
    if (!bRunning || Progress == ShownProgress) return;
    if (!RadialMaterial) RadialMaterial = Radial->GetDynamicMaterial();
    if (RadialMaterial) {
        ShownProgress = Progress;
        RadialMaterial->SetScalarParameterValue(RuneCell_Progress, FMath::Clamp(Progress, 0.0f, 1.0f));
    }
}

void UMythicRuneHudCellWidget::Clear() {
    if (PendingIcon) PendingIcon->CancelHandle();
    PendingIcon.Reset();
    bPresented = false;
    SetVisibility(ESlateVisibility::Collapsed);
    if (Icon && Icon->GetBrush().GetResourceObject()) Icon->SetBrushFromTexture(nullptr);
    ShownIcon.Reset();
    ShownProgress = -1.f;
    ShownStacks = INDEX_NONE;
    bHasRing = false;
    SetTicking(false);
    for (UWidget *Child : {static_cast<UWidget *>(Icon.Get()), static_cast<UWidget *>(Radial.Get()), static_cast<UWidget *>(Stacks.Get())}) {
        if (Child) {
            UMythicUIManagerSubsystem::CancelTransition(Child);
            Child->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicRuneHudCellWidget::SetTicking(bool bTicking) {
    const bool bNeedsSweep = bTicking && bHasRing;
    if (bSweeping == bNeedsSweep) return;
    bSweeping = bNeedsSweep;
    if (Radial) Radial->ForceVolatile(bSweeping);
}
