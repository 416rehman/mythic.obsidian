#include "UI/Controls/MythicUIActionRouter.h"

#include "CommonInputSubsystem.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "CommonLocalPlayer.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "EnhancedInputSubsystems.h"
#include "Input/CommonAnalogCursor.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "ICommonInputModule.h"
#include "NativeGameplayTags.h"
#include "PrimaryGameLayout.h"
#include "UI/MythicActivatableWidget.h"

namespace {
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MythicBackModalLayer, "UI.Layer.Modal");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MythicBackMenuLayer, "UI.Layer.Menu");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_MythicBackGameMenuLayer, "UI.Layer.GameMenu");


class FMythicAnalogCursor final : public FCommonAnalogCursor {
public:
    explicit FMythicAnalogCursor(const UCommonUIActionRouterBase& Router)
        : FCommonAnalogCursor(Router) {}

    // Layout changes generate synthetic mouse moves. Only physical input runs the preprocessor.
    virtual bool HandleMouseMoveEvent(FSlateApplication& Slate, const FPointerEvent& Event) override {
        if (int32(Event.GetUserIndex()) == GetOwnerUserIndex() && !Event.IsTouchEvent() && !Event.GetCursorDelta().IsNearlyZero()) {
            MouseFrame = GFrameCounter;
        }
        return FCommonAnalogCursor::HandleMouseMoveEvent(Slate, Event);
    }

    bool HasPointerMove() const {
        // The first move off a gamepad can reach us before Common Input has changed devices.
        return MouseFrame == GFrameCounter
            && ActionRouter.GetInputSubsystem().GetCurrentInputType() == ECommonInputType::MouseAndKeyboard;
    }

    virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override {
        if (int32(Event.GetUserIndex()) == GetOwnerUserIndex()) MouseFrame = MAX_uint64;
        const auto KeepAlive = AsShared();
        if (bDeinitializing) return false;
        if (IsAccept(Event) && !Event.IsRepeat() && FCommonAnalogCursor::IsRelevantInput(Event)) {
            // A new non-repeat edge retires an earlier edge whose physical up was lost.
            const uint64 BeforeRelease = NextSerial;
            if (MousePress.IsSet()) ReleaseSyntheticMouse(Slate, Event, MousePress->Serial);
            if (bDeinitializing || NextSerial != BeforeRelease) return true;
            Presses.RemoveAll([&](const FPress& P) { return SamePress(P.Event, Event); });
            Presses.Add(FPress{Event, ActionRouter.GetActiveInputMode() != ECommonInputMode::Game, ++NextSerial});
        }
        return FCommonAnalogCursor::HandleKeyDownEvent(Slate, Event);
    }

    virtual bool HandleMouseButtonUpEvent(FSlateApplication& Slate, const FPointerEvent& Event) override {
        if (!Event.IsTouchEvent()) ObserveRelease(Event.GetUserIndex(), Event.GetEffectingButton());
        return FCommonAnalogCursor::HandleMouseButtonUpEvent(Slate, Event);
    }

    virtual bool HandleKeyUpEvent(FSlateApplication& Slate, const FKeyEvent& Event) override {
        ObserveRelease(Event.GetUserIndex(), Event.GetKey());
        const auto KeepAlive = AsShared();
        const FPress* Press = Presses.FindByPredicate([&](const FPress& P) { return SamePress(P.Event, Event); });
        const uint64 Serial = Press ? Press->Serial : 0;
        // Base clears its private virtual-pointer state and runs configured UI bindings.
        // Our policy below prevents base from emitting an up. A canceled UI hold may
        // legitimately create the down inside this call; the same owned release pairs it.
        const bool bHandled = FCommonAnalogCursor::HandleKeyUpEvent(Slate, Event);
        const bool bReleased = Serial != 0 && ReleaseSyntheticMouse(Slate, Event, Serial);
        Presses.RemoveAll([&](const FPress& P) { return P.Serial == Serial; });
        return bHandled || bReleased;
    }

