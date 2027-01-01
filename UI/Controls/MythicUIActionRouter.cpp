#include "UI/Controls/MythicUIActionRouter.h"

#include "CommonInputSubsystem.h"
#if WITH_EDITOR
#include "Async/Async.h"
#include "Engine/GameViewportClient.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#endif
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
#include "UI/MythicTags_UI.h"
#include "PrimaryGameLayout.h"
#include "UI/MythicActivatableWidget.h"

namespace {
class FMythicAnalogCursor final : public FCommonAnalogCursor {
public:
    explicit FMythicAnalogCursor(const UCommonUIActionRouterBase& Router)
        : FCommonAnalogCursor(Router) {}

    // Raw movement can arrive even when the pointer is at a screen edge.
    virtual bool HandleMouseMoveEvent(FSlateApplication& Slate, const FPointerEvent& Event) override {
        if (int32(Event.GetUserIndex()) == GetOwnerUserIndex() && !Event.IsTouchEvent() && !Event.GetCursorDelta().IsNearlyZero()) {
            ParkedPointer.Reset();
            MouseFrame = GFrameCounter;
        }
        return FCommonAnalogCursor::HandleMouseMoveEvent(Slate, Event);
    }

    bool HasPointerMove() const {
        if (ActionRouter.GetInputSubsystem().GetCurrentInputType() != ECommonInputType::MouseAndKeyboard) return false;
        if (MouseFrame == GFrameCounter) return true;

        // A layout pass can reach a new OS point before its move message. Switching back
        // from the pad also creates a delta, from the virtual cursor to the resting mouse.
        const auto &Slate = FSlateApplication::Get();
        if (Slate.GetCursorUser()->GetUserIndex() != GetOwnerUserIndex() || !Slate.IsUsingPlatformCursorForCursorUser()) return false;
        const FVector2f Current = UE::Slate::CastToVector2f(Slate.GetCursorPos());
        return Current != UE::Slate::CastToVector2f(Slate.GetLastCursorPos()) && (!ParkedPointer || *ParkedPointer != Current);
    }

    virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override {
        if (int32(Event.GetUserIndex()) == GetOwnerUserIndex()) {
            MouseFrame = MAX_uint64;
            if (const auto Platform = Slate.GetPlatformCursor()) {
                ParkedPointer = UE::Slate::CastToVector2f(Platform->GetPosition());
            }
        }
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
    TOptional<FVector2f> ParkedPointer;
    uint64 MouseFrame = MAX_uint64;
    uint64 NextSerial = 0;
};
}

void UMythicUIActionRouter::Initialize(FSubsystemCollectionBase &Subsystems) {
    Super::Initialize(Subsystems);
    if (FSlateApplication::IsInitialized()) {
        // The base router unbinds all of its focus listeners on deinitialization.
        FSlateApplication::Get().OnFocusChanging().AddUObject(this, &ThisClass::OnPlayerFocus);
    }
}

void UMythicUIActionRouter::OnPlayerFocus(const FFocusEvent &Event, const FWeakWidgetPath &,
                                         const TSharedPtr<SWidget> &Previous, const FWidgetPath &Path,
                                         const TSharedPtr<SWidget> &Target) {
    auto *Local = GetLocalPlayer();
    if (!Target || !Local) return;
    const auto User = Local->GetSlateUser();
    if (!User || Event.GetUser() != static_cast<uint32>(User->GetUserIndex())) return;

    // A device change can ask UMG to focus the already focused row. Slate declines,
    // so UMG schedules a retry that would undo this same press's navigation.
    if (Previous && (Event.GetCause() == EFocusCause::Navigation || Event.GetCause() == EFocusCause::Mouse)) {
        FReply &Pending = Local->GetSlateOperations();
        if (Pending.GetUserFocusRecepient() == Previous) Pending.CancelFocusRequest();
    }

#if WITH_EDITOR
    if (!Local->ViewportClient || !GetWorld() || GetWorld()->WorldType != EWorldType::PIE) return;
    if (Target != Local->ViewportClient->GetGameViewportWidget()
        && (Path.Widgets.Num() != 1 || Target != Local->ViewportClient->GetWindow())) return;
    // The new path is still provisional. Let a click into an actual control win.
    AsyncTask(ENamedThreads::GameThread, [Weak = TWeakObjectPtr<UMythicUIActionRouter>(this)] {
        if (auto *Router = Weak.Get()) Router->RestoreViewportInput();
    });
#endif
}

#if WITH_EDITOR
void UMythicUIActionRouter::RestoreViewportInput() {
    if (!FSlateApplication::IsInitialized() || FSlateApplication::Get().GetActiveModalWindow()) return;
    const auto *Local = GetLocalPlayer();
    if (!Local || !Local->ViewportClient) return;
    const auto User = Local->GetSlateUser();
    const auto Viewport = Local->ViewportClient->GetGameViewportWidget();
    if (!User || !Viewport) return;
    if (User->GetFocusedWidget() != Viewport) {
        // A floating PIE window wraps its viewport in a single play-command host.
        // Never take focus from an editor window with a docked viewport.
        const auto Window = Local->ViewportClient->GetWindow();
        if (Window && User->GetFocusedWidget() == Window && Viewport->GetParentWidget() == Window->GetContent()) {
            FSlateApplication::Get().SetUserFocus(User->GetUserIndex(), Viewport, EFocusCause::WindowActivate);
        }
        return;
    }

    // CommonUI skips the leaf configuration while another PIE window has focus during travel.
    auto *Leaf = GetLeafmostActivatableWidget();
    if (!Leaf || !Leaf->IsActivated() || !Leaf->IsVisible()) return;
    if (const auto Config = Leaf->GetDesiredInputConfig()) SetActiveUIInputConfig(*Config, Leaf);
    if (GetActiveInputMode() == ECommonInputMode::Menu) Leaf->RequestRefreshFocus();
}
#endif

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

    const FGameplayTag MenuLayers[] = {UI_LAYER_MODAL, UI_LAYER_MENU, UI_LAYER_GAME_MENU};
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
