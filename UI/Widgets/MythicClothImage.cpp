// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicClothImage.h"

#include "Player/MythicLocalPlayer.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"

void UMythicClothImage::SynchronizeProperties() {
    Super::SynchronizeProperties();
    if (IsDesignTime()) return;
    if (!Preferences.IsValid()) {
        Preferences = UMythicUserSettings::Get();
        if (Preferences.IsValid()) {
            Preferences->OnInterfaceChanged.AddUObject(this, &ThisClass::ApplyMotionPreference);
        }
    }
    ApplyMotionPreference();
    if (IsVisible()) Reveal();
}

void UMythicClothImage::ReleaseSlateResources(bool bReleaseChildren) {
    if (Preferences.IsValid()) Preferences->OnInterfaceChanged.RemoveAll(this);
    StopWind();
    Preferences.Reset();
    Super::ReleaseSlateResources(bReleaseChildren);
}

void UMythicClothImage::ApplyMotionPreference() {
    if (UMaterialInstanceDynamic *Cloth = GetDynamicMaterial()) {
        const bool bStill = Preferences.IsValid() && Preferences->GetReducedInterfaceMotion();
        const auto &Style = FMythicUIStyle::Get();
        Cloth->SetScalarParameterValue(Style.ClothMotionParameter, bStill ? 1.f : 0.f);
        if (bUsesFocusDye && !Style.FocusDyes.IsEmpty()) {
            const int32 Index = Preferences.IsValid() ? Preferences->GetFocusColour() : 0;
            const FLinearColor &Dye = Style.FocusDyes[Style.FocusDyes.IsValidIndex(Index) ? Index : 0];
            Cloth->SetVectorParameterValue(Style.ClothDyeParameter, Dye);
        }
    }
}

void UMythicClothImage::SetVisibility(ESlateVisibility InVisibility) {
    const bool bWasVisible = IsVisible();
    Super::SetVisibility(InVisibility);
    if (!IsVisible()) StopWind();
    else if (!bWasVisible) Reveal();
}

void UMythicClothImage::StopWind() {
    if (auto *Cloth = WindBrush.Get()) {
        if (auto *Viewer = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Viewer->ReleaseWind(*Cloth);
    }
    WindBrush.Reset();
}

void UMythicClothImage::Reveal() {
    if (IsDesignTime()) return;
    if (UMaterialInstanceDynamic *Cloth = GetDynamicMaterial()) {
        const auto &Style = FMythicUIStyle::Get();
        if (WindBrush.Get() != Cloth && IsVisible()) {
            StopWind();
            if (auto *Viewer = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
                Viewer->WatchWind(*Cloth);
                WindBrush = Cloth;
            }
        }
        // Slate's real time starts at GStartTime, including in a paused world and on the title.
        Cloth->SetScalarParameterValue(Style.ClothFocusParameter, float(FPlatformTime::Seconds() - GStartTime));
        Cloth->SetScalarParameterValue(Style.ClothPressParameter, 0.f);
    }
}

void UMythicClothImage::SetPressed(bool bPressed) {
    if (UMaterialInstanceDynamic *Cloth = GetDynamicMaterial()) {
        Cloth->SetScalarParameterValue(FMythicUIStyle::Get().ClothPressParameter, bPressed ? 1.f : 0.f);
    }
}
