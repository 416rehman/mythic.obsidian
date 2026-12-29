#include "MythicControlsSettings.h"

#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"

UMythicControlsSettings::UMythicControlsSettings() {
    const auto Add = [this](EMythicControl Control, const TCHAR* Label, FKey Keyboard, FKey Gamepad = EKeys::Invalid, bool bLayer = false) {
        FMythicControlBinding Binding;
        Binding.Control = Control;
        Binding.Label = FText::FromString(Label);
        Binding.Keyboard = Keyboard;
        Binding.Gamepad = Gamepad;
        Binding.bGamepadAbilityLayer = bLayer;
        Bindings.Add(Binding);
    };
    Add(EMythicControl::MoveForward,TEXT("Move forward"),EKeys::W);
    Add(EMythicControl::MoveBackward,TEXT("Move backward"),EKeys::S);
    Add(EMythicControl::MoveLeft,TEXT("Move left"),EKeys::A);
    Add(EMythicControl::MoveRight,TEXT("Move right"),EKeys::D);
    Add(EMythicControl::Primary,TEXT("Weapon primary"),EKeys::LeftMouseButton,EKeys::Gamepad_RightTrigger);
    Add(EMythicControl::Secondary,TEXT("Weapon secondary"),EKeys::RightMouseButton,EKeys::Gamepad_LeftTrigger);
    Add(EMythicControl::Jump,TEXT("Jump / mantle"),EKeys::SpaceBar,EKeys::Gamepad_FaceButton_Bottom);
    Add(EMythicControl::Dash,TEXT("Dash"),EKeys::LeftShift,EKeys::Gamepad_FaceButton_Right);
    Add(EMythicControl::Crouch,TEXT("Crouch / sneak"),EKeys::X,EKeys::Gamepad_DPad_Left);
    Add(EMythicControl::Interact,TEXT("Interact"),EKeys::F,EKeys::Gamepad_FaceButton_Left);
    Add(EMythicControl::SkillQ,TEXT("Ability slot 1"),EKeys::Q,EKeys::Gamepad_RightTrigger,true);
    Add(EMythicControl::SkillE,TEXT("Ability slot 2"),EKeys::E,EKeys::Gamepad_RightShoulder,true);
    Add(EMythicControl::SkillR,TEXT("Ability slot 3"),EKeys::R,EKeys::Gamepad_FaceButton_Left,true);
    Add(EMythicControl::SkillT,TEXT("Ability slot 4"),EKeys::T,EKeys::Gamepad_FaceButton_Top,true);
    Add(EMythicControl::AbilityLayer,TEXT("Ability modifier"),EKeys::Invalid,EKeys::Gamepad_LeftShoulder);
    Add(EMythicControl::Heal,TEXT("Heal / select healing item"),EKeys::Z,EKeys::Gamepad_DPad_Up);
    Add(EMythicControl::LockTarget,TEXT("Target lock"),EKeys::LeftControl,EKeys::Gamepad_RightThumbstick);
    Add(EMythicControl::Ping,TEXT("Ping / communication wheel"),EKeys::G,EKeys::Gamepad_DPad_Right);
    Add(EMythicControl::Whistle,TEXT("Call mount"),EKeys::H,EKeys::Gamepad_DPad_Down);
    Add(EMythicControl::Inspect,TEXT("Inspect"),EKeys::LeftAlt,EKeys::Gamepad_FaceButton_Top);
    Add(EMythicControl::CameraMode,TEXT("Camera perspective"),EKeys::C,EKeys::Gamepad_LeftThumbstick,true);
    Add(EMythicControl::ShowHUD,TEXT("Show HUD details"),EKeys::B,EKeys::Gamepad_RightShoulder);
    Add(EMythicControl::WorldMap,TEXT("Map"),EKeys::M);
    Add(EMythicControl::Journal,TEXT("Journal"),EKeys::J);
    Add(EMythicControl::CharacterMenu,TEXT("Character / inventory"),EKeys::Tab,EKeys::Gamepad_Special_Left);
    Add(EMythicControl::SystemMenu,TEXT("System menu"),EKeys::Escape,EKeys::Gamepad_Special_Right);
}

const FMythicControlBinding* UMythicControlsSettings::Find(EMythicControl Control) const {
    if (!IsAvailable(Control)) return nullptr;
    return Bindings.FindByPredicate([Control](const auto& Binding) { return Binding.Control == Control; });
}

bool UMythicControlsSettings::CanAssign(EMythicControl Control, bool bGamepad) const {
    const auto *Binding = Find(Control);
    return Binding && (bGamepad ? Binding->Gamepad : Binding->Keyboard).IsValid();
}

FKey UMythicControlsSettings::GetStickDirection(EMythicControl Control, const FString &ProfileId) const {
    const auto *Context = MovementContext.Get();
    if (!Context) return EKeys::Invalid;
    for (const auto &Axis : MovementAxes) {
        if (Control != Axis.Positive && Control != Axis.Negative) continue;
        const auto *Action = Axis.Action.Get();
        if (!Action) continue;
        for (const auto &Mapping : Context->GetMappingsForProfile(ProfileId)) {
            if (Mapping.Action != Action || !Mapping.Key.IsGamepadKey()) continue;
            bool bPositive = Control == Axis.Positive;
            for (const UInputModifier *Modifier : Mapping.Modifiers) {
                if (const auto *Negate = Cast<UInputModifierNegate>(Modifier); Negate && Negate->bX) bPositive = !bPositive;
            }
            const auto &Key = Mapping.Key;
            if (Key == EKeys::Gamepad_LeftY) return bPositive ? EKeys::Gamepad_LeftStick_Up : EKeys::Gamepad_LeftStick_Down;
            if (Key == EKeys::Gamepad_LeftX) return bPositive ? EKeys::Gamepad_LeftStick_Right : EKeys::Gamepad_LeftStick_Left;
            if (Key == EKeys::Gamepad_RightY) return bPositive ? EKeys::Gamepad_RightStick_Up : EKeys::Gamepad_RightStick_Down;
            if (Key == EKeys::Gamepad_RightX) return bPositive ? EKeys::Gamepad_RightStick_Right : EKeys::Gamepad_RightStick_Left;
        }
    }
    return EKeys::Invalid;
}

FName UMythicControlsSettings::MappingName(EMythicControl Control, bool bGamepad) {
    const FString Identity = StaticEnum<EMythicControl>()->GetNameStringByValue(static_cast<int64>(Control));
    return FName(*FString::Printf(TEXT("Mythic.Controls.%s.%s"),*Identity,bGamepad ? TEXT("Gamepad") : TEXT("Keyboard")));
}

void UMythicControlsSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    if (!MovementContext.IsNull()) OutPaths.Add(MovementContext.ToSoftObjectPath());
    if (!AbilityCameraDefinition.IsNull()) {
        OutPaths.Add(AbilityCameraDefinition.ToSoftObjectPath());
    }
}
