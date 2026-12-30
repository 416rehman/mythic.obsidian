// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicMenuFrame.h"

#include "Blueprint/UserWidget.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBoxSlot.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UnrealClient.h"

void UMythicMenuFrame::SynchronizeProperties() {
    Super::SynchronizeProperties();
    if (IsDesignTime()) return;
    if (!ResizeHandle.IsValid()) {
        ResizeHandle = FViewport::ViewportResizedEvent.AddUObject(this, &ThisClass::OnViewportResized);
    }
    if (auto *Settings = UMythicUserSettings::Get(); Settings && !PreferencesHandle.IsValid()) {
        PreferencesHandle = Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::FitLocalPlayer);
    }
    if (bExtendBackdrop) {
        // The parent overlay registers its slot only after the child finishes synchronization.
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::FitLocalPlayer));
    } else {
        FitLocalPlayer();
    }
}

void UMythicMenuFrame::ReleaseSlateResources(bool bReleaseChildren) {
    FViewport::ViewportResizedEvent.Remove(ResizeHandle);
    ResizeHandle.Reset();
    if (auto *Settings = UMythicUserSettings::Get()) Settings->OnInterfaceChanged.Remove(PreferencesHandle);
    PreferencesHandle.Reset();
    Super::ReleaseSlateResources(bReleaseChildren);
}

void UMythicMenuFrame::OnViewportResized(FViewport *Viewport, uint32) {
    const auto *World = GetWorld();
    const auto *Client = World ? World->GetGameViewport() : nullptr;
    if (Client && Client->Viewport == Viewport) FitLocalPlayer();
}

double UMythicMenuFrame::MeasureWidth(const ULocalPlayer *Player, FVector2D *LocalExtent) {
    const auto *Client = Player ? Player->ViewportClient.Get() : nullptr;
    if (!Client || !Client->Viewport) return 0.;
    const auto Pixels = Client->Viewport->GetSizeXY();
    const double Width = Pixels.X * Player->Size.X;
    const double Height = Pixels.Y * Player->Size.Y;
    if (Width <= 0. || Height <= 0.) return 0.;
    // DPI is based on the full viewport, even in a shared view.
    const float Scale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Pixels);
    if (Scale <= 0.f) return 0.;
    if (LocalExtent) *LocalExtent = FVector2D(Width, Height) / Scale;
    return Width * FMythicUIStyle::ReadingFraction(Width / Height, FMythicUIStyle::SafeFraction()) / Scale;
}

void UMythicMenuFrame::FitLocalPlayer() {
    if (!ResizeHandle.IsValid()) return;
    const auto *Screen = GetTypedOuter<UUserWidget>();
    FVector2D Extent;
    const double ReadingWidth = MeasureWidth(Screen ? Screen->GetOwningLocalPlayer() : nullptr, &Extent);
    if (ReadingWidth <= 0.) return;
    const FVector2D Inset = Extent * ((1. - FMythicUIStyle::SafeFraction()) * .5);
    if (!bExtendBackdrop) {
        if (!bFullWidth) SetWidthOverride(ReadingWidth);
        if (auto *Content = GetContent()) {
            CastChecked<USizeBoxSlot>(Content->Slot)->SetPadding(FMargin(bFullWidth ? Inset.X : 0., Inset.Y));
        }
    } else if (auto *Overlay = Cast<UOverlaySlot>(Slot)) {
        // Keep the shade at the screen edge when the player moves the controls inward.
        const float Edge = (ReadingWidth - Extent.X) * .5;
        Overlay->SetPadding(FMargin(Edge, -Inset.Y, bAnchorLeft ? 0.f : Edge, -Inset.Y));
    }
}
