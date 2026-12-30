// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "InputCoreTypes.h"

struct FMythicInputStep {
    int32 Delta = 0;
    bool bAccept = false;

    bool IsHandled() const { return Delta != 0 || bAccept; }

    static FMythicInputStep FromKey(const FKey &Key) {
        if (Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_LeftStick_Left) return {-1, false};
        if (Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right) return {1, false};
        return {0, Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom};
    }
};
