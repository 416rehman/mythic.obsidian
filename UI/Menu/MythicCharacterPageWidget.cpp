// Copyright Stellar Games. All Rights Reserved.

#include "MythicCharacterPageWidget.h"
#include "MythicLoadoutPage.h"
#include "MythicMenuShell.h"
#include "MythicRuneSocketWidget.h"

#include "UI/MythicUIManagerSubsystem.h"
#include "Components/HorizontalBox.h"
#include "UI/MythicUIKit.h"
#include "UI/Menu/MythicAppearanceWidget.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "Components/RichTextBlock.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Mythic/Mythic.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "CommonButtonBase.h"
#include "CommonInputSubsystem.h"
#include "Components/VerticalBox.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "TimerManager.h"
#include "Misc/App.h"
#include "CommonActivatableWidget.h"
#include "CommonTextBlock.h"
#include "INotifyFieldValueChanged.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TileView.h"
#include "Components/TreeView.h"
#include "Components/PanelWidget.h"
#include "Components/VerticalBoxSlot.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Engine/GameViewportClient.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Engine/LocalPlayer.h"
#include "MVVMSubsystem.h"
#include "View/MVVMView.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "UObject/UObjectIterator.h"
#include "UI/MythicHUDLayout.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

namespace {
bool CanDropOrMarkJunk(const UItemSlotVM *SlotVM, const UMythicInventoryComponent *Inventory) {
    const UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    const UItemDefinition *Definition = Item ? Item->GetItemDefinition() : nullptr;
    return Inventory && Definition && !SlotVM->GetIsEquipped()
        && !Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)
        && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex());
}

}

void UMythicCharacterPageWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    const auto Bind = [this](UMythicBoundActionButton &Button, const FText &Label, EMythicInventoryUICommand Command) {
        Button.SetActionBarPromptOnly(false);
        Button.SetLabelOverride(Label);
        Button.OnClicked().AddUObject(this, &ThisClass::ExecuteInventoryUICommand, Command);
    };
    Bind(*KeepStack, NSLOCTEXT("MythicInventory", "CancelDrop", "Cancel"), EMythicInventoryUICommand::Cancel);
    Bind(*DropStack, NSLOCTEXT("MythicInventory", "Drop", "Drop"), EMythicInventoryUICommand::ConfirmQuantity);
    Bind(*OneLess, NSLOCTEXT("MythicInventory", "OneLess", "−"), EMythicInventoryUICommand::QuantityDecrease);
    Bind(*OneMore, NSLOCTEXT("MythicInventory", "OneMore", "+"), EMythicInventoryUICommand::QuantityIncrease);
}

namespace {
bool HasGoods(const UMythicInventoryComponent &Inventory) {
    return Inventory.GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Entry) {
        return Entry.SlottedItemInstance != nullptr;
    });
}
}

float UMythicCharacterPageWidget::PreparePortrait() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    SetRenderOpacity(1.f);
    const auto *Player = GetOwningPlayer<AMythicPlayerController>();
    const auto *Inventory = Player ? Player->GetInventoryComponent() : nullptr;
    bEmptySpread = Inventory && !Inventory->GetAllSlots().IsEmpty() && !HasGoods(*Inventory);
    return FieldKit->FrameWearer(*InventoryHost->GetParent(), bEmptySpread);
}

void UMythicCharacterPageWidget::MakeRoomForFirstItem() {
    if (!bEmptySpread) return;
    const auto *Inventory = GetInventoryComponent();
    if (!Inventory || !HasGoods(*Inventory)) return;
    // Stay in the regular spread if the player drops the last item. The next click still belongs to that cell.
    bEmptySpread = false;
    UMythicUIManagerSubsystem::Transition(this, GetVisibility(), FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (!IsActivated()) return;
        FieldKit->FrameWearer(*InventoryHost->GetParent(), false);
        SetRenderOpacity(1.f);
        auto *Shell = GetParent() ? GetParent()->GetTypedOuter<UMythicMenuShell>() : nullptr;
        if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer()); Player && Shell) {
            Player->AlignMenuView(*Shell, FMythicUIStyle::Get().PackSubjectX, this);
        }
    }), 0.f);
}

void UMythicCharacterPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    BuildDetailsCard();
    bKitFocus = false;
    BorrowInventory();
    BindSlotSelection();
    // Observe the owning Slate user while the HUD inventory is borrowed by this page.
    if (FSlateApplication::IsInitialized() && !DetailsFocusHandle.IsValid()) {
        DetailsFocusHandle = FSlateApplication::Get().OnFocusChanging().AddUObject(
            this, &ThisClass::HandleOwnerFocusChanging);
    }
    BindInventoryEvents();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetFeedbackShownInWindow(true);
    }
    BindInventoryInputs();
    RestoreSelectionByGuid(true);
    RefreshInventoryActionBar();

    // The borrowed grids need a live Slate path before their entries can receive focus.
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::FocusInitialSlot));
}

UWidget *UMythicCharacterPageWidget::NativeGetDesiredFocusTarget() const {
    if (DetailsCard && (InventoryPageState == EInventoryPageState::ChoosingWell
        || (InventoryPageState == EInventoryPageState::Browsing && DetailsCard->HasUserFocusedDescendants(GetOwningPlayer())))) {
        if (const auto *Row = DetailsCard->GetSocketRow()) {
            if (auto *Well = Row->FocusedWell()) return Well->GetFocusWidget();
            if (UWidget *First = Row->FirstAction()) return First;
        }
    }
    if (IsFitting()) {
        if (const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) return EntryOrList(Pack->GetPackGrid());
    }
    if (HasInventoryModal()) return KeepStack;
    if (const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get()); Pack && Pack->HasCategoryFocus()) {
        return EntryOrList(Pack->GetCategories());
    }
    if (FieldKit && bKitFocus) {
        if (auto *Focused = FieldKit->FocusedControl()) return Focused;
    }
    if (const UItemSlotVM *Selected = GetSelectedSlot()) {
        for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
            if (UListView *List = Cast<UListView>(WeakList.Get())) {
                if (List->GetIndexForItem(const_cast<UItemSlotVM *>(Selected)) != INDEX_NONE) return EntryOrList(List);
            }
        }
    }
    if (const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) return Pack->GetPackGrid();
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicCharacterPageWidget::FocusInitialSlot() {
    if (!IsActivated() || !GetOwningLocalPlayer()) {
        return;
    }
    // The borrowed inventory's nested MVVM SetListItems bindings may publish one frame after activation.
    // Rebind against the now-populated lists and derive the authoritative VM from the first physical slot.
    BindSlotSelection();
    BindBagViewModel();
    if (BoundInventoryVM.IsValid()) {
        RestoreSelectionByGuid(true);
    }
    else {
        SelectFirstOccupiedSlot();
    }
    BindInventoryEvents();
    const auto* Router = GetOwningLocalPlayer()->GetSubsystem<UCommonUIActionRouterBase>();
    if (!Router || !Router->IsWidgetInActiveRoot(this)
        || InventoryPageState != EInventoryPageState::Browsing || !GetOwningPlayer()
        || !FSlateApplication::IsInitialized() || FSlateApplication::Get().GetActiveModalWindow()) return;
    const auto* LocalPlayer = GetOwningLocalPlayer();
    const auto User = LocalPlayer->GetSlateUser();
    const auto Viewport = LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->GetGameViewportWidget() : nullptr;
    if (!User || !Viewport || !User->GetFocusedWidget()) return;
    FWidgetPath FocusPath;
    FSlateApplication::Get().GeneratePathToWidgetUnchecked(User->GetFocusedWidget().ToSharedRef(), FocusPath);
    if (!FocusPath.ContainsWidget(Viewport.Get())) return;
    if (UWidget* Target = NativeGetDesiredFocusTarget()) Target->SetUserFocus(GetOwningPlayer());
}

bool UMythicCharacterPageWidget::TryHandleNestedBackAction() {
    if (IsFitting()) {
        FinishFitting(true);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
        return true;
    }
    if (AppearanceEditor && AppearanceEditor->IsOnLayer()) { AppearanceEditor->Close(); return true; }
    // Gear is one page. Only a picker, stat sheet or the wells add a level to back out of.
    if (bKitFocus && FieldKit && FieldKit->TryHandleNestedBackAction()) return true;
    if (InventoryPageState == EInventoryPageState::Browsing && DetailsCard &&
        DetailsCard->HasUserFocusedDescendants(GetOwningPlayer())) {
        ScheduleRestoreSelection(true);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
        return true;
    }
    if (InventoryPageState != EInventoryPageState::Browsing) {
        CloseInventoryModal(true);
        return true;
    }
    return false;
}

FReply UMythicCharacterPageWidget::NativeOnAnalogValueChanged(
    const FGeometry &InGeometry,
    const FAnalogInputEvent &InAnalogEvent) {
    const auto &Style = FMythicUIStyle::Get();
    if (InAnalogEvent.GetKey() == EKeys::Gamepad_RightY
        && FMath::Abs(InAnalogEvent.GetAnalogValue()) >= Style.DetailStickThreshold) {
        const float Amount = -InAnalogEvent.GetAnalogValue() * Style.DetailScrollSpeed * float(FApp::GetDeltaTime());
        if (InventoryPageState == EInventoryPageState::Browsing && DetailsCard && DetailsCard->ScrollDetailsBy(Amount)) {
            return FReply::Handled();
        }
    }
    return Super::NativeOnAnalogValueChanged(InGeometry, InAnalogEvent);
}

FReply UMythicCharacterPageWidget::NativeOnPreviewMouseButtonDown(
    const FGeometry &InGeometry,
    const FPointerEvent &InMouseEvent) {
    if (HasInventoryModal() && InventoryModalLayer && InMouseEvent.GetEventPath()
        && !InMouseEvent.GetEventPath()->ContainsWidget(InventoryModalLayer->GetCachedWidget().Get())) {
        CloseInventoryModal();
        return FReply::Handled();
    }
    if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton
        && IsActivated() && InventoryPageState == EInventoryPageState::MoveTarget) {
        if (const FWidgetPath *HitPath = InMouseEvent.GetEventPath()) {
            for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
                UListViewBase *List = WeakList.Get();
                if (!List) {
                    continue;
                }
                for (UUserWidget *Entry : List->GetDisplayedEntryWidgets()) {
                    if (!Entry || !HitPath->ContainsWidget(Entry->GetCachedWidget().Get())) {
                        continue;
                    }
                    UItemSlotVM *ClickedSlot = Cast<UItemSlotVM>(UUserObjectListEntryLibrary::GetListItemObject(Entry));
                    if (ClickedSlot) {
                        HandleSlotClicked(ClickedSlot);
                        return FReply::Handled();
                    }
                }
            }
        }
    }
    // Common Input can restore a cursor outside the window between a well's press and release.
    if (InventoryPageState == EInventoryPageState::Browsing && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton
        && DetailsCard && DetailsCard->IsVisible() && InMouseEvent.GetEventPath()
        && InMouseEvent.GetEventPath()->ContainsWidget(DetailsCard->GetCachedWidget().Get())) {
        FTSTicker::RemoveTicker(PointerDwell);
        if (const auto *Entry = DisplayedDetailsSlot.Get()) {
            if (const auto *Item = Entry->TryGetItemInstance()) PinnedDetailsGuid = Item->GetItemInstanceGuid();
        }
        return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
    }
    if (UnderCursor.IsValid() && (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton
        || InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)) FollowPointer();
    if ((InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton || InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
        && InventoryPageState == EInventoryPageState::Browsing
        && HoveredItemGuid.IsValid()) {
        UItemSlotVM *HoveredSlot = DisplayedDetailsSlot.Get();
        UMythicItemInstance *HoveredItem = HoveredSlot ? HoveredSlot->TryGetItemInstance() : nullptr;
        if (HoveredItem && HoveredItem->GetItemInstanceGuid() == HoveredItemGuid) {
            PinnedDetailsGuid = HoveredItemGuid;
            SetSelectedSlot(HoveredSlot, FindListContaining(HoveredSlot));
        }
    }
    return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

void UMythicCharacterPageWidget::BindInventoryInputs() {
    ReleaseInventoryInputs();

    const auto Bind = [this](const TSoftObjectPtr<UInputAction> &ActionPtr, FName FunctionName,
                       FInputActionBindingHandle &OutHandle, UMythicBoundActionButton *Button = nullptr) {
        UInputAction *Action = ActionPtr.LoadSynchronous();
        if (!Action) {
            return;
        }
        FInputActionExecutedDelegate Callback;
        Callback.BindUFunction(this, FunctionName);
        RegisterInputActionBinding(Action, IE_Pressed, Callback, false, OutHandle);
        if (Button && OutHandle.Handle.IsValid()) {
            Button->SetActionBarPromptOnly(false);
            Button->SetRepresentedAction(OutHandle.Handle);
            Button->SetGlyphEnhancedAction(Action);
        }
    };
    Bind(InventoryPrimaryInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandlePrimaryInventoryAction), PrimaryBinding, PrimaryActionButton);
    Bind(InventoryActionsInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleToggleInventoryJunk), JunkBinding, JunkButton);
    Bind(InventoryMoveInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleMoveInventoryAction), MoveBinding, MoveButton);
    if (DetailsCard) {
        Bind(InventorySocketInputAction, GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleSocketInventoryAction),
            SocketBinding, DetailsCard->GetSocketButton());
        if (auto *Button = DetailsCard->GetSocketButton()) Button->SetIsFocusable(false);
    }
    Bind(InventoryDropInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleDropInventoryAction), DropBinding, DropButton);
    Bind(InventoryCompareInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleCompare), CompareBinding, TargetActionButton);
}

