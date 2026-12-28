// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InputModifiers.h"
#include "MythicLookInputModifier.generated.h"

/** Apply look preferences once to the Enhanced Input action shared by the camera rigs. */
UCLASS(meta = (DisplayName = "Mythic Look Settings"))
class MYTHIC_API UMythicLookInputModifier : public UInputModifier {
    GENERATED_BODY()

public:
    /** Each raw stick axis is normalized. Reject a cursor warp before deadzone or sensitivity can amplify it. */
    static bool IsPhysicalLook(const FVector2D &Value, bool bGamepad) {
        return !Value.ContainsNaN() && (!bGamepad || Value.GetAbsMax() <= 1.);
    }

protected:
    virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput *PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;
};
