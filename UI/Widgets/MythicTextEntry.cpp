// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicTextEntry.h"
#include "Components/EditableText.h"
#include "Components/Image.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

void UMythicTextEntry::NativeConstruct() {
    Super::NativeConstruct();
    bPointed = false;
    bEditing = GetOwningPlayer() && HasUserFocusedDescendants(GetOwningPlayer());
    ShowState(false);
}

void UMythicTextEntry::NativeOnAddedToFocusPath(const FFocusEvent &Event) {
    Super::NativeOnAddedToFocusPath(Event);
    bEditing = true;
    ShowState(!bPointed && Event.GetCause() != EFocusCause::SetDirectly);
}

void UMythicTextEntry::NativeOnRemovedFromFocusPath(const FFocusEvent &Event) {
    Super::NativeOnRemovedFromFocusPath(Event);
    bEditing = false;
    ShowState(false);
}

void UMythicTextEntry::NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Event) {
    Super::NativeOnMouseEnter(Geometry, Event);
    bPointed = UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer());
    ShowState(bPointed && !bEditing);
}

void UMythicTextEntry::NativeOnMouseLeave(const FPointerEvent &Event) {
    Super::NativeOnMouseLeave(Event);
    bPointed = false;
    ShowState(false);
}

FReply UMythicTextEntry::NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) {
    // The native editor gets first chance at caret placement. The painted margins are part of its target.
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton) {
        return FReply::Handled().SetUserFocus(Editor->TakeWidget(), EFocusCause::Mouse);
    }
    return Super::NativeOnMouseButtonDown(Geometry, Event);
}

void UMythicTextEntry::ShowState(bool bSound) {
    const auto Paint = ESlateVisibility::HitTestInvisible;
    UMythicUIManagerSubsystem::Transition(Pigment, Paint, {}, bEditing ? .95f : bPointed ? .56f : .21f);
    UMythicUIManagerSubsystem::Transition(Nib, Paint, {}, bEditing ? 1.f : bPointed ? .85f : .64f);
    if (bSound) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
}