void UMythicCharacterPageWidget::ReleaseInventoryInputs() {
    FInputActionBindingHandle *const Handles[] = {
        &PrimaryBinding, &JunkBinding, &MoveBinding, &DropBinding,
        &CompareBinding, &SocketBinding
    };
    for (FInputActionBindingHandle *Handle : Handles) {
        if (Handle->Handle.IsValid()) {
            UnregisterInputBinding(*Handle);
        }
        *Handle = FInputActionBindingHandle();
    }
}

void UMythicCharacterPageWidget::BindInventoryEvents() {
    if (UMythicInventoryComponent *Inventory = GetInventoryComponent()) {
        Inventory->OnSlotUpdated.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleInventorySlotUpdated);
    }
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->OnFeedback.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryInteractionFeedback);
        Coordinator->OnCompleted.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryActionReceipt);
        Coordinator->OnPendingChanged.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryPendingChanged);
    }
}

void UMythicCharacterPageWidget::ReleaseInventoryEvents() {
    if (UMythicInventoryComponent *Inventory = GetInventoryComponent()) {
        Inventory->OnSlotUpdated.RemoveDynamic(this, &UMythicCharacterPageWidget::HandleInventorySlotUpdated);
    }
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->OnFeedback.RemoveDynamic(
            this, &ThisClass::HandleInventoryInteractionFeedback);
        Coordinator->OnCompleted.RemoveDynamic(
            this, &ThisClass::HandleInventoryActionReceipt);
        Coordinator->OnPendingChanged.RemoveDynamic(
            this, &ThisClass::HandleInventoryPendingChanged);
    }
}

void UMythicCharacterPageWidget::NativeOnDeactivated() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    FinishFitting(false);
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().OnFocusChanging().Remove(DetailsFocusHandle);
    DetailsFocusHandle.Reset();
    if (AppearanceEditor) AppearanceEditor->ForceClose();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetFeedbackShownInWindow(false);
    }
    CloseInventoryModal(false);
    ResetInventoryInteractionState();
    ReleaseInventoryInputs();
    ReleaseInventoryEvents();
    UnbindSlotSelection();
    Super::NativeOnDeactivated();
}

void UMythicCharacterPageWidget::DeactivateMappingContext() {
    // CommonInput needs the mapping to draw the keys after the bindings stop taking input.
    UMythicMenuShell::ReleaseWhenHidden(*this, FSimpleDelegate::CreateWeakLambda(this, [this] {
        Super::DeactivateMappingContext();
        ReturnInventory();
    }));
}

void UMythicCharacterPageWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    CharacterPool.ReleaseAllSlateResources();
}

void UMythicCharacterPageWidget::NativeDestruct() {
    UMythicUIManagerSubsystem::CancelTransition(this);
    FinishFitting(false);
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().OnFocusChanging().Remove(DetailsFocusHandle);
    DetailsFocusHandle.Reset();
    if (AppearanceEditor) AppearanceEditor->ForceClose();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetFeedbackShownInWindow(false);
    }
    CloseInventoryModal(false);
    ResetInventoryInteractionState();
    ReleaseInventoryInputs();
    ReleaseInventoryEvents();
    UnbindSlotSelection();
    ReturnInventory();
    Super::NativeDestruct();
}

void UMythicCharacterPageWidget::ResetInventoryInteractionState() {
    InventoryPageState = EInventoryPageState::Browsing;
    QuantityValue = 1;
    QuantityMaximum = 1;
    ActiveTargetSlotIndex = INDEX_NONE;
    bSelectionRestoreScheduled = false;
    bSelectionRestoreFocus = false;
    HoveredItemGuid.Invalidate();
    DisplayedDetailsSlot.Reset();
    FTSTicker::RemoveTicker(PointerDwell);
    UnderCursor.Reset();
    HoveredDetailsSlot.Reset(); NavigatedDetailsSlot.Reset(); bDetailsFromNavigation = false;
    PinnedDetailsGuid.Invalidate();
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
}

void UMythicCharacterPageWidget::BindSlotSelection() {
    auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    if (!Pack || !DetailsCard) return;
    for (UTileView *List : Pack->GetSlotViews()) {
        if (!List || BoundSlotLists.Contains(List)) continue;
        if (ITypedUMGListView<UObject *> *Typed = AsTypedList(List)) {
            Typed->OnItemSelectionChanged().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotSelectionChanged);
            Typed->OnItemClicked().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotClicked);
            Typed->OnItemIsHoveredChanged().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotHoverChanged);
            BoundSlotLists.Add(List);
        }
    }
}

void UMythicCharacterPageWidget::SelectFirstOccupiedSlot() {
    /**
     * Open on something rather than on a hole.
     *
     * The page used to activate with no selection, so the detail column - the widest thing on screen - was
     * an empty rectangle around one line of italic hint text every single time the page was opened. The
     * placeholder is for a genuinely empty bag, not for the normal case.
     */
    for (const TWeakObjectPtr<UListViewBase> &Weak : BoundSlotLists) {
        // UTileView derives from UListView, so one cast covers both kinds of grid on this page.
        UListView *List = Cast<UListView>(Weak.Get());
        if (!List) {
            continue;
        }
        for (UObject *Item : List->GetListItems()) {
            const UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
            if (SlotVM && SlotVM->TryGetItemInstance()) {
                List->SetSelectedItem(Item);
                return;
            }
        }
    }

    ShowDetailsFor(nullptr);
}

ITypedUMGListView<UObject *> *UMythicCharacterPageWidget::AsTypedList(UListViewBase *List) {
    if (UListView *LV = Cast<UListView>(List)) {
        return LV;
    }
    if (UTileView *TV = Cast<UTileView>(List)) {
        return TV;
    }
    if (UTreeView *TrV = Cast<UTreeView>(List)) {
        return TrV;
    }
    return nullptr;
}

void UMythicCharacterPageWidget::UnbindSlotSelection() {
    for (const TWeakObjectPtr<UListViewBase> &Weak : BoundSlotLists) {
        if (ITypedUMGListView<UObject *> *Typed = AsTypedList(Weak.Get())) {
            Typed->OnItemSelectionChanged().RemoveAll(this);
            Typed->OnItemClicked().RemoveAll(this);
            Typed->OnItemIsHoveredChanged().RemoveAll(this);
        }
    }
    BoundSlotLists.Reset();
    SelectedList.Reset();
    HoveredItemGuid.Invalidate();
    DisplayedDetailsSlot.Reset();
    FTSTicker::RemoveTicker(PointerDwell);
    UnderCursor.Reset();
    HoveredDetailsSlot.Reset(); NavigatedDetailsSlot.Reset(); bDetailsFromNavigation = false;
    PinnedDetailsGuid.Invalidate();
}

void UMythicCharacterPageWidget::HandleSlotSelectionChanged(UObject *Item) {
    UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
    if (IsFitting() && !bSynchronizingSelection) {
        if (InventoryPageState == EInventoryPageState::ChoosingGem) return PickGem(SlotVM);
        auto *Host = DisplayedDetailsSlot.Get();
        if (SlotVM && Host && Host != SlotVM && Host->TryGetItemInstance() == GemHost.ExpectedItem) {
            SetSelectedSlot(Host, FindListContaining(Host));
        }
        return;
    }
    if (bSynchronizingSelection || (InventoryPageState != EInventoryPageState::Browsing
        && InventoryPageState != EInventoryPageState::MoveTarget)) {
        return;
    }
    if (!SlotVM) {
        if (bDetailsFromNavigation) ShowDetailsFor(nullptr);
        return;
    }

    UListViewBase *SourceList = FindListSelecting(Item);
    if (!SourceList) {
        SourceList = FindListContaining(Item);
    }
    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        FText RejectionReason;
        if (!CanMoveSelectionToSlot(SlotVM->GetAbsoluteIndex(), &RejectionReason)) {
            ActiveTargetSlotIndex = INDEX_NONE;
            SetFeedback(RejectionReason, true);
        }
        else {
            ActiveTargetSlotIndex = SlotVM->GetAbsoluteIndex();
            SetFeedback(FText::Format(
                NSLOCTEXT("MythicInventory", "MoveTargetSelected", "Move to {0}"),
                GetSlotDisplayName(ActiveTargetSlotIndex)));
        }
        RefreshInventoryActionBar();
        return;
    }

    SetSelectedSlot(SlotVM, SourceList);
}

void UMythicCharacterPageWidget::HandleSlotClicked(UObject *Item) {
    UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
    if (!SlotVM || bSynchronizingSelection) {
        return;
    }

    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        HandleSlotSelectionChanged(Item);
        if (ActiveTargetSlotIndex == SlotVM->GetAbsoluteIndex()) ConfirmMoveTarget();
        return;
    }
    UMythicItemInstance *ItemInstance = SlotVM->TryGetItemInstance();
    if (InventoryPageState != EInventoryPageState::Browsing || !ItemInstance) {
        return;
    }

    SetKitFocus(false);
    // Clicking pins the exact physical item even when a particular list's selection mode is disabled or the
    // item was already selected. Hover remains a preview only; all inventory actions continue to use this pin.
    HoveredDetailsSlot = SlotVM;
    HoveredItemGuid = ItemInstance->GetItemInstanceGuid();
    PinnedDetailsGuid = HoveredItemGuid;
    SetSelectedSlot(SlotVM, FindListContaining(Item));
}

