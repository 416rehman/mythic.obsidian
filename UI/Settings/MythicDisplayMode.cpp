// Copyright Stellar Games. All Rights Reserved.

#include "UI/Settings/MythicDisplayMode.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/App.h"
#include "UnrealClient.h"

const FName FMythicDisplayMode::WindowMode(TEXT("WindowMode"));
const FName FMythicDisplayMode::Resolution(TEXT("DisplayResolution"));

FMythicDisplayMode FMythicDisplayMode::Read(const UWorld *World) {
    const auto *Client = World ? World->GetGameViewport() : nullptr;
    if (Client && Client->Viewport) {
        return {Client->Viewport->GetSizeXY(), Client->Viewport->GetWindowMode()};
    }
    return {};
}

bool FMythicDisplayMode::CanChange(const UWorld *World) {
    // A PIE viewport shares the editor's desktop. Only the running game owns the display.
    return FApp::IsGame() && !FPlatformProperties::HasFixedResolution() && World
        && World->WorldType == EWorldType::Game && Read(World).IsUsable();
}

TArray<FIntPoint> FMythicDisplayMode::Resolutions(FIntPoint Desktop, FIntPoint Current, TArray<FIntPoint> Available) {
    Available.Add(Current);
    Available.RemoveAll([Desktop](FIntPoint Size) {
        return Size.X <= 0 || Size.Y <= 0 || Size == Desktop;
    });
    Available.Sort([](FIntPoint A, FIntPoint B) {
        return A.X == B.X ? A.Y > B.Y : A.X > B.X;
    });
    // Keep the desktop as the authored default, with one entry per size regardless of refresh rate.
    TArray<FIntPoint> Sizes;
    if (Desktop.X > 0 && Desktop.Y > 0) Sizes.Add(Desktop);
    for (FIntPoint Size : Available) {
        if (Sizes.IsEmpty() || Size != Sizes.Last()) Sizes.Add(Size);
    }
    return Sizes;
}

FText FMythicDisplayMode::Dimensions(FIntPoint Size) {
    const auto *Digits = &FNumberFormattingOptions::DefaultNoGrouping();
    return FText::Format(NSLOCTEXT("MythicSettings", "DisplayDimensions", "{0} × {1}"),
                         FText::AsNumber(Size.X, Digits), FText::AsNumber(Size.Y, Digits));
}

void FMythicDisplayMode::Request() const {
    // A failed preview must leave the last confirmed window intact.
    if (IsUsable()) UGameUserSettings::RequestResolutionChange(Size.X, Size.Y, Mode, false);
}
