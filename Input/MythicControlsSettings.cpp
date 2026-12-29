#include "MythicControlsSettings.h"

#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"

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