void UMythicCharacterPageWidget::HandleSlotHoverChanged(UObject *Item, const bool bIsHovered) {
    auto *SlotVM = Cast<UItemSlotVM>(Item);
    if (!SlotVM) return;
    if (bIsHovered) {
        // Resizing a window can put a different row under a stationary mouse.
        UnderCursor = SlotVM;
    } else {
        if (UnderCursor.Get() == SlotVM) UnderCursor.Reset();
        if (HoveredDetailsSlot.Get() != SlotVM) return;
        HoveredDetailsSlot.Reset();
        HoveredItemGuid.Invalidate();
        if (!bDetailsFromNavigation) {
            if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) Pack->HighlightEquipment({});
        }
        // Let this pointer event enter the socket controls before dismissing the card.
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::RefreshPointerDetails));
    }
}

bool UMythicCharacterPageWidget::OnSocketPath() const {
    if (!DetailsCard || !DisplayedDetailsSlot.IsValid() || !FSlateApplication::IsInitialized()) return false;
    auto *Source = DisplayedDetailsSlot.Get();
    auto *List = Cast<UListView>(FindListContaining(Source));
    const auto *Entry = List ? List->GetEntryWidgetFromItem(Source) : nullptr;
    return Entry && DetailsCard->OnSocketPath(Entry->GetCachedGeometry(), FSlateApplication::Get().GetCursorPos());
}

bool UMythicCharacterPageWidget::DeferPointer(UMythicLoadoutChoice *Choice) {
    if (bKitFocus || InventoryPageState != EInventoryPageState::Browsing || !OnSocketPath()) return false;

    // The route to a socket can cross equipment and runes. Give the pointer time to reach the card.
    bDetailsFromNavigation = false;
    if (!Choice && !UnderCursor.IsValid()) return true;
    FTSTicker::RemoveTicker(PointerDwell);
    const TWeakObjectPtr<UMythicLoadoutChoice> Mark = Choice;
    PointerDwell = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Mark, Target = UnderCursor, Source = DisplayedDetailsSlot](float) {
            PointerDwell.Reset();
            if (!IsActivated() || bDetailsFromNavigation || bKitFocus || InventoryPageState != EInventoryPageState::Browsing
                || Source != DisplayedDetailsSlot || FSlateApplication::Get().IsDragDropping()) return false;
            const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
            if (Input && Input->GetCurrentInputType() != ECommonInputType::MouseAndKeyboard) return false;
            if (auto *Control = Mark.Get()) Control->FocusUnderPointer();
            else if (Target.IsValid() && Target == UnderCursor) FollowPointer();
            return false;
        }), FMythicUIStyle::Get().RetireSeconds);
    return true;
}

void UMythicCharacterPageWidget::FollowPointer() {
    FTSTicker::RemoveTicker(PointerDwell);
    if (FSlateApplication::Get().IsDragDropping()) return;
    auto *SlotVM = UnderCursor.Get();
    if (IsFitting()) {
        if (SlotVM && SlotVM->TryGetItemInstance() != Stone.ExpectedItem.Get()) PickGem(SlotVM);
        return;
    }
    if (InventoryPageState != EInventoryPageState::Browsing) return;
    bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    if (!SlotVM) return RefreshPointerDetails();
    if (HoveredDetailsSlot == UnderCursor && !bKitFocus) return;
    auto *List = Cast<UListView>(FindListContaining(SlotVM));
    if (!List) return;
    SetKitFocus(false);
    HoveredDetailsSlot = SlotVM;
    const auto *Item = SlotVM->TryGetItemInstance();
    HoveredItemGuid = Item ? Item->GetItemInstanceGuid() : FGuid();
    // A controller connected after a pointer preview must act on the visible item.
    if (UUserWidget *Entry = List->GetEntryWidgetFromItem(SlotVM)) {
        TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
        Entry->SetUserFocus(GetOwningPlayer());
    }
    if (HoveredItemGuid.IsValid()) SetSelectedSlot(SlotVM, List);
    else ShowDetailsFor(nullptr);
}

bool UMythicCharacterPageWidget::IsPointerOverDetails() const {
    // When CommonUI restores the mouse after gamepad input, Slate can enter a well before the cursor position updates.
    return DetailsCard && DetailsCard->IsVisible() && (DetailsCard->IsHovered()
        || (FSlateApplication::IsInitialized() && DetailsCard->ContainsPointer(FSlateApplication::Get().GetCursorPos())));
}

void UMythicCharacterPageWidget::RefreshPointerDetails() {
    if (bKitFocus || InventoryPageState != EInventoryPageState::Browsing || bDetailsFromNavigation) return;
    if (HoveredDetailsSlot.IsValid() || IsPointerOverDetails() || OnSocketPath()) return;
    if (PinnedDetailsGuid.IsValid()) {
        auto *View = BoundInventoryVM.Get();
        if (auto *Pinned = View ? View->FindSlotByItemGuid(PinnedDetailsGuid) : nullptr; Pinned && FindListContaining(Pinned)) {
            if (DisplayedDetailsSlot.Get() != Pinned) SetSelectedSlot(Pinned, FindListContaining(Pinned));
            return;
        }
        PinnedDetailsGuid.Invalidate();
    }
    if (DisplayedDetailsSlot.IsValid()) ShowDetailsFor(nullptr);
}

FReply UMythicCharacterPageWidget::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) {
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if ((!Input || Input->GetCurrentInputType() != ECommonInputType::Gamepad) && !Event.GetCursorDelta().IsNearlyZero()) {
        if (DetailsCard && DetailsCard->ContainsPointer(Event.GetScreenSpacePosition())) {
            FTSTicker::RemoveTicker(PointerDwell);
        } else if (!DeferPointer(nullptr)) {
            FollowPointer();
        }
    }
    return Super::NativeOnMouseMove(Geometry, Event);
}

void UMythicCharacterPageWidget::NativeOnMouseLeave(const FPointerEvent &Event) {
    Super::NativeOnMouseLeave(Event);
    UnderCursor.Reset();
    if (bDetailsFromNavigation) return;
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad) return;
    HoveredDetailsSlot.Reset(); HoveredItemGuid.Invalidate(); bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    RefreshPointerDetails();
}

void UMythicCharacterPageWidget::HandleOwnerFocusChanging(const FFocusEvent &Event,
    const FWeakWidgetPath &PreviousPath, const TSharedPtr<SWidget> &PreviousWidget,
    const FWidgetPath &NewPath, const TSharedPtr<SWidget> &NewWidget) {
    const bool bMoving = InventoryPageState == EInventoryPageState::MoveTarget;
    if (!IsActivated() || bSynchronizingSelection || HasInventoryModal()) return;
    const auto* LocalPlayer = GetOwningLocalPlayer();
    const auto User = LocalPlayer ? LocalPlayer->GetSlateUser() : nullptr;
    if (!User || User->GetUserIndex() != Event.GetUser()) return;
    if (!bMoving && InventoryPageState != EInventoryPageState::Browsing) return;
    if (!bMoving && FieldKit && FieldKit->OwnsFocus(NewPath)) {
        SetKitFocus(true);
        // OnFocusChanging runs before CommonUI assigns the new button its focus.
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::RefreshInventoryActionBar));
        return;
    }
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    const bool bNavigation = Event.GetCause() == EFocusCause::Navigation
        || (Event.GetCause() != EFocusCause::Mouse && (bKitFocus || (Pack && Pack->HasCategoryFocus())))
        || (Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad);
    for (const auto& WeakList : BoundSlotLists) if (auto* List = Cast<UListView>(WeakList.Get())) {
        for (auto* Entry : List->GetDisplayedEntryWidgets()) {
            // Authored Blueprint entries implement the interface without a native interface pointer.
            auto* FocusedSlotVM = Entry ? Cast<UItemSlotVM>(UUserObjectListEntryLibrary::GetListItemObject(Entry)) : nullptr;
            const auto Slate = Entry ? Entry->GetCachedWidget() : nullptr;
            if (!FocusedSlotVM || !Slate || (Slate != NewWidget && !NewPath.ContainsWidget(Slate.Get()))) continue;
            if (bMoving) {
                if (bNavigation) {
                    HandleSlotSelectionChanged(FocusedSlotVM);
                }
                return;
            }
            SetKitFocus(false);
            if (bNavigation) {
                PinnedDetailsGuid.Invalidate();
                HoveredDetailsSlot.Reset(); HoveredItemGuid.Invalidate(); bDetailsFromNavigation = true;
                NavigatedDetailsSlot = FocusedSlotVM;
                SetSelectedSlot(FocusedSlotVM, List);
            }
            // Focus is still on the socket well until Slate completes the move back.
            if (DetailsCard && DetailsCard->HasUserFocusedDescendants(GetOwningPlayer())) {
                UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(
                    this, &ThisClass::RefreshInventoryActionBar));
            }
            return;
        }
    }
    if (bMoving) return;
    for (const auto *Action : {PrimaryActionButton.Get(), JunkButton.Get(), TargetActionButton.Get(), MoveButton.Get(), DropButton.Get()}) {
        if (Action && NewPath.ContainsWidget(Action->GetCachedWidget().Get())) return;
    }
    const auto Card = DetailsSurface ? DetailsSurface->GetCachedWidget() : nullptr;
    if (Card && (NewPath.ContainsWidget(Card.Get()) || DetailsCard->HasUserFocusedDescendants(GetOwningPlayer()))) {
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::RefreshInventoryActionBar));
        if (NewPath.ContainsWidget(Card.Get())) return;
    }
    bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    RefreshPointerDetails();
}

UListViewBase *UMythicCharacterPageWidget::FindListSelecting(UObject *Item) const {
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        if (UListView *List = Cast<UListView>(WeakList.Get())) {
            if (List->GetSelectedItem() == Item) {
                return List;
            }
        }
    }
    return nullptr;
}

UListViewBase *UMythicCharacterPageWidget::FindListContaining(UObject *Item) const {
    if (!Item) {
        return nullptr;
    }
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        if (UListView *List = Cast<UListView>(WeakList.Get());
            List && List->GetListItems().Contains(Item)) {
            return List;
        }
    }
    return nullptr;
}

void UMythicCharacterPageWidget::ClearOtherListSelections(UListViewBase *Except) {
    TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        UListView *List = Cast<UListView>(WeakList.Get());
        if (List && List != Except && Cast<UItemSlotVM>(List->GetSelectedItem())) {
            List->ClearSelection();
        }
    }
}

void UMythicCharacterPageWidget::SetSelectedSlot(UItemSlotVM *SlotVM, UListViewBase *SourceList) {
    if (!SlotVM || bKitFocus) return;
    UMythicItemInstance *Item = SlotVM->TryGetItemInstance();
    if (Item && !Item->GetItemInstanceGuid().IsValid()) return;
    BindBagViewModel(SlotVM->GetParentInventoryVM());
    BindInventoryEvents();
    ClearOtherListSelections(SourceList);
    if (UListView *List = Cast<UListView>(SourceList);
        List && List->GetSelectedItem() != SlotVM) {
        TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
        List->SetSelectedItem(SlotVM);
    }
    SelectedList = SourceList;
    const FGuid Guid = Item ? Item->GetItemInstanceGuid() : FGuid();
    SelectedItemGuid = Guid;
    if (!Item) PinnedDetailsGuid.Invalidate();
    LastSelectedSlotIndex = SlotVM->GetAbsoluteIndex();
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ActiveTargetSlotIndex = INDEX_NONE;
    ResolveActiveEquipmentTarget();
    ShowDetailsFor(SlotVM);
    if (UInventoryVM *VM = BoundInventoryVM.Get()) {
        if (VM->SelectionVM) {
            VM->SelectionVM->SetSelectedSlotVM(SlotVM);
        }
    }
    if (!FeedbackLifetime.IsValid()) SetFeedback(FText::GetEmpty());
    RefreshInventoryActionBar();
}

