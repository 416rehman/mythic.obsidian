#pragma once

#include "CoreMinimal.h"
#include "EnhancedPlayerInput.h"
#include "MythicPlayerInput.generated.h"

/**
 * Every key reaches the player through here, from the viewport and from the engine's input injection alike,
 * so the controls component owns physical presses before Enhanced Input sees them.
 */
UCLASS()
class MYTHIC_API UMythicPlayerInput : public UEnhancedPlayerInput {
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    virtual void FlushPressedKeys() override;
private:
    /** A flush cancels held gameplay owners itself, so its synthetic releases must not reach them again. */
    bool bFlushingPressedKeys = false;
};