    virtual void Deinitialize() override {
        bDeinitializing = true;
        Presses.Reset();
        if (MousePress.IsSet() && FSlateApplication::IsInitialized()) {
            const FKeyEvent Event = MousePress->Event;
            ReleaseSyntheticMouse(FSlateApplication::Get(), Event, MousePress->Serial);
        }
        MousePress.Reset();
        FCommonAnalogCursor::Deinitialize();
    }

    virtual bool ShouldVirtualAcceptSimulateMouseButton(
        const FKeyEvent& Event, EInputEvent InputEvent) const override {
        if (bDeinitializing || !IsAccept(Event)) return false;
        // This cursor alone retires a synthetic mouse lease after the base up handler.
        if (InputEvent == IE_Released || Event.IsRepeat()) return false;
        const FPress* Press = Presses.FindByPredicate([&](const FPress& P) { return SamePress(P.Event, Event); });
        if (!Press || !Press->bMenuOrigin || MousePress.IsSet()
            || !FCommonAnalogCursor::IsRelevantInput(Event)
            || !FCommonAnalogCursor::ShouldVirtualAcceptSimulateMouseButton(Event, InputEvent)) return false;
        const auto User = FSlateApplication::Get().GetUser(Event);
        if (!User) return false;
        // Admission immediately precedes the engine's offscreen or FAnalogCursor
        // down dispatch. Neither handled=false nor the global mouse set proves absence.
        MousePress.Emplace(FMousePress{Press->Event, User, Press->Serial});
        return true;
    }

protected:
    virtual bool IsRelevantInput(const FKeyEvent& Event) const override {
        return (ForcedRelease.IsSet() && SamePress(ForcedRelease.GetValue(), Event))
            || FCommonAnalogCursor::IsRelevantInput(Event);
    }

private:
    void ObserveRelease(uint32 User, FKey Key) const {
        if (bDeinitializing || ForcedRelease.IsSet() || int32(User) != GetOwnerUserIndex()
            || ActionRouter.CanProcessNormalGameInput()
            || (Key.IsMouseButton() && ActionRouter.GetInputSubsystem().GetIsGamepadSimulatedClick())
            || !IsGameViewportInFocusPathWithoutCapture()) return;

        // A menu can keep the real up from PlayerInput after the controller has cancelled its holds.
        // A live hold still belongs to the wheel, gameplay or the accepting widget.
        const auto *Local = ActionRouter.GetLocalPlayer();
        const auto *PC = Local ? Cast<AMythicPlayerController>(Local->GetPlayerController(Local->GetWorld())) : nullptr;
        if (PC && PC->ControlsComponent) PC->ControlsComponent->ReleaseCancelledKey(Key);
    }

    struct FPress {
        FKeyEvent Event;
        bool bMenuOrigin;
        uint64 Serial;
    };
    struct FMousePress {
        FKeyEvent Event;
        TWeakPtr<FSlateUser> User;
        uint64 Serial;
    };
    static bool IsAccept(const FKeyEvent& Event) {
        return Event.GetKey() == EKeys::Virtual_Gamepad_Accept.GetVirtualKey();
    }
    static bool SamePress(const FKeyEvent& A, const FKeyEvent& B) {
        return A.GetKey() == B.GetKey() && A.GetUserIndex() == B.GetUserIndex()
            && A.GetInputDeviceId() == B.GetInputDeviceId();
    }
    bool ReleaseSyntheticMouse(FSlateApplication& Slate, const FKeyEvent& Event, uint64 Serial) {
        if (!MousePress.IsSet() || MousePress->Serial != Serial || !SamePress(MousePress->Event, Event)) return false;
        const FMousePress Owned = MousePress.GetValue();
        MousePress.Reset(); // Retire before any synchronous UI callback can reenter.
        if (!Owned.User.IsValid() || Slate.GetUser(Owned.Event) != Owned.User.Pin()) return false;
        TGuardValue<TOptional<FKeyEvent>> ReleaseGuard(ForcedRelease, TOptional<FKeyEvent>(Owned.Event));
        // FAnalogCursor reproduces the engine's exact user/pointer/modifier fields.
        // Its ProcessMouseButtonUpEvent clears Slate's button state even if UI consumes it.
        // The scoped exact-event relevance override permits this after menu/focus changes.
        FAnalogCursor::HandleKeyUpEvent(Slate, Owned.Event);
        return true;
    }