UItemSlotVM *UMythicCharacterPageWidget::GetSelectedSlot() const {
    UInventoryVM *VM = BoundInventoryVM.Get();
    if (!VM) {
        return nullptr;
    }
    const FGuid Guid = ActionSourceGuid.IsValid() ? ActionSourceGuid : SelectedItemGuid;
    return VM->FindSlotByItemGuid(Guid);
}

UItemSlotVM *UMythicCharacterPageWidget::GetBrowsingActionSlot() const {
    if (bKitFocus) return nullptr;
    if (const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get()); Pack && Pack->HasCategoryFocus()) return nullptr;
    return bDetailsFromNavigation ? NavigatedDetailsSlot.Get() : GetSelectedSlot();
}

UItemSlotVM *UMythicCharacterPageWidget::SelectInventoryShortcutSlot() {
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing || IsMutationPending()
        || (AppearanceEditor && AppearanceEditor->IsOnLayer())) {
        return nullptr;
    }
    UItemSlotVM *SlotVM = GetBrowsingActionSlot();
    if (!SlotVM || !SlotVM->TryGetItemInstance()) {
        return nullptr;
    }
    if (SlotVM != GetSelectedSlot()) {
        SetSelectedSlot(SlotVM, FindListContaining(SlotVM));
    }
    return SlotVM;
}

UMythicInventoryComponent *UMythicCharacterPageWidget::GetInventoryComponent() const {
    return BoundInventoryVM.IsValid() ? BoundInventoryVM->GetOwningInventoryComponent() : nullptr;
}

void UMythicCharacterPageWidget::ScheduleRestoreSelection(bool bRestoreFocus) {
    bSelectionRestoreFocus |= bRestoreFocus;
    if (bSelectionRestoreScheduled || !GetWorld()) {
        return;
    }
    bSelectionRestoreScheduled = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this]() {
        bSelectionRestoreScheduled = false;
        const bool bFocus = bSelectionRestoreFocus;
        bSelectionRestoreFocus = false;
        RestoreSelectionByGuid(bFocus);
    }));
}

void UMythicCharacterPageWidget::RestoreSelectionByGuid(bool bRestoreFocus) {
    // A modal owns focus until it closes. Its close path schedules the canonical source restoration.
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing) {
        return;
    }
    UInventoryVM *VM = BoundInventoryVM.Get();
    if (!VM) {
        return;
    }

    MakeRoomForFirstItem();
    if (bKitFocus) return;
    UItemSlotVM *SlotToSelect = VM->FindSlotByItemGuid(SelectedItemGuid);
    // An empty pocket has no item identity. Keep its address when changing pages or leaving the socket strip.
    if (!SelectedItemGuid.IsValid() && VM->AbsoluteIndexToSlotVM.IsValidIndex(LastSelectedSlotIndex)) {
        auto *Empty = VM->AbsoluteIndexToSlotVM[LastSelectedSlotIndex].Get();
        if (Empty && FindListContaining(Empty)) SlotToSelect = Empty;
    }
    if (!SlotToSelect && VM->SelectionVM) {
        const auto *Tab = VM->SelectionVM->GetSelectedTabVM();
        if (Tab) {
            const auto *First = Tab->Slots.FindByPredicate([](const UItemSlotVM *SlotVM) {
                return SlotVM && SlotVM->TryGetItemInstance();
            });
            if (First) SlotToSelect = First->Get();
            else if (!Tab->Slots.IsEmpty()) SlotToSelect = Tab->Slots[0];
        }
    }
    if (!SlotToSelect) {
        int32 BestDistance = MAX_int32;
        for (UItemSlotVM *Candidate : VM->AbsoluteIndexToSlotVM) {
            if (!Candidate || !Candidate->TryGetItemInstance()) {
                continue;
            }
            const int32 Distance = LastSelectedSlotIndex == INDEX_NONE
                ? Candidate->GetAbsoluteIndex()
                : FMath::Abs(Candidate->GetAbsoluteIndex() - LastSelectedSlotIndex);
            if (Distance < BestDistance) {
                BestDistance = Distance;
                SlotToSelect = Candidate;
            }
        }
    }
    if (!SlotToSelect) {
        SelectedItemGuid.Invalidate();
        LastSelectedSlotIndex = INDEX_NONE;
        ShowDetailsFor(nullptr);
        RefreshInventoryActionBar();
        return;
    }

    auto *Item = SlotToSelect->TryGetItemInstance();
    const FGuid Guid = Item ? Item->GetItemInstanceGuid() : FGuid();
    if (bRestoreFocus && Guid.IsValid()) {
        if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) Pack->RevealItem(Guid);
    }
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        UListView *List = Cast<UListView>(WeakList.Get());
        if (List && List->GetListItems().Contains(SlotToSelect)) {
            TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
            ClearOtherListSelections(List);
            List->SetSelectedItem(SlotToSelect);
            if (bRestoreFocus) if (ITypedUMGListView<UObject *> *Typed = AsTypedList(List)) {
                Typed->RequestNavigateToItem(SlotToSelect);
            }
            SelectedList = List;
            SelectedItemGuid = Guid;
            LastSelectedSlotIndex = SlotToSelect->GetAbsoluteIndex();
            ResolveActiveEquipmentTarget();
            if (bRestoreFocus) PinnedDetailsGuid = SelectedItemGuid;
            if (bRestoreFocus || bDetailsFromNavigation) NavigatedDetailsSlot = SlotToSelect;
            ShowDetailsFor(SlotToSelect);
            RefreshInventoryActionBar();
            if (bRestoreFocus) {
                TWeakObjectPtr<UListView> WeakResolvedList = List;
                TWeakObjectPtr<UItemSlotVM> WeakSlot = SlotToSelect;
                UMythicUIManagerSubsystem::NextFrame(
                    FSimpleDelegate::CreateWeakLambda(this, [this, WeakResolvedList, WeakSlot]() {
                        if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing) return;
                        if (bKitFocus || !WeakSlot.IsValid() || LastSelectedSlotIndex != WeakSlot->GetAbsoluteIndex()) return;
                        if (SelectedItemGuid.IsValid() && GetSelectedSlot() != WeakSlot.Get()) return;
                        if (UListView *ResolvedList = WeakResolvedList.Get()) {
                            if (UUserWidget *Entry = ResolvedList->GetEntryWidgetFromItem(WeakSlot.Get())) {
                                Entry->SetFocus();
                            }
                        }
                    }));
            }
            return;
        }
    }
}

bool UMythicCharacterPageWidget::BuildSourceLocator(FMythicInventorySourceLocator &OutSource) const {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory || !SlotVM || (ActionSourceGuid.IsValid() && SlotVM->GetAbsoluteIndex() != ActionSourceSlotIndex)) {
        return false;
    }
    OutSource = Inventory->LocateItem(SlotVM->GetAbsoluteIndex());
    return OutSource.IsStructurallyValid() && OutSource.ExpectedItem == SlotVM->TryGetItemInstance();
}

bool UMythicCharacterPageWidget::BuildTargetLocator(
    int32 SlotIndex, FMythicInventoryTargetLocator &OutTarget) const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory) {
        return false;
    }
    FMythicInventorySlotEntry Entry;
    if (!Inventory->GetSlotEntry(SlotIndex, Entry)) {
        return false;
    }
    OutTarget.Inventory = Inventory;
    OutTarget.SlotIndex = SlotIndex;
    OutTarget.bExpectEmpty = Entry.SlottedItemInstance == nullptr;
    if (Entry.SlottedItemInstance) {
        OutTarget.ExpectedOccupant = Entry.SlottedItemInstance;
        OutTarget.ExpectedOccupantQuantity = Entry.SlottedItemInstance->GetStacks();
    }
    else {
        OutTarget.ExpectedOccupant = nullptr;
        OutTarget.ExpectedOccupantQuantity = 0;
    }
    return OutTarget.IsStructurallyValid();
}

bool UMythicCharacterPageWidget::CanMoveSelectionToSlot(
    const int32 TargetSlotIndex,
    FText *OutReason) const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    FMythicInventorySourceLocator Source;
    FMythicInventoryTargetLocator Target;
    EMythicInventoryActionResult Result = EMythicInventoryActionResult::InvalidRequest;
    if (Inventory && BuildSourceLocator(Source) && BuildTargetLocator(TargetSlotIndex, Target)) {
        Result = Inventory->ValidatePlayerMoveItem(Source, Target);
    }
    if (Result == EMythicInventoryActionResult::Succeeded) {
        return true;
    }
    if (OutReason) {
        *OutReason = UMythicInventoryInteractionCoordinator::DescribeResult(Result);
    }
    return false;
}

FText UMythicCharacterPageWidget::GetSlotDisplayName(int32 SlotIndex) const {
    const auto *Inventory = GetInventoryComponent();
    return Inventory ? FMythicItemFacts::SlotLabel(*Inventory, SlotIndex) : FText();
}

TArray<UMythicCharacterPageWidget::FEquipmentTarget>
UMythicCharacterPageWidget::BuildEquipmentTargets(UItemSlotVM *SourceSlotOverride) const {
    TArray<FEquipmentTarget> Targets;
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UItemSlotVM *SourceSlot = SourceSlotOverride ? SourceSlotOverride : GetSelectedSlot();
    UMythicItemInstance *Item = SourceSlot ? SourceSlot->TryGetItemInstance() : nullptr;
    if (!Inventory || !Item || !Item->GetItemDefinition()
        || !Inventory->GetAllSlots().IsValidIndex(SourceSlot->GetAbsoluteIndex())
        || !Item->GetItemDefinition()->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT)) {
        return Targets;
    }
    const FGameplayTag ItemFamily = Item->GetItemDefinition()->ItemType;
    const FEquipmentTargetKey *StickyKey = StickyEquipmentTargetKeys.Find(ItemFamily);
    const FMythicInventorySlotEntry &SourceEntry =
        Inventory->GetAllSlots()[SourceSlot->GetAbsoluteIndex()];
    if (!SourceEntry.bCanPlayerTake) {
        return Targets;
    }

    for (int32 Index = 0; Index < Inventory->GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[Index];
        if (!Entry.IsGearSlot() || Index == SourceSlot->GetAbsoluteIndex()
            || !Entry.bCanPlayerPut
            || !Inventory->CanSlotAcceptItem(Index, Item, true, Item)) {
            continue;
        }

        // Occupied targets are valid only when the exact incumbent can be returned to the source slot.
        // This mirrors the transactional server swap check, preventing a comparison/equip promise that authority
        // must later reject because a helmet cannot be swapped into a weapon slot (or into protected storage).
        if (Entry.SlottedItemInstance
            && (!Entry.bCanPlayerTake
                || !SourceEntry.bCanPlayerPut
                || !Inventory->CanSlotAcceptItem(
                    SourceSlot->GetAbsoluteIndex(), Entry.SlottedItemInstance, true,
                    Entry.SlottedItemInstance))) {
            continue;
        }
        FEquipmentTarget Target;
        Target.Key = BuildEquipmentTargetKey(Index);
        Target.SlotIndex = Index;
        if (Inventory->InventoryProfile) {
            if (const FInventorySlotGroup *Group =
                    Inventory->InventoryProfile->SlotGroups.Find(Entry.GroupTag)) {
                Target.GroupDisplayOrder = Group->DisplayOrder;
            }
        }
        Target.DisplayName = GetSlotDisplayName(Index);
        Target.bExpectEmpty = Entry.SlottedItemInstance == nullptr;
        if (Entry.SlottedItemInstance) {
            Target.OccupantGuid = Entry.SlottedItemInstance->GetItemInstanceGuid();
            Target.OccupantQuantity = Entry.SlottedItemInstance->GetStacks();
        }
        Targets.Add(MoveTemp(Target));
    }
    Targets.Sort([StickyKey](const FEquipmentTarget &A, const FEquipmentTarget &B) {
        const bool bASticky = StickyKey && A.Key == *StickyKey;
        const bool bBSticky = StickyKey && B.Key == *StickyKey;
        if (bASticky != bBSticky) {
            return bASticky;
        }
        if (A.bExpectEmpty != B.bExpectEmpty) {
            return A.bExpectEmpty;
        }
        if (A.GroupDisplayOrder != B.GroupDisplayOrder) {
            return A.GroupDisplayOrder < B.GroupDisplayOrder;
        }
        const FString AGroup = A.Key.GroupTag.ToString();
        const FString BGroup = B.Key.GroupTag.ToString();
        if (AGroup != BGroup) {
            return AGroup < BGroup;
        }
        if (A.Key.EntryIndex != B.Key.EntryIndex) {
            return A.Key.EntryIndex < B.Key.EntryIndex;
        }
        const FString ADefinition = A.Key.SlotDefinitionId.ToString();
        const FString BDefinition = B.Key.SlotDefinitionId.ToString();
        if (ADefinition != BDefinition) {
            return ADefinition < BDefinition;
        }
        if (A.Key.RepetitionOrdinal != B.Key.RepetitionOrdinal) {
            return A.Key.RepetitionOrdinal < B.Key.RepetitionOrdinal;
        }
        return A.SlotIndex < B.SlotIndex;
    });
    return Targets;
}

