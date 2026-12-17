#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicControlsSettings.h"

namespace MythicTestControls {
inline void SendKey(APlayerController& PC, EMythicControl Control, bool bPressed) {
    const auto* Controls = PC.FindComponentByClass<UMythicControlsComponent>();
    if (!Controls) return;
    const FKey Key = Controls->GetEffectiveKey(Control, false);
    PC.ConsoleCommand(FString::Printf(TEXT("Input.%skey %s"), bPressed ? TEXT("+") : TEXT("-"), *Key.ToString()));
}

inline void SetForward(APlayerController& PC, bool& bHeld, bool bMove) {
    if (bHeld == bMove) return;
    SendKey(PC, EMythicControl::MoveForward, bMove);
    bHeld = bMove;
}

inline void AimAt(APlayerController& PC, const FVector& From, const FVector& Target) {
    auto Aim = (Target - From).Rotation();
    Aim.Pitch = (Target - PC.PlayerCameraManager->GetCameraLocation()).Rotation().Pitch;
    PC.ClientSetRotation(Aim, true);
}
}
#endif