    TArray<FPress> Presses;
    mutable TOptional<FMousePress> MousePress;
    TOptional<FKeyEvent> ForcedRelease;
    bool bDeinitializing = false;
    uint64 MouseFrame = MAX_uint64;
    uint64 NextSerial = 0;
};
}

bool UMythicUIActionRouter::IsPointerMoving(ULocalPlayer *Local) {
    const auto *Router = Local ? Local->GetSubsystem<UMythicUIActionRouter>() : nullptr;
    if (!Router) return false;
    const auto Cursor = StaticCastSharedPtr<FMythicAnalogCursor>(Router->GetCommonAnalogCursor());
    return Cursor && Cursor->HasPointerMove();
}

void UMythicUIActionRouter::SetCollection(UMythicCollectionBar *Bar) {
    Collection = Bar;
}

ERouteUIInputResult UMythicUIActionRouter::ProcessInput(FKey Key, EInputEvent InputEvent) const {
    // Text goes to Slate first. A query containing R, F or a rebound key cannot touch the bag.
    if (const auto *Bar = Collection.Get(); Bar && Bar->IsSearching() && !Key.IsGamepadKey()
        && !Key.IsMouseButton() && !IsBackKey(Key)) return ERouteUIInputResult::BlockGameInput;
    const ERouteUIInputResult Result = Super::ProcessInput(Key, InputEvent);
    if (Result == ERouteUIInputResult::Handled || (InputEvent != IE_Pressed && InputEvent != IE_Repeat)) {
        return Result;
    }

    if (!IsBackKey(Key)) {
        return Result;
    }
    UCommonActivatableWidget *Menu = FindActiveMenu();
    if (!Menu) {
        return Result;
    }

    if (InputEvent == IE_Pressed) {
        if (UMythicActivatableWidget *MythicMenu = Cast<UMythicActivatableWidget>(Menu)) {
            MythicMenu->RequestBack();
        } else {
            Menu->DeactivateWidget();
        }
    }
    return ERouteUIInputResult::Handled;
}

bool UMythicUIActionRouter::IsBackKey(const FKey &Key) const {
    const UInputAction *BackAction = ICommonInputModule::GetSettings().GetEnhancedInputBackAction();
    const ULocalPlayer *LocalPlayer = GetLocalPlayer();
    const UEnhancedInputLocalPlayerSubsystem *EnhancedInput = LocalPlayer
        ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    return BackAction && EnhancedInput && EnhancedInput->QueryKeysMappedToAction(BackAction).Contains(Key);
}

UCommonActivatableWidget *UMythicUIActionRouter::FindActiveMenu() const {
    if (UCommonActivatableWidget *Leaf = GetLeafmostActivatableWidget(); Leaf && Leaf->IsActivated() && Leaf->IsModal()) {
        return Leaf;
    }

    UCommonLocalPlayer *LocalPlayer = Cast<UCommonLocalPlayer>(GetLocalPlayer());
    UPrimaryGameLayout *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(LocalPlayer);
    if (!Layout || Layout->IsDormant()) {
        return nullptr;
    }

    const FGameplayTag MenuLayers[] = {TAG_MythicBackModalLayer, TAG_MythicBackMenuLayer, TAG_MythicBackGameMenuLayer};
    for (const FGameplayTag &Tag : MenuLayers) {
        const UCommonActivatableWidgetContainerBase *Layer = Layout->GetLayerWidget(Tag);
        UCommonActivatableWidget *Menu = Layer && Layer->IsVisible() ? Layer->GetActiveWidget() : nullptr;
        if (Menu && Menu->IsActivated() && Menu->IsVisible()) {
            return IsWidgetInActiveRoot(Menu) ? Menu : nullptr;
        }
    }
    return nullptr;
}

TSharedRef<FCommonAnalogCursor> UMythicUIActionRouter::MakeAnalogCursor() const {
    return FCommonAnalogCursor::CreateAnalogCursor<FMythicAnalogCursor>(*this);
}