UMythicCharacterPageWidget::FEquipmentTargetKey
UMythicCharacterPageWidget::BuildEquipmentTargetKey(const int32 SlotIndex) const {
    FEquipmentTargetKey Key;
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory || !Inventory->GetAllSlots().IsValidIndex(SlotIndex)) {
        return Key;
    }

    const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[SlotIndex];
    Key.GroupTag = Entry.GroupTag;
    Key.EntryIndex = Entry.EntryIndex;
    if (Entry.SlotDefinition) {
        Key.SlotDefinitionId = Entry.SlotDefinition->GetPrimaryAssetId();
    }
    for (int32 Index = 0; Index < SlotIndex; ++Index) {
        const FMythicInventorySlotEntry &Candidate = Inventory->GetAllSlots()[Index];
        if (Candidate.GroupTag == Entry.GroupTag
            && Candidate.EntryIndex == Entry.EntryIndex
            && Candidate.SlotDefinition == Entry.SlotDefinition) {
            ++Key.RepetitionOrdinal;
        }
    }
    return Key;
}

void UMythicCharacterPageWidget::ResolveActiveEquipmentTarget() {
    ActiveTargetSlotIndex = INDEX_NONE;
    UItemSlotVM *SlotVM = GetSelectedSlot();
    if (!SlotVM || SlotVM->GetIsEquipped()) {
        return;
    }
    const TArray<FEquipmentTarget> Targets = BuildEquipmentTargets();
    if (Targets.Num() > 0) {
        ActiveTargetSlotIndex = Targets[0].SlotIndex;
    }
}

int32 UMythicCharacterPageWidget::FindUnequipDestination() const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UItemSlotVM *SourceSlot = GetSelectedSlot();
    UMythicItemInstance *Item = SourceSlot ? SourceSlot->TryGetItemInstance() : nullptr;
    if (!Inventory || !SourceSlot || !Item
        || !Inventory->GetAllSlots().IsValidIndex(SourceSlot->GetAbsoluteIndex())) {
        return INDEX_NONE;
    }
    const FMythicInventorySlotEntry &SourceEntry =
        Inventory->GetAllSlots()[SourceSlot->GetAbsoluteIndex()];
    if (!SourceEntry.IsGearSlot() || !SourceEntry.bCanPlayerTake) {
        return INDEX_NONE;
    }

    TArray<int32> Candidates;
    for (int32 Index = 0; Index < Inventory->GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[Index];
        if (!Entry.IsGearSlot() && !Entry.SlottedItemInstance && Entry.bCanPlayerPut
            && Inventory->CanSlotAcceptItem(Index, Item, true, Item)) {
            Candidates.Add(Index);
        }
    }
    Candidates.Sort([Inventory](const int32 A, const int32 B) {
        const FMythicInventorySlotEntry &Left = Inventory->GetAllSlots()[A];
        const FMythicInventorySlotEntry &Right = Inventory->GetAllSlots()[B];
        const FInventorySlotGroup *LeftGroup = Inventory->InventoryProfile
            ? Inventory->InventoryProfile->SlotGroups.Find(Left.GroupTag) : nullptr;
        const FInventorySlotGroup *RightGroup = Inventory->InventoryProfile
            ? Inventory->InventoryProfile->SlotGroups.Find(Right.GroupTag) : nullptr;
        const int32 LeftOrder = LeftGroup ? LeftGroup->DisplayOrder : 0;
        const int32 RightOrder = RightGroup ? RightGroup->DisplayOrder : 0;
        if (LeftOrder != RightOrder) {
            return LeftOrder < RightOrder;
        }
        if (Left.GroupTag != Right.GroupTag) {
            return Left.GroupTag.ToString() < Right.GroupTag.ToString();
        }
        if (Left.EntryIndex != Right.EntryIndex) {
            return Left.EntryIndex < Right.EntryIndex;
        }
        return A < B;
    });
    return Candidates.IsEmpty() ? INDEX_NONE : Candidates[0];
}

UMythicInventoryInteractionCoordinator *
UMythicCharacterPageWidget::GetInventoryInteractionCoordinator() const {
    return GetOwningLocalPlayer()
        ? GetOwningLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()
        : nullptr;
}

bool UMythicCharacterPageWidget::IsMutationPending() const {
    const UMythicInventoryInteractionCoordinator *Coordinator =
        GetInventoryInteractionCoordinator();
    return Coordinator && Coordinator->IsMutationPending();
}

