// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicMenuFrame.h"

#include "Blueprint/UserWidget.h"
#include "Components/OverlaySlot.h"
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

void UMythicMenuFrame::FitLocalPlayer() {
    if (!ResizeHandle.IsValid()) return;
    const auto *Screen = GetTypedOuter<UUserWidget>();
    const auto *Player = Screen ? Screen->GetOwningLocalPlayer() : nullptr;
    const auto *Client = Player ? Player->ViewportClient.Get() : nullptr;
    if (!Client || !Client->Viewport) return;
    const auto Pixels = Client->Viewport->GetSizeXY();
    const double Width = Pixels.X * Player->Size.X;
    const double Height = Pixels.Y * Player->Size.Y;
    if (Width <= 0 || Height <= 0) return;
    // Slate scales the full viewport before local-player subdivision.
    const float Scale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Pixels);
    if (Scale <= 0.f) return;
    const double ReadingWidth = Width * FMythicUIStyle::ReadingFraction(Width / Height);
    if (!bExtendBackdrop) {
        SetWidthOverride(ReadingWidth / Scale);
    } else if (auto *Overlay = Cast<UOverlaySlot>(Slot)) {
        const float Edge = (ReadingWidth - Width) / (2. * Scale);
        Overlay->SetPadding(FMargin(Edge, 0.f, bAnchorLeft ? 0.f : Edge, 0.f));
    }
}
