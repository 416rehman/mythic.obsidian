
#include "MythicActivatableWidget.h"
#include "InputAction.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"

#include "CommonUITypes.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "Mythic.h"
#include "CommonActivatableWidgetSwitcher.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Editor/WidgetCompilerLog.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "Mythic"

// Common UI asks again before delivering the first key from a different device.
UWidget *UMythicActivatableWidget::EntryOrList(UListView *List) {
    if (List && List->GetSelectedItem()) {
        if (auto *Entry = List->GetEntryWidgetFromItem(List->GetSelectedItem())) return Entry;
    }
    return List;
}

void UMythicActivatableWidget::NativeConstruct() {
    Super::NativeConstruct();

    if (IsActivated() && Cast<UCommonActivatableWidgetSwitcher>(GetParent())) {
        RequestRefreshFocus();
    }
}

void UMythicActivatableWidget::NativeOnAddedToFocusPath(const FFocusEvent &InFocusEvent) {
    Super::NativeOnAddedToFocusPath(InFocusEvent);
    if (UWidget *Ring = GetWidgetFromName(TEXT("FocusRing"))) {
        UMythicUIManagerSubsystem::Transition(Ring, ESlateVisibility::HitTestInvisible);
    }
}

void UMythicActivatableWidget::NativeOnRemovedFromFocusPath(const FFocusEvent &InFocusEvent) {
    Super::NativeOnRemovedFromFocusPath(InFocusEvent);
    if (UWidget *Ring = GetWidgetFromName(TEXT("FocusRing"))) {
        UMythicUIManagerSubsystem::Transition(Ring, ESlateVisibility::Collapsed);
    }
}

void UMythicActivatableWidget::NativeDestruct() {
    MenuDismissBinding.Unregister();
    MenuDismissBinding = FUIActionBindingHandle();
    for (FUIActionBindingHandle Handle : BindingHandles) {
        if (Handle.IsValid()) {
            Handle.Unregister();
        }
    }
    BindingHandles.Empty();

    Super::NativeDestruct();
}

void UMythicActivatableWidget::RequestBack() {
    if (!NativeOnHandleBackAction()) {
        DeactivateWidget();
    }
}

void UMythicActivatableWidget::ConfigureMenuDismissAction() {
    if (MenuDismissBinding.IsValid()) {
        return;
    }
    const AMythicPlayerController *PC = GetOwningPlayer<AMythicPlayerController>();
    const UInputAction *Action = PC && PC->ControlsComponent
        ? PC->ControlsComponent->GetInputAction(EMythicControl::CharacterMenu) : nullptr;
    if (Action) {
        FBindUIActionArgs Args(Action, false, FSimpleDelegate::CreateWeakLambda(this, [this]() {
            if (IsActivated()) {
                NativeOnHandleBackAction();
            }
        }));
        Args.InputMode = ECommonInputMode::Menu;
        MenuDismissBinding = RegisterUIActionBinding(Args);
    }
}

FReply UMythicActivatableWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry,const FKeyEvent& Event) {
    ULocalPlayer *LocalPlayer = GetOwningLocalPlayer();
    const auto User = LocalPlayer ? LocalPlayer->GetSlateUser() : nullptr;
    const AMythicPlayerController *PC = GetOwningPlayer<AMythicPlayerController>();
    if (IsActivated() && MenuDismissBinding.IsValid() && User && Event.GetUserIndex() == User->GetUserIndex()
        && PC && PC->ControlsComponent && PC->ControlsComponent->IsControlKey(Event.GetKey(), EMythicControl::CharacterMenu)) {
        if (auto* Router = LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>(); Router && Router->IsWidgetInActiveRoot(this)
            && Router->GatherActiveBindings().Contains(MenuDismissBinding)) {
            const auto Direction = FSlateApplication::Get().GetNavigationDirectionFromKey(Event);
            if (Direction == EUINavigation::Next || Direction == EUINavigation::Previous) {
                return FReply::Handled().SetNavigation(Direction, ENavigationGenesis::Keyboard);
            }
            if (Event.IsRepeat() || Router->ProcessInput(Event.GetKey(), IE_Pressed) == ERouteUIInputResult::Handled) {
                return FReply::Handled();
            }
        }
    }
    return Super::NativeOnPreviewKeyDown(Geometry,Event);
}