void UMythicCharacterPageWidget::SetKitFocus(bool bFocused) {
    if (bKitFocus == bFocused) return;
    bKitFocus = bFocused;
    if (bFocused) {
        ClearOtherListSelections(nullptr);
        bDetailsFromNavigation = false;
        NavigatedDetailsSlot.Reset();
        HoveredDetailsSlot.Reset();
        HoveredItemGuid.Invalidate();
        ShowDetailsFor(nullptr);
    } else if (FieldKit) {
        FieldKit->LeaveAttributes();
        FieldKit->DismissPreview();
    }
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::KitChanged() {
    if (!IsActivated() || IsFitting()) return;
    if (FieldKit->IsReading() || FieldKit->HasPicker() || FieldKit->IsPreviewing()) SetKitFocus(true);
    else if (bKitFocus && !FieldKit->HasControlFocus()) SetKitFocus(false);
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::SetPrompt(UMythicBoundActionButton *Button, bool bVisible, const FText &Label,
                                           bool bEnabled, const FText &Alternate) {
    if (!Button) return;
    Button->SetIsEnabled(bVisible && bEnabled);
    if (bVisible) {
        Button->SetLabelOverride(Label);
        Button->FitAlternateLabel(Alternate);
    }
    UMythicUIManagerSubsystem::Transition(Button, bVisible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

void UMythicCharacterPageWidget::ShowKitActions() {
    const bool bReading = FieldKit->IsReading();
    const FText Label = FieldKit->FocusLabel();
    SetPrompt(PrimaryActionButton, !bReading && !FieldKit->IsSealed() && !Label.IsEmpty(), Label);
    SetPrompt(JunkButton, !bReading && FieldKit->CanRemove(), NSLOCTEXT("MythicLoadout", "Remove", "Remove"));
    SetPrompt(TargetActionButton, false, {});
    SetPrompt(MoveButton, false, {});
    SetPrompt(DropButton, false, {});
}

void UMythicCharacterPageWidget::RefreshInventoryActionBar() {
    const bool bBrowsing = InventoryPageState == EInventoryPageState::Browsing;
    auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    if (Pack) {
        Pack->AllowSorting(bBrowsing && !IsMutationPending() && !(FieldKit && (FieldKit->HasPicker() || FieldKit->IsReading())));
    }
    if (InventoryActionBar) {
        const bool bPicker = FieldKit && FieldKit->HasPicker();
        UMythicUIManagerSubsystem::Transition(InventoryActionBar,
            bPicker ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    }
    if (IsFitting()) return ShowGemActions();
    if (bBrowsing && bKitFocus && FieldKit) return ShowKitActions();
    UItemSlotVM *SlotVM = bBrowsing ? GetBrowsingActionSlot() : GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    const bool bHasItem = Item && Item->GetItemInstanceGuid().IsValid();
    const bool bMoveTarget = InventoryPageState == EInventoryPageState::MoveTarget;
    const bool bPending = IsMutationPending();
    const bool bCanMove = bBrowsing && bHasItem && Inventory && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex());
    const TArray<FEquipmentTarget> EquipmentTargets =
        bHasItem && !SlotVM->GetIsEquipped() ? BuildEquipmentTargets(SlotVM) : TArray<FEquipmentTarget>();
    if (Pack) {
        TArray<int32, TInlineAllocator<4>> Positions;
        if (bMoveTarget || ((bDetailsFromNavigation || HoveredDetailsSlot.IsValid()) && DisplayedDetailsSlot.Get() == SlotVM)) {
            for (const FEquipmentTarget &Target : EquipmentTargets) Positions.Add(Target.SlotIndex);
        }
        Pack->HighlightEquipment(Positions);
    }

    if (PrimaryActionButton) {
        FText Label;
        bool bRelevant = false;
        bool bEnabled = false;
        if (Pack && Pack->HasCategoryFocus()) {
            Label = Pack->CategoryAction();
            bRelevant = !Label.IsEmpty();
            bEnabled = bRelevant;
        }
        else if (bMoveTarget) {
            Label = NSLOCTEXT("MythicInventory", "MoveHereAction", "Move Here");
            bRelevant = true;
            bEnabled = ActiveTargetSlotIndex != INDEX_NONE
                && CanMoveSelectionToSlot(ActiveTargetSlotIndex) && !bPending;
        }
        else if (bBrowsing && DetailsCard && DetailsCard->HasUserFocusedDescendants(GetOwningPlayer())) {
            Label = NSLOCTEXT("MythicInventory", "ChooseSetting", "Socket");
            bRelevant = true;
            bEnabled = !bPending;
        }
        else if (bBrowsing && bHasItem) {
            if (SlotVM->GetIsEquipped()) {
                Label = NSLOCTEXT("MythicInventory", "UnequipAction", "Unequip");
                bRelevant = true;
                bEnabled = FindUnequipDestination() != INDEX_NONE && !bPending;
            }
            else if (EquipmentTargets.Num() > 0) {
                Label = EquipmentTargets.Num() > 1 && ActiveTargetSlotIndex != INDEX_NONE
                    ? FText::Format(NSLOCTEXT("MythicInventory", "EquipIn", "Equip · {0}"), GetSlotDisplayName(ActiveTargetSlotIndex))
                    : NSLOCTEXT("MythicInventory", "EquipAction", "Equip");
                bRelevant = true;
                bEnabled = ActiveTargetSlotIndex != INDEX_NONE && !bPending;
            }
            else if (UPlaceableFragment::Find(Item)) {
                Label = NSLOCTEXT("MythicInventory", "PlaceAction", "Place");
                bRelevant = true;
                bEnabled = bCanMove && !bPending;
            }
            else if (Inventory && Inventory->CanUseItemInSlot(SlotVM->GetAbsoluteIndex())) {
                Label = NSLOCTEXT("MythicInventory", "UseAction", "Use");
                bRelevant = true;
                bEnabled = !bPending;
            }
        }
        SetPrompt(PrimaryActionButton, bRelevant, Label, bEnabled);
    }
    const bool bOnItem = bBrowsing && bHasItem && !(DetailsCard && DetailsCard->HasUserFocusedDescendants(GetOwningPlayer()));
    const bool bUnworn = bOnItem && CanDropOrMarkJunk(SlotVM, Inventory);
    const bool bCanCompare = bOnItem && EquipmentTargets.ContainsByPredicate(
        [](const FEquipmentTarget &Target) { return !Target.bExpectEmpty; });
    SetPrompt(TargetActionButton, bCanCompare, NSLOCTEXT("MythicInventory", "ShowComparison", "Show Comparison"), !bPending);
    SetPrompt(MoveButton, bOnItem && bCanMove, NSLOCTEXT("MythicInventory", "MoveItem", "Move"), !bPending);
    if (DetailsCard) {
        SetPrompt(DetailsCard->GetSocketButton(), bOnItem && DetailsCard->FirstSocket(),
            NSLOCTEXT("MythicInventory", "SetGem", "Socket"), !bPending);
    }
    const bool bMarked = bUnworn && SlotVM->GetIsManuallyMarkedJunk();
    SetPrompt(JunkButton, bUnworn, bMarked ? UnmarkJunkLabel : MarkJunkLabel, !bPending,
              bMarked ? MarkJunkLabel : UnmarkJunkLabel);
    SetPrompt(DropButton, bUnworn, NSLOCTEXT("MythicInventory", "Drop", "Drop"), !bPending);
}

void UMythicCharacterPageWidget::HandlePrimaryInventoryAction() {
    if (!IsActivated() || (AppearanceEditor && AppearanceEditor->IsOnLayer())) {
        return;
    }
    if (IsFitting()) return ConfirmGem();
    if (!HasInventoryModal()) {
        if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get()); Pack && Pack->HasCategoryFocus()) return Pack->OpenCategory();
    }
    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        ConfirmMoveTarget();
        return;
    }
    const auto HasOwnFocus = [this](const UWidget* Widget) {
        return Widget && GetOwningPlayer() && (Widget->HasUserFocus(GetOwningPlayer()) || Widget->HasUserFocusedDescendants(GetOwningPlayer()));
    };
    if (HasInventoryModal()) {
        if (HasOwnFocus(OneLess)) return ExecuteInventoryUICommand(EMythicInventoryUICommand::QuantityDecrease);
        if (HasOwnFocus(OneMore)) return ExecuteInventoryUICommand(EMythicInventoryUICommand::QuantityIncrease);
        if (HasOwnFocus(DropStack)) return ExecuteInventoryUICommand(EMythicInventoryUICommand::ConfirmQuantity);
        if (HasOwnFocus(KeepStack)) return ExecuteInventoryUICommand(EMythicInventoryUICommand::Cancel);
        return;
    }
    if (HasOwnFocus(MoveButton)) return HandleMoveInventoryAction();
    if (DetailsCard && HasOwnFocus(DetailsCard->GetSocketButton())) return HandleSocketInventoryAction();
    if (HasOwnFocus(DropButton)) return HandleDropInventoryAction();
    if (DetailsCard && HasOwnFocus(DetailsCard)) {
        DetailsCard->ChooseSocket();
        return;
    }
    if (HasOwnFocus(JunkButton)) return HandleToggleInventoryJunk();
    if (HasOwnFocus(TargetActionButton)) {
        HandleCompare();
        return;
    }
    if (InventoryPageState != EInventoryPageState::Browsing) return;
    if (FieldKit && (bKitFocus || (!HoveredDetailsSlot.IsValid() && FieldKit->HasControlFocus()))) {
        return FieldKit->ConfirmChoice();
    }
    if (IsMutationPending()) return;
    ActivateItem(GetBrowsingActionSlot());
}

void UMythicCharacterPageWidget::ActivateItem(UItemSlotVM *SlotVM) {
    if (IsFitting()) {
        if (InventoryPageState == EInventoryPageState::ChoosingGem && SlotVM && SlotVM->TryGetItemInstance()
            && SlotVM->TryGetOwningInventoryComponent() && SlotVM->TryGetItemInstance() != GemHost.ExpectedItem) {
            PlaceStone(SlotVM->TryGetOwningInventoryComponent()->LocateItem(SlotVM->GetAbsoluteIndex()), ChosenWell);
        }
        return;
    }
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing || IsMutationPending()) return;
    SetKitFocus(false);
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemDefinition() || !Inventory) {
        return;
    }
    if (SlotVM != GetSelectedSlot()) {
        SetSelectedSlot(SlotVM, FindListContaining(SlotVM));
    }
    if (SlotVM->GetIsEquipped()) {
        const int32 Destination = FindUnequipDestination();
        if (Destination == INDEX_NONE) {
            SetFeedback(NSLOCTEXT("MythicInventory", "NoUnequipSpace", "No compatible carried slot is available."), true);
            return;
        }
        SubmitMoveToSlot(Destination);
        return;
    }

    const TArray<FEquipmentTarget> Targets = BuildEquipmentTargets();
    if (Targets.Num() > 0) {
        ResolveActiveEquipmentTarget();
        const FEquipmentTarget *Target = Targets.FindByPredicate([this](const FEquipmentTarget &Candidate) {
            return Candidate.SlotIndex == ActiveTargetSlotIndex;
        });
        Target = Target ? Target : &Targets[0];
        StickyEquipmentTargetKeys.Add(Item->GetItemDefinition()->ItemType, Target->Key);
        SubmitMoveToSlot(Target->SlotIndex);
        return;
    }
    if (UPlaceableFragment::Find(Item)) {
        auto* Player = Cast<AMythicPlayerController>(GetOwningPlayer());
        if (!Player || !Player->ControlsComponent->BeginPlacement(*Inventory, SlotVM->GetAbsoluteIndex())) {
            SetFeedback(NSLOCTEXT("MythicInventory", "CannotPlace", "You cannot place this item here."), true);
        }
        return;
    }
    if (Inventory->CanUseItemInSlot(SlotVM->GetAbsoluteIndex())) {
        SubmitUse();
        return;
    }
}

void UMythicCharacterPageWidget::HandleToggleInventoryJunk() {
    if (bKitFocus && FieldKit) {
        if (!FieldKit->IsReading() && FieldKit->CanRemove()) FieldKit->RemoveRune();
        return;
    }
    const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot();
    if (CanDropOrMarkJunk(SlotVM, GetInventoryComponent())) {
        SubmitSetJunk();
    }
}

void UMythicCharacterPageWidget::HandleSocketInventoryAction() {
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing || IsMutationPending()
        || (AppearanceEditor && AppearanceEditor->IsOnLayer()) || !DetailsCard || !DetailsCard->FirstSocket()) return;
    auto *Host = DisplayedDetailsSlot.Get();
    if (!Host || !Host->TryGetItemInstance() || !GetInventoryComponent()) return;
    // A device change can return focus to the bag mid-press. Confirm must still belong to the socket.
    StartFitting(Host, EInventoryPageState::ChoosingWell);
    DetailsCard->StartSocketSelection();
}

void UMythicCharacterPageWidget::HandleMoveInventoryAction() {
    if (IsActivated() && InventoryPageState == EInventoryPageState::MoveTarget) {
        CloseInventoryModal(true);
        return;
    }
    if (const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot()) {
        if (UMythicInventoryComponent *Inventory = GetInventoryComponent();
            Inventory && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex())) {
            BeginMoveTargetSelection();
        }
    }
}

void UMythicCharacterPageWidget::HandleDropInventoryAction() {
    const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot();
    if (!CanDropOrMarkJunk(SlotVM, GetInventoryComponent())) {
        return;
    }
    OpenDropQuantityPanel();
}

TArray<int32, TInlineAllocator<4>> UMythicCharacterPageWidget::ComparisonSlots(UItemSlotVM *Source) const {
    TArray<int32, TInlineAllocator<4>> Slots;
    if (Source && !Source->GetIsEquipped()) {
        for (const auto &Target : BuildEquipmentTargets(Source)) {
            if (!Target.bExpectEmpty) Slots.Add(Target.SlotIndex);
        }
    }
    return Slots;
}

void UMythicCharacterPageWidget::HandleCompare() {
    auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    if (!Local) return;
    const auto Occupied = ComparisonSlots(SelectInventoryShortcutSlot());
    if (Occupied.IsEmpty()) return;
    Local->GearComparison.Advance(Occupied);
    PinnedDetailsGuid = SelectedItemGuid;
    RefreshDetailsForSelection();
    RefreshInventoryActionBar();
    UMythicInterfaceAudioSubsystem::Respond(this, Local->GearComparison.IsEnabled()
        ? EMythicInterfaceSound::Change : EMythicInterfaceSound::Back);
}

void UMythicCharacterPageWidget::OpenDropQuantityPanel() {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemInstanceGuid().IsValid() || Item->GetStacks() < 1
        || !InventoryModalLayer || IsMutationPending()) {
        return;
    }
    ActionSourceGuid = Item->GetItemInstanceGuid();
    ActionSourceSlotIndex = SlotVM->GetAbsoluteIndex();
    QuantityMaximum = Item->GetStacks();
    QuantityValue = QuantityMaximum;
    InventoryPageState = EInventoryPageState::Quantity;
    InventoryModalTitle->SetText(FText::Format(NSLOCTEXT("MythicInventory", "ConfirmDrop", "Drop {0}?"), SlotVM->GetItemName()));
    StackStepper->SetVisibility(QuantityMaximum > 1 ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (QuantityMaximum > 1) AdjustDropQuantity(0);
    ShowInventoryModal();
}

