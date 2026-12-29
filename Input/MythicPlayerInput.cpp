#include "Input/MythicPlayerInput.h"
#include "Input/MythicControlsComponent.h"
#include "Engine/GameInstance.h"
#include "LoadingScreenManager.h"
#include "Player/MythicPlayerController.h"

bool UMythicPlayerInput::InputKey(const FInputKeyEventArgs& Params) {
    const auto* PC = Cast<AMythicPlayerController>(GetOuterAPlayerController());
    // The loading overlay deliberately leaves editor input alone. Releases must still reach both input paths.
    if (PC && !bFlushingPressedKeys && Params.Event != IE_Released) {
        const auto* Loading = UGameInstance::GetSubsystem<ULoadingScreenManager>(PC->GetGameInstance());
        if (Loading && Loading->GetLoadingScreenDisplayStatus()) return true;
    }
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