void UMythicActivatableWidget::RegisterInputActionBinding(UInputAction *InputAction, EInputEvent InputType,
                                                          const FInputActionExecutedDelegate &Callback,
                                                          bool ShowInActionBar,
                                                          FInputActionBindingHandle &BindingHandle) {
    if (!InputAction) {
        UE_LOG(Myth, Warning, TEXT("RegisterInputActionBinding called with no input action"));
        return;
    }
    FBindUIActionArgs Args(InputAction, ShowInActionBar, FSimpleDelegate::CreateLambda(
                               [Callback]() { Callback.ExecuteIfBound(); }));
    Args.KeyEvent = InputType;
    BindingHandle.Handle = RegisterUIActionBinding(Args);
    BindingHandles.Add(BindingHandle.Handle);
}

void UMythicActivatableWidget::UnregisterInputBinding(FInputActionBindingHandle BindingHandle) {
    if (BindingHandle.Handle.IsValid()) {
        BindingHandle.Handle.Unregister();
        BindingHandles.Remove(BindingHandle.Handle);
    }
}

void UMythicActivatableWidget::UnregisterAllBindings() {
    for (FUIActionBindingHandle Handle : BindingHandles) {
        Handle.Unregister();
    }
    BindingHandles.Empty();
}

TOptional<FUIInputConfig> UMythicActivatableWidget::GetDesiredInputConfig() const {
    switch (InputConfig) {
    case EMythicWidgetInputMode::GameAndMenu:
        return FUIInputConfig(ECommonInputMode::All, GameMouseCaptureMode);
    case EMythicWidgetInputMode::Game:
        return FUIInputConfig(ECommonInputMode::Game, GameMouseCaptureMode);
    case EMythicWidgetInputMode::Menu:
        return FUIInputConfig(ECommonInputMode::Menu, EMouseCaptureMode::NoCapture);
    case EMythicWidgetInputMode::Default:
    default:
        return TOptional<FUIInputConfig>();
    }
}

#if WITH_EDITOR

void UMythicActivatableWidget::ValidateCompiledWidgetTree(const UWidgetTree &BlueprintWidgetTree, class IWidgetCompilerLog &CompileLog) const {
    Super::ValidateCompiledWidgetTree(BlueprintWidgetTree, CompileLog);

    if (!GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicActivatableWidget, BP_GetDesiredFocusTarget))) {
        if (GetParentNativeClass(GetClass()) == UMythicActivatableWidget::StaticClass()) {
            CompileLog.Warning(LOCTEXT("ValidateGetDesiredFocusTarget_Warning",
                                       "GetDesiredFocusTarget wasn't implemented, you're going to have trouble using gamepads on this screen."));
        }
        else {
            CompileLog.Note(LOCTEXT("ValidateGetDesiredFocusTarget_Note",
                                    "GetDesiredFocusTarget wasn't implemented, you're going to have trouble using gamepads on this screen.  If it was implemented in the native base class you can ignore this message."));
        }
    }
}

#endif

#undef LOCTEXT_NAMESPACE

void UMythicReadingPage::ScrollReading(float Amount) {
    Transcript->SetScrollOffset(FMath::Clamp(Transcript->GetScrollOffset() + Amount, 0.f, Transcript->GetScrollOffsetOfEnd()));
}

FReply UMythicReadingPage::NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) {
    const auto &Style = FMythicUIStyle::Get();
    if (Event.GetKey() == EKeys::Gamepad_RightY && FMath::Abs(Event.GetAnalogValue()) > Style.DetailStickThreshold) {
        ScrollReading(-Event.GetAnalogValue() * Style.DetailScrollSpeed * FSlateApplication::Get().GetDeltaTime());
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

FReply UMythicReadingPage::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    const FKey Key = Event.GetKey();
    // List views consume these keys before a parent can handle a bubbling key event.
    if ((Key == EKeys::PageUp || Key == EKeys::PageDown) && Transcript->IsVisible() && Transcript->GetScrollOffsetOfEnd() > 0.f) {
        const float Page = Transcript->GetCachedGeometry().GetLocalSize().Y;
        ScrollReading(Key == EKeys::PageUp ? -Page : Page);
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}