void UMythicCharacterPageWidget::AdjustDropQuantity(int32 Delta) {
    const int32 Previous = QuantityValue;
    QuantityValue = FMath::Clamp(QuantityValue + Delta, 1, QuantityMaximum);
    OneLess->SetRenderOpacity(QuantityValue > 1 ? 1.f : .45f);
    OneMore->SetRenderOpacity(QuantityValue < QuantityMaximum ? 1.f : .45f);
    if (Previous != QuantityValue) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
    InventoryModalBody->SetText(FText::Format(NSLOCTEXT("MythicInventory", "StackCount", "{0} of {1}"),
        FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
}

bool UMythicCharacterPageWidget::HasInventoryModal() const {
    return InventoryPageState == EInventoryPageState::Quantity;
}

void UMythicCharacterPageWidget::ShowInventoryModal() {
    ShowDetailsFor(nullptr);
    UMythicUIManagerSubsystem::Transition(InventoryModalLayer, ESlateVisibility::Visible);
    using Nav = EUINavigation;
    const auto Row = [](UWidget &Left, UWidget &Right) {
        for (const auto Direction : {Nav::Left, Nav::Right, Nav::Next, Nav::Previous}) {
            Left.SetNavigationRuleExplicit(Direction, &Right);
            Right.SetNavigationRuleExplicit(Direction, &Left);
        }
    };
    Row(*KeepStack, *DropStack);
    Row(*OneLess, *OneMore);
    for (const auto Direction : {Nav::Up, Nav::Down}) {
        if (QuantityMaximum > 1) {
            KeepStack->SetNavigationRuleExplicit(Direction, OneLess);
            DropStack->SetNavigationRuleExplicit(Direction, OneMore);
            OneLess->SetNavigationRuleExplicit(Direction, KeepStack);
            OneMore->SetNavigationRuleExplicit(Direction, DropStack);
        } else {
            KeepStack->SetNavigationRuleBase(Direction, EUINavigationRule::Stop);
            DropStack->SetNavigationRuleBase(Direction, EUINavigationRule::Stop);
        }
    }
    KeepStack->SetFocus();
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::HideInventoryModal() {
    UMythicUIManagerSubsystem::Transition(InventoryModalLayer, ESlateVisibility::Collapsed);
}

void UMythicCharacterPageWidget::CloseInventoryModal(bool bRestoreSourceSelection) {
    HideInventoryModal();
    ActiveTargetSlotIndex = INDEX_NONE;
    InventoryPageState = EInventoryPageState::Browsing;
    if (bRestoreSourceSelection) {
        if (ActionSourceGuid.IsValid()) SelectedItemGuid = ActionSourceGuid;
        if (SelectedItemGuid.IsValid()) ScheduleRestoreSelection(true);
        else if (auto *Bag = NativeGetDesiredFocusTarget()) Bag->SetFocus();
    }
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ResolveActiveEquipmentTarget();
    RefreshDetailsForSelection();
    SetFeedback(FText::GetEmpty());
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::SetFeedback(const FText &Message, bool bIsError) {
    if (!InventoryFeedback) {
        return;
    }
    FTSTicker::RemoveTicker(FeedbackLifetime);
    FeedbackLifetime.Reset();
    if (Message.IsEmpty()) {
        UMythicUIManagerSubsystem::Transition(InventoryFeedback, ESlateVisibility::Collapsed);
        return;
    }
    InventoryFeedback->SetText(Message);
    InventoryFeedback->SetColorAndOpacity(FSlateColor(
        bIsError ? FMythicUIStyle::Get().Negative : FMythicUIStyle::Get().InkSubtle));
    UMythicUIManagerSubsystem::Transition(InventoryFeedback, ESlateVisibility::HitTestInvisible);
    // Inventory may be paused. Expire the receipt on the same real-time clock as its fade.
    FeedbackLifetime = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float) {
        FeedbackLifetime.Reset();
        UMythicUIManagerSubsystem::Transition(InventoryFeedback, ESlateVisibility::Collapsed);
        return false;
    }), FMythicUIStyle::Get().RefusalSeconds);
}

void UMythicCharacterPageWidget::BeginMoveTargetSelection() {
    if (IsMutationPending()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "RequestAlreadyPending", "Finish syncing the current inventory change first."));
        return;
    }
    FMythicInventorySourceLocator Source;
    if (!BuildSourceLocator(Source)) {
        SetFeedback(NSLOCTEXT("MythicInventory", "InvalidMoveSource", "That item is no longer available."), true);
        return;
    }
    ActionSourceGuid = Source.ExpectedItem->GetItemInstanceGuid();
    ActionSourceSlotIndex = Source.SlotIndex;
    ActiveTargetSlotIndex = INDEX_NONE;
    InventoryPageState = EInventoryPageState::MoveTarget;
    HideInventoryModal();
    if (UWidget *SourceWidget = NativeGetDesiredFocusTarget()) SourceWidget->SetFocus();
    SetFeedback(NSLOCTEXT(
        "MythicInventory", "ChooseMoveTarget",
        "Choose a destination"));
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::ConfirmMoveTarget() {
    if (InventoryPageState == EInventoryPageState::MoveTarget && ActiveTargetSlotIndex != INDEX_NONE) {
        SubmitMoveToSlot(ActiveTargetSlotIndex);
    }
}

void UMythicCharacterPageWidget::ExecuteInventoryUICommand(EMythicInventoryUICommand Command) {
    if (!HasInventoryModal()) return;
    UItemSlotVM *Source = GetSelectedSlot();
    if (ActionSourceGuid.IsValid() && (!Source || Source->GetAbsoluteIndex() != ActionSourceSlotIndex
        || (InventoryPageState == EInventoryPageState::Quantity
            && (!Source->TryGetItemInstance() || Source->TryGetItemInstance()->GetStacks() != QuantityMaximum)))) {
        CloseInventoryModal();
        SetFeedback(NSLOCTEXT("MythicInventory", "SlotChanged", "Item changed"), true);
        return;
    }
    switch (Command) {
    case EMythicInventoryUICommand::QuantityDecrease:
        AdjustDropQuantity(-1);
        break;
    case EMythicInventoryUICommand::QuantityIncrease:
        AdjustDropQuantity(1);
        break;
    case EMythicInventoryUICommand::QuantityDecreaseLarge:
        AdjustDropQuantity(-10);
        break;
    case EMythicInventoryUICommand::QuantityIncreaseLarge:
        AdjustDropQuantity(10);
        break;
    case EMythicInventoryUICommand::ConfirmQuantity:
        SubmitDrop(QuantityValue);
        break;
    case EMythicInventoryUICommand::Cancel:
        CloseInventoryModal(true);
        break;
    }
}

bool UMythicCharacterPageWidget::CanDragTo(const FMythicInventorySourceLocator &Source, int32 Destination) const {
    if (!IsActivated() || (!IsFitting() && InventoryPageState != EInventoryPageState::Browsing) || IsMutationPending()
        || !Source.IsStructurallyValid() || Source.Inventory != GetInventoryComponent()) return false;
    if (IsGemTarget(Source, Destination)) return CanPlaceStone(Source, Destination);
    if (IsFitting()) return false;
    if (Destination == INDEX_NONE) {
        const auto *VM = BoundInventoryVM.Get();
        const auto *Entry = VM && IsValid(Source.ExpectedItem)
            ? VM->FindSlotByItemGuid(Source.ExpectedItem->GetItemInstanceGuid()) : nullptr;
        return Entry && Entry->GetAbsoluteIndex() == Source.SlotIndex
            && Source.ExpectedItem->GetStacks() == Source.ExpectedQuantity && CanDropOrMarkJunk(Entry, Source.Inventory);
    }
    FMythicInventoryTargetLocator Target;
    return BuildTargetLocator(Destination, Target)
        && Source.Inventory->ValidatePlayerMoveItem(Source, Target) == EMythicInventoryActionResult::Succeeded;
}

void UMythicCharacterPageWidget::DropOnSlot(const FMythicInventorySourceLocator &Source, int32 TargetSlotIndex) {
    if (!IsActivated() || IsMutationPending() || (!IsFitting() && InventoryPageState != EInventoryPageState::Browsing)
        || Source.SlotIndex == TargetSlotIndex) return;
    if (!Source.IsStructurallyValid() || Source.Inventory != GetInventoryComponent()
        || Source.Inventory->GetItem(Source.SlotIndex) != Source.ExpectedItem
        || !IsValid(Source.ExpectedItem) || Source.ExpectedItem->GetStacks() != Source.ExpectedQuantity) {
        SetFeedback(NSLOCTEXT("MythicInventory", "DragChanged", "That stack changed. Choose it again."), true);
        return;
    }
    if (IsGemTarget(Source, TargetSlotIndex)) return DropStone(Source, TargetSlotIndex);
    if (IsFitting()) return;
    SetKitFocus(false);
    SelectedItemGuid = Source.ExpectedItem->GetItemInstanceGuid();
    LastSelectedSlotIndex = Source.SlotIndex;
    if (!CanDragTo(Source, TargetSlotIndex)) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        ScheduleRestoreSelection(false);
        return;
    }
    if (TargetSlotIndex == INDEX_NONE) OpenDropQuantityPanel();
    else SubmitMoveToSlot(TargetSlotIndex);
}

void UMythicCharacterPageWidget::SubmitMoveToSlot(int32 TargetSlotIndex) {
    FText RejectionReason;
    if (!CanMoveSelectionToSlot(TargetSlotIndex, &RejectionReason)) {
        SetFeedback(RejectionReason, true);
        return;
    }
    FMythicInventorySourceLocator Source;
    FMythicInventoryTargetLocator Target;
    if (!BuildSourceLocator(Source) || !BuildTargetLocator(TargetSlotIndex, Target)
        || Source.SlotIndex == Target.SlotIndex) {
        SetFeedback(NSLOCTEXT("MythicInventory", "MoveTargetChanged", "The source or destination changed. Choose again."), true);
        return;
    }
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    HandleSubmittedRequest(PC ? PC->SubmitInventoryMove(Source, Target) : 0);
}

