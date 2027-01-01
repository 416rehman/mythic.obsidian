// Copyright Stellar Games. All Rights Reserved.

#include "MythicSaveMark.h"
#include "Components/Image.h"
#include "Engine/GameInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"

void UMythicSaveMark::NativeConstruct() {
    Super::NativeConstruct();
    if (auto *System = UGameInstance::GetSubsystem<UMythicSaveGameSubsystem>(GetGameInstance())) {
        Saves = System;
        System->OnSaveGameActionStarted.AddUniqueDynamic(this, &ThisClass::Began);
        System->OnSaveGameActionFinished.AddUniqueDynamic(this, &ThisClass::Finished);
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::Refresh);
        Settings->OnAccessibilityChanged.AddUObject(this, &ThisClass::Refresh);
    }
    FMythicUIStyle::Describe(*Nib, NSLOCTEXT("Mythic", "AccessingSave", "Updating saved progress"));
    Refresh();
}

void UMythicSaveMark::NativeDestruct() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.RemoveAll(this);
        Settings->OnAccessibilityChanged.RemoveAll(this);
    }
    if (auto *System = Saves.Get()) {
        System->OnSaveGameActionStarted.RemoveDynamic(this, &ThisClass::Began);
        System->OnSaveGameActionFinished.RemoveDynamic(this, &ThisClass::Finished);
    }
    Saves.Reset();
    SetVisibility(ESlateVisibility::Collapsed);
    SetRenderOpacity(0.f);
    Super::NativeDestruct();
}

void UMythicSaveMark::Began(const FString &) {
    // A world read announces itself just before entering the queue.
    Present(true);
}

void UMythicSaveMark::Finished(const FString &, bool) {
    Refresh();
}

void UMythicSaveMark::Refresh() {
    // Failed validation can finish without starting. Read the queues instead of counting notifications.
    const auto *System = Saves.Get();
    Present(System && System->HasVisibleSaveActivity());
}

void UMythicSaveMark::Present(bool bBusy) {
    const auto *Settings = UMythicUserSettings::Get();
    const float Opacity = Settings ? Settings->GetHUDOpacity() : 1.f;
    if (!bBusy || Opacity <= 0.f) {
        UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed);
        return;
    }
    const auto &Style = FMythicUIStyle::Get();
    if (auto *Material = Nib->GetDynamicMaterial()) {
        if (!IsVisible()) {
            const float Start = static_cast<float>(FPlatformTime::Seconds() - GStartTime) + Style.RevealSeconds;
            Material->SetScalarParameterValue(Style.ButtonActivationParameter, Start);
        }
        Material->SetScalarParameterValue(Style.ClothMotionParameter, Settings && Settings->GetReducedInterfaceMotion());
    }
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible, {}, Opacity, Style.RevealSeconds);
}
