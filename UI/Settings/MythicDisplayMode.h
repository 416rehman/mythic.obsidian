// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericWindow.h"

class UWorld;

/** The actual game viewport can differ from the last saved settings after a manual resize. */
struct MYTHIC_API FMythicDisplayMode {
    static const FName WindowMode;
    static const FName Resolution;

    FIntPoint Size = FIntPoint::ZeroValue;
    EWindowMode::Type Mode = EWindowMode::Windowed;

    static FMythicDisplayMode Read(const UWorld *World);
    static bool CanChange(const UWorld *World);
    static TArray<FIntPoint> Resolutions(FIntPoint Desktop, FIntPoint Current, TArray<FIntPoint> Available);
    static FText Dimensions(FIntPoint Size);
    bool IsUsable() const { return Size.X > 0 && Size.Y > 0; }
    bool operator==(const FMythicDisplayMode &) const = default;
    void Request() const;
};
