#include "Input/MythicPlayerInput.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"

bool UMythicPlayerInput::InputKey(const FInputKeyEventArgs& Params) {
    const auto* PC = Cast<AMythicPlayerController>(GetOuterAPlayerController());
    // Without Slate mouse capture the second click of a pair arrives as a double click and never as a press.
    const EInputEvent Event = Params.Event == IE_DoubleClick ? IE_Pressed : Params.Event;
    const bool bOwned = !bFlushingPressedKeys && PC && PC->ControlsComponent
        && PC->ControlsComponent->HandleKey(Params.Key, Event);
    const bool bEngine = Super::InputKey(Params);
    return bOwned || bEngine;
}

void UMythicPlayerInput::FlushPressedKeys() {
    // The console and other engine paths flush here directly, without the controller.
    if (auto* PC = Cast<AMythicPlayerController>(GetOuterAPlayerController())) {
        PC->ReleaseHeldGameplayInput();
    }
    TGuardValue<bool> Flushing(bFlushingPressedKeys, true);
    Super::FlushPressedKeys();
}