void UMythicCharacterPageWidget::SubmitUse() {
    FMythicInventorySourceLocator Source;
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !PC) {
        SetFeedback(NSLOCTEXT("MythicInventory", "UseSourceChanged", "That item is no longer available."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventoryUse(Source));
}

void UMythicCharacterPageWidget::SubmitDrop(int32 Quantity) {
    FMythicInventorySourceLocator Source;
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !PC || Quantity < 1 || Quantity > Source.ExpectedQuantity) {
        SetFeedback(NSLOCTEXT("MythicInventory", "DropSourceChanged", "The item changed. Try dropping it again."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventoryDropQuantity(Source, Quantity));
}

void UMythicCharacterPageWidget::SubmitSetJunk() {
    FMythicInventorySourceLocator Source;
    UItemSlotVM *SlotVM = GetSelectedSlot();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !SlotVM || !PC) {
        SetFeedback(NSLOCTEXT("MythicInventory", "JunkSourceChanged", "That item is no longer available."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventorySetJunk(
        Source, !SlotVM->GetIsManuallyMarkedJunk()));
}

void UMythicCharacterPageWidget::HandleSubmittedRequest(const int64 RequestId) {
    if (RequestId <= 0) {
        SetFeedback(
            IsMutationPending()
                ? NSLOCTEXT("MythicInventory", "RequestAlreadyPending", "Finish syncing the current inventory change first.")
                : NSLOCTEXT("MythicInventory", "RequestNotSent", "The inventory request could not be sent."),
            true);
        RefreshInventoryActionBar();
        return;
    }

    InventoryPageState = EInventoryPageState::Browsing;
    HideInventoryModal();
    ScheduleRestoreSelection(true);
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::HandleInventorySlotUpdated(const int32 SlotIndex) {
    (void)SlotIndex;
    ScheduleRestoreSelection();
}

void UMythicCharacterPageWidget::HandleInventoryInteractionFeedback(
    const FText &Message,
    const bool bIsError) {
    SetFeedback(Message, bIsError);
}

void UMythicCharacterPageWidget::HandleInventoryPendingChanged(
    const bool bPending,
    const FMythicInventoryActionSubmission &Submission) {
    (void)bPending;
    (void)Submission;
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::HandleInventoryActionReceipt(
    const FMythicInventoryActionReceipt &Receipt) {
    if (Receipt.Action == EMythicInventoryAction::Sort && Receipt.WasSuccessful()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "SortComplete", "Sorted"));
    }
    InventoryPageState = EInventoryPageState::Browsing;
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ScheduleRestoreSelection(true);
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::BuildDetailsCard() {
    if (DetailsCard || !DetailsHost || !ItemDetailsClass) {
        return;
    }

    if (!GetOwningLocalPlayer()) {
        return;
    }

    DetailsCard = CharacterPool.GetOrCreateInstance<UMythicItemDetailsWidget>(ItemDetailsClass);
    if (!DetailsCard) {
        return;
    }

    if (auto *Cell = Cast<UVerticalBoxSlot>(DetailsHost->AddChild(DetailsCard))) {
        Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }
    DetailsCard->SetVisibility(ESlateVisibility::Collapsed);
    DetailsCard->OnReadingChanged.BindUObject(this, &ThisClass::RefreshInventoryActionBar);
    DetailsCard->OnLastSocketFilled.BindWeakLambda(this, [this] {
        if (IsActivated() && !bKitFocus && InventoryPageState == EInventoryPageState::Browsing &&
            DisplayedDetailsSlot.IsValid() && DisplayedDetailsSlot.Get() == GetSelectedSlot()) ScheduleRestoreSelection(true);
    });
    if (auto *Row = DetailsCard->GetSocketRow()) Row->OnChoose.BindUObject(this, &ThisClass::ChooseWell);
    DetailsSurface = DetailsHost->GetParent();
    if (!DetailsSurface) {
        DetailsSurface = DetailsHost.Get();
    }
    DetailsSurface->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicCharacterPageWidget::ShowDetailsFor(UObject *SlotVM) {
    UItemSlotVM *SelectedSlot = bKitFocus ? nullptr : Cast<UItemSlotVM>(SlotVM);
    // Focus can move to an empty row while action selection still names the last occupied row.
    // Later inventory refreshes must follow the actual navigation owner, just like pointer previews.
    if (SelectedSlot && InventoryPageState == EInventoryPageState::Browsing && bDetailsFromNavigation
        && NavigatedDetailsSlot.Get() != SelectedSlot) SelectedSlot = nullptr;
    // Inventory actions retain their selected GUID after a pointer preview is dismissed. A receipt or
    // deferred selection restore must not reopen the card merely because that action selection still exists.
    if (SelectedSlot && InventoryPageState == EInventoryPageState::Browsing && !bDetailsFromNavigation
        && HoveredDetailsSlot.Get() != SelectedSlot
        && !(SelectedSlot->TryGetItemInstance() && PinnedDetailsGuid == SelectedSlot->TryGetItemInstance()->GetItemInstanceGuid())
        && !(DisplayedDetailsSlot.Get() == SelectedSlot && (IsPointerOverDetails() || OnSocketPath()))) SelectedSlot = nullptr;
    UMythicItemInstance *SelectedItem = SelectedSlot
        ? SelectedSlot->TryGetItemInstance() : nullptr;
    const bool bHasItem = SelectedItem && DetailsCard && (InventoryPageState == EInventoryPageState::Browsing || IsFitting());
    if (!bHasItem) {
        DisplayedDetailsSlot.Reset();
        if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) Pack->HighlightEquipment({});
        if (DetailsSurface) {
            UMythicUIManagerSubsystem::Transition(DetailsSurface, ESlateVisibility::Collapsed,
                FSimpleDelegate::CreateUObject(this, &ThisClass::ClearDetailsSource));
        } else {
            ClearDetailsSource();
        }
        return;
    }
    UMythicUIManagerSubsystem::Transition(DetailsSurface, ESlateVisibility::SelfHitTestInvisible);
    DetailsCard->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    if (UMVVMView *View = UMVVMSubsystem::GetViewFromUserWidget(DetailsCard); View && View->GetViewClass()) {
        const FName SlotSource = UItemSlotVM::StaticClass()->GetFName();
        if (View->GetViewModel(SlotSource).GetObject() != SelectedSlot) {
            View->SetViewModel(SlotSource, TScriptInterface<INotifyFieldValueChanged>(SelectedSlot));
        }
    }
    FMythicItemDetailsComparisonContext Context;
    Context.FittingHost = GemHost.ExpectedItem.Get();
    if (const auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer()); Local && Local->GearComparison.IsEnabled() && !IsFitting()) {
        const auto Occupied = ComparisonSlots(SelectedSlot);
        const int32 Target = Local->GearComparison.Resolve(Occupied);
        FMythicInventorySlotEntry Entry;
        auto *Inventory = GetInventoryComponent();
        if (Target != INDEX_NONE && Inventory && Inventory->GetSlotEntry(Target, Entry) && Entry.SlottedItemInstance) {
            Context.bComparisonActive = true;
            Context.bTargetEmpty = false;
            Context.TargetSlotIndex = Target;
            Context.bCanCycleTarget = Occupied.Num() > 1;
            Context.TargetLabel = GetSlotDisplayName(Target);
            Context.BaselineItem = Entry.SlottedItemInstance;
            Context.ExpectedBaselineGuid = Entry.SlottedItemInstance->GetItemInstanceGuid();
        }
    }
    DisplayedDetailsSlot = SelectedSlot;
    DetailsCard->PresentItemStatSections(SelectedItem, Context);
    if (UWidget *Socket = DetailsCard->FirstSocket(); !IsFitting() && Socket && SelectedList.IsValid()) {
        Socket->SetNavigationRuleExplicit(EUINavigation::Left, SelectedList.Get());
    }
}

void UMythicCharacterPageWidget::ClearDetailsSource() {
    if (!DetailsCard) return;
    if (UMVVMView *View = UMVVMSubsystem::GetViewFromUserWidget(DetailsCard); View && View->GetViewClass()) {
        const FName SlotSource = UItemSlotVM::StaticClass()->GetFName();
        if (View->GetViewModel(SlotSource).GetObject()) {
            View->SetViewModel(SlotSource, TScriptInterface<INotifyFieldValueChanged>());
        }
    }
    DetailsCard->ClearPresentedItem();
    DetailsCard->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicCharacterPageWidget::RefreshDetailsForSelection() {
    ShowDetailsFor(GetSelectedSlot());
}

UMythicHUDLayout *UMythicCharacterPageWidget::FindHUDLayout() const {
    if (auto *Cached = Lender.Get()) return Cached;
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    return Player ? Player->FindLocalHUDLayout() : nullptr;
}

void UMythicCharacterPageWidget::ConnectInventoryFooter(UWidget *Bag) {
    RestoreInventoryFooterNavigation();
    if (!Bag || !MoveButton) return;
    const auto Connect = [this](UWidget *From, UWidget *To) {
        if (!From || !To) return;
        BorrowedFooterDownRules.Add(From, From->Navigation ? From->Navigation->Down : FWidgetNavigationData{});
        From->SetNavigationRuleExplicit(EUINavigation::Down, To);
    };
    auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    if (Pack && FieldKit && FieldKit->AbilityFocus() && FieldKit->RuneFocus()) {
        Connect(Bag, FieldKit->AbilityFocus());
    } else {
        Connect(Bag, MoveButton);
    }
    MoveButton->SetNavigationRuleExplicit(EUINavigation::Up, Bag);
}

void UMythicCharacterPageWidget::RestoreInventoryFooterNavigation() {
    for (const auto &Entry : BorrowedFooterDownRules) {
        if (UWidget *List = Entry.Key.Get(); List && List->Navigation) {
            List->Navigation->Down = Entry.Value;
            List->BuildNavigation();
        }
    }
    BorrowedFooterDownRules.Reset();
    if (MoveButton) MoveButton->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
}

void UMythicCharacterPageWidget::BorrowInventory() {
    if (!InventoryHost || BorrowedInventory.IsValid()) {
        return;
    }

    UMythicHUDLayout *Layout = FindHUDLayout();
    if (!Layout) {
        return;
    }

    UWidget *Inventory = Layout->BorrowInventoryWidget();
    if (!Inventory) {
        return;
    }

    Lender = Layout;
    BorrowedInventory = Inventory;

    UCommonActivatableWidget *Activatable = Cast<UCommonActivatableWidget>(Inventory);

    if (Activatable) {
        Activatable->DeactivateWidget();
    }

    if (UPanelSlot *Added = InventoryHost->AddChild(Inventory)) {
        if (UVerticalBoxSlot *V = Cast<UVerticalBoxSlot>(Added)) {
            V->SetHorizontalAlignment(HAlign_Fill);
            V->SetVerticalAlignment(VAlign_Fill);
            V->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        }
    }

    Inventory->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    BindBagViewModel();

    if (auto *Pack = Cast<UMythicBackpackWidget>(Inventory)) {
        Pack->Present();
        if (FieldKit) {
            FieldKit->OnChanged.BindUObject(this, &ThisClass::KitChanged);
            FieldKit->OnCustomize.BindUObject(this, &ThisClass::OpenAppearance);
            FieldKit->Present(*Pack, TDelegate<bool(UMythicLoadoutChoice *)>::CreateUObject(this, &ThisClass::DeferPointer));
        }
        ConnectInventoryFooter(Pack->GetPackGrid());
        Pack->OnMove.BindUObject(this, &ThisClass::DropOnSlot);
        Pack->OnActivateItem.BindUObject(this, &ThisClass::ActivateItem);
        Pack->OnCheckMove.BindUObject(this, &ThisClass::CanDragTo);
        Pack->OnStepCategory.BindUObject(this, &ThisClass::CycleBagCategory);
        Pack->OnChooseCategory.BindUObject(this, &ThisClass::BrowseCategory);
        Pack->OnCategoryFocusChanged.BindWeakLambda(this, [this] {
            if (IsActivated()) RefreshInventoryActionBar();
        });
    }
    if (Activatable && GetOwningLocalPlayer()) {
        Activatable->ActivateWidget();
    }
}

void UMythicCharacterPageWidget::ReturnInventory() {
    ShowDetailsFor(nullptr);
    if (FieldKit) FieldKit->Disconnect();
    bKitFocus = false;
    RestoreInventoryFooterNavigation();
    UWidget *Inventory = BorrowedInventory.Get();
    BorrowedInventory.Reset();
    BoundInventoryVM.Reset();
    if (!Inventory) return;
    if (auto *Pack = Cast<UMythicBackpackWidget>(Inventory)) {
        Pack->OnMove.Unbind();
        Pack->OnActivateItem.Unbind();
        Pack->OnCheckMove.Unbind();
        Pack->HighlightEquipment({});
        Pack->OnStepCategory.Unbind();
        Pack->OnChooseCategory.Unbind();
        Pack->GetAccessories()->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Escape);
    }

    if (UCommonActivatableWidget *Activatable = Cast<UCommonActivatableWidget>(Inventory)) {
        Activatable->DeactivateWidget();
    }
    if (InventoryHost) InventoryHost->RemoveChild(Inventory);
    if (UMythicHUDLayout *Layout = Lender.Get()) {
        Layout->ReturnInventoryWidget(Inventory);
    }
}

void UMythicCharacterPageWidget::BindBagViewModel(UInventoryVM *PreferredVM) {
    if (BoundInventoryVM.IsValid()) return;
    const auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    BoundInventoryVM = PreferredVM ? PreferredVM : (Pack ? Pack->GetInventory() : nullptr);
}

void UMythicCharacterPageWidget::BrowseCategory() {
    if (InventoryPageState != EInventoryPageState::Browsing) return;
    SetKitFocus(false);
    PinnedDetailsGuid.Invalidate();
    SelectedItemGuid.Invalidate();
    LastSelectedSlotIndex = INDEX_NONE;
    HoveredDetailsSlot.Reset();
    HoveredItemGuid.Invalidate();
    NavigatedDetailsSlot.Reset();
    bDetailsFromNavigation = false;
    ClearOtherListSelections(nullptr);
    if (auto *VM = BoundInventoryVM.Get(); VM && VM->SelectionVM) VM->SelectionVM->SetSelectedSlotVM(nullptr);
    ShowDetailsFor(nullptr);
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::CycleBagCategory(int32 Direction) {
    if (InventoryPageState == EInventoryPageState::Quantity && QuantityMaximum > 1) {
        ExecuteInventoryUICommand(Direction < 0 ? EMythicInventoryUICommand::QuantityDecreaseLarge
                                              : EMythicInventoryUICommand::QuantityIncreaseLarge);
    } else if (InventoryPageState == EInventoryPageState::Browsing) {
        SetKitFocus(false);
        if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) Pack->CycleCategory(Direction);
    }
}

void UMythicCharacterPageWidget::OpenAppearance() {
    if (IsFitting()) return;
    if (IsMutationPending() || !GetOwningPlayer()) return;
    CloseInventoryModal(false);
    if (!AppearanceEditor && AppearanceClass) {
        AppearanceEditor = CharacterPool.GetOrCreateInstance<UMythicAppearanceWidget>(AppearanceClass);
    }
    if (AppearanceEditor) AppearanceEditor->Open(this, FieldKit ? FieldKit->EditFocus() : nullptr);
}
