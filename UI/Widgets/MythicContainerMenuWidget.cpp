#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "CommonTextBlock.h"
#include "CommonUIExtensions.h"
#include "UI/HUD/MythicHudNotice.h"

#include "Components/TextBlock.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/TileView.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "CommonInputSubsystem.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Sockets/MythicSocketComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/InputSettings.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/MythicTags_Inventory.h"
#include "InputAction.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Misc/App.h"
#include "UI/MythicUIStyle.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "TimerManager.h"

void UMythicContainerMenuWidget::SelectListRow(UListView &List, int32 Index) {
    List.SetSelectedIndex(Index);
    // Navigation alone can focus a recycled tile without changing which action will run.
    List.NavigateToIndex(Index);
}

void UMythicContainerMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (ReceiptLine) {
        UMythicUIManagerSubsystem::CancelTransition(ReceiptLine);
        ReceiptLine->SetVisibility(ESlateVisibility::Collapsed);
    }
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    UMythicContainerInventory *Opened = Player ? Player->GetOpenContainer() : nullptr;
    if (!Opened) {
        DeactivateWidget();
        return;
    }
    Container = Opened;
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
        const auto &Visit = Player->GetContainerVisit();
        if (Visit.Attendant.IsValid()) {
            Local->FrameConversation(*this, Visit.Anchor + FVector::UpVector * FMythicUIStyle::Get().CounterHeight, Visit.Attendant);
        } else {
            Local->FrameCharacter(*this);
        }
    }
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    Patron = Player;
    VisitNumber = Player->GetContainerVisit().Number;
    Player->OnContainerVisitChanged.AddUObject(this, &ThisClass::VisitChanged);
    Watch(Opened);
    for (UMythicInventoryComponent *Inventory : Player->GetInventoryView()) {
        Watch(Inventory);
    }
    BorrowPack();
    AcceptBinding = BindKey(ICommonInputModule::GetSettings().GetEnhancedInputClickAction(), &ThisClass::AcceptSelection);
    if (InspectAction && InspectCard && Counter && Inspection) {
        InspectBinding = BindKey(InspectAction.Get(), &ThisClass::Inspect);
        Inspection->SetVisibility(ESlateVisibility::Collapsed);
    }
    InteractBinding = BindKey(CounterAction, &ThisClass::InteractSelection);
    Refresh();
}

FUIActionBindingHandle UMythicContainerMenuWidget::BindKey(const UInputAction *Action, FSimpleDelegate Press, bool bShowInBar) {
    if (!Action) return {};
    FBindUIActionArgs Args(Action, bShowInBar, MoveTemp(Press));
    Args.InputMode = ECommonInputMode::Menu;
    return RegisterUIActionBinding(Args);
}

void UMythicContainerMenuWidget::SetLists(std::initializer_list<UListView *> InLists) {
    for (UListView *List : InLists) {
        Lists.Add(List);
        List->OnItemSelectionChanged().AddUObject(this, &ThisClass::HandleItemSelected, List);
        List->OnItemIsHoveredChanged().AddUObject(this, &ThisClass::HandleRowHover, List);
    }
}

void UMythicContainerMenuWidget::ConnectCollection(UListView &List, UTextBlock &Empty) {
    if (!CollectionBar) return;
    EmptyCollection = Empty.GetText();
    CollectionBar->Connect(List, nullptr, VendorShelf != nullptr);
    CollectionBar->OnFilterChanged.BindWeakLambda(this, [this, &List, &Empty] {
        if (!IsActivated() || !GetContainer()) return;
        ShowCollection(List, Empty, true);
        ShowSelection();
    });
    CollectionBar->OnControlsFocusChanged.BindWeakLambda(this, [this] {
        if (IsActivated() && GetContainer()) UpdateCommands();
    });
    CollectionBar->PageSource.BindWeakLambda(this, [this, &List]() -> UListView * {
        if (!IsActivated() || IsInspecting() || ReviewedHost.IsValid()) return nullptr;
        if (!CurrentList || CollectionBar->HasControlsFocus() || IsInPack() || IsEquipment()) return &List;
        return CurrentList;
    });
}

void UMythicContainerMenuWidget::ShowCollection(UListView &List, UTextBlock &Empty, bool bFilterChanged) {
    Empty.SetText(CollectionBar->IsFiltered()
        ? NSLOCTEXT("MythicCollection", "NoResults", "No matches. Clear the filters to see everything.")
        : EmptyCollection);
    const auto &Results = CollectionBar->Matches();
    if (!bFilterChanged) {
        ShowRows(List, Empty, Results);
        return;
    }
    auto *Preferred = CollectionBar->PreviousChoice();
    List.SetListItems(Results);
    if (!IsIn(List)) {
        if (CurrentList) CurrentList->ClearSelection();
        CurrentList = &List;
    }
    KeepPlace(List, Empty, INDEX_NONE);
    if (!Results.IsEmpty()) CollectionBar->Reveal(Preferred ? Preferred : Results[0]);
}

void UMythicContainerMenuWidget::BorrowPack() {
    if (!PackHost || BorrowedBackpack.IsValid() || Lists.IsEmpty()) return;
    if (!NeedsPack()) {
        PackHost->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    auto *Layout = Patron->FindLocalHUDLayout();
    if (!Layout) return;
    UWidget *Borrowed = Layout->BorrowInventoryWidget();
    auto *Widget = Cast<UMythicBackpackWidget>(Borrowed);
    if (!Widget) {
        if (Borrowed) Layout->ReturnInventoryWidget(Borrowed);
        PackHost->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    Lender = Layout;
    BorrowedBackpack = Widget;
    PackHost->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    PackHost->AddChild(Widget);
    Widget->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    Widget->Present();
    UListView *Grid = Widget->GetPackGrid();
    FCustomWidgetNavigationDelegate ToCounter;
    ToCounter.BindDynamic(this, &ThisClass::ReturnToCounter);
    Widget->GetAccessories()->SetNavigationRuleCustom(EUINavigation::Right, ToCounter);
    if (VendorShelf) {
        if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
            const auto *Lane = CastChecked<UHorizontalBoxSlot>(PackHost->GetParent()->Slot);
            Local->AlignMenuView(*this, Lane->GetSize().Value * Widget->WearerCentre());
        }
    }
    Grid->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
    FCustomWidgetNavigationDelegate ToPack;
    ToPack.BindDynamic(this, &ThisClass::VisitPockets);
    for (UListView *List : Lists) {
        List->SetNavigationRuleCustom(EUINavigation::Left, ToPack);
    }
    for (UTileView *List : Widget->GetSlotViews()) {
        List->OnItemSelectionChanged().AddUObject(this, &ThisClass::HandleItemSelected, static_cast<UListView *>(List));
        List->OnItemIsHoveredChanged().AddUObject(this, &ThisClass::HandleRowHover, static_cast<UListView *>(List));
        Lists.Add(List);
    }
    Widget->ActivateWidget();
    Widget->OnChooseCategory.BindUObject(this, &ThisClass::EnterCategory);
    Widget->OnPocketReplaced.BindWeakLambda(this, [this] {
        if (!IsActivated() || !IsInPack()) return;
        ProtectReplacement();
        UpdateCommands();
    });
    Widget->OnCategoryFocusChanged.BindWeakLambda(this, [this] {
        if (IsActivated() && GetContainer()) UpdateCommands();
    });
    Widget->OnActivateItem.BindWeakLambda(this, [this](UItemSlotVM *Entry) {
        if (IsInPack()) ClickRow(Entry);
    });
}

UMythicItemInstance *UMythicContainerMenuWidget::SelectedItem() const {
    const auto *Selected = Cast<UItemSlotVM>(GetSelectedRow());
    return Selected ? Selected->TryGetItemInstance() : nullptr;
}

FText UMythicContainerMenuWidget::InspectionSource() const {
    if (IsEquipment()) return NSLOCTEXT("MythicItems", "EquippedSource", "Equipped");
    return IsInPack() ? FText() : GetContainer()->GetPlaceName();
}

void UMythicContainerMenuWidget::Inspect() {
    if (QuotedFee || IsClosingInspection() || HasCategoryFocus() || (CollectionBar && CollectionBar->HasControlsFocus())) return;
    if (!IsActivated() || !InspectCard || !GetContainer() || !GetPatron()) return;
    const auto *Item = SelectedItem();
    if (!IsValid(Item)) return;
    auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    if (!Local) return;
    auto &Choice = Local->GearComparison;
    if (VendorShelf) {
        if (OccupiedTargets.IsEmpty()) return;
        Choice.Advance(OccupiedTargets);
        UpdateInspection();
        UpdateCommands();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
        return;
    }
    const bool bWasOpen = InspectedItem.IsValid();
    auto &Timers = GetWorld()->GetTimerManager();
    if (!bWasOpen && !Replacement.IsValid() && Timers.IsTimerActive(ReceiptTimer)) {
        Timers.ClearTimer(ReceiptTimer);
        HideReceipt();
    }
    const bool bCycle = !OccupiedTargets.IsEmpty() && (bWasOpen || !Choice.IsEnabled());
    if (bCycle) Choice.Advance(OccupiedTargets);
    if (!bWasOpen || (bCycle && Choice.IsEnabled())) {
        InspectedItem = Item->GetItemInstanceGuid();
        DismissedPreview.Invalidate();
        if (IsInspecting() && !bWasOpen) {
            UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this]() {
                if (IsActivated() && IsInspecting()) InspectCard->SetUserFocus(GetOwningPlayer());
            }));
        }
        UMythicInterfaceAudioSubsystem::Respond(this, bWasOpen ? EMythicInterfaceSound::Change : EMythicInterfaceSound::Open);
    } else {
        CloseInspection();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    }
    UpdateInspection();
    UpdateCommands();
}

void UMythicContainerMenuWidget::CloseInspection() {
    ReviewedHost.Invalidate();
    if (!InspectedItem.IsValid()) return;
    if (!VendorShelf && (IsInPack() || IsEquipment())) DismissedPreview = InspectedItem;
    InspectedItem.Invalidate();
    UMythicUIManagerSubsystem::Transition(Inspection, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateWeakLambda(this, [this] {
            InspectCard->ClearPresentedItem();
            if (!VendorShelf && IsActivated() && AcceptBinding.IsValid() && GetContainer()) UpdateCommands();
        }));
    if (VendorShelf) return FrameOffer(false);
    UMythicUIManagerSubsystem::Transition(Counter, ESlateVisibility::SelfHitTestInvisible);
    if (IsActivated() && !IsInPack() && !IsEquipment() && CurrentList) {
        CurrentList->SetUserFocus(GetOwningPlayer());
    }
}

FReply UMythicContainerMenuWidget::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (CollectionBar && CollectionBar->PreviewShortcut(Event)) return FReply::Handled();
    const auto Direction = FSlateApplication::Get().GetNavigationDirectionFromKey(Event);
    if (Direction == EUINavigation::Down && HasCategoryFocus() && !IsCounterCovered()) {
        BorrowedBackpack->OpenCategory(true);
        return FReply::Handled();
    }
    if ((IsInPack() || IsEquipment()) && !IsCounterCovered() &&
        (CurrentList->HasAnyUserFocus() || CurrentList->HasFocusedDescendants())) {
        using EStep = UMythicBackpackWidget::ECounterStep;
        const auto Step = BorrowedBackpack->NavigateAtCounter(*CurrentList, Direction);
        if (Step == EStep::Stock) {
            if (PackNeighbour()->GetNumItems()) ReturnToCounter(Direction);
            else if (auto *Empty = CollectionBar ? CollectionBar->EmptyTarget() : nullptr) Empty->SetUserFocus(GetOwningPlayer());
            return FReply::Handled();
        }
        if (Step == EStep::Categories) {
            CurrentList->ClearSelection();
            EnterCategory();
            BorrowedBackpack->GetCategories()->SetUserFocus(GetOwningPlayer());
            return FReply::Handled();
        }
        if (Step == EStep::Handled) return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

void UMythicContainerMenuWidget::VisitChanged() {
    const auto *Player = GetPatron();
    if (!Player || Player->GetContainerVisit().Number != VisitNumber) {
        // Another visit may need the same backpack next tick.
        DeactivateWidget();
        return;
    }
    LeaveCounter();
}

void UMythicContainerMenuWidget::LeaveCounter() {
    if (!LeavingCounter.IsNone() || !IsActivated()) return;
    LeavingCounter = UCommonUIExtensions::SuspendInputForPlayer(GetOwningLocalPlayer(), TEXT("LeavingCounter"));
    if (UWorld *World = GetWorld()) World->GetTimerManager().ClearTimer(PendingRefresh);
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::DeactivateWidget));
}

bool UMythicContainerMenuWidget::NativeOnHandleBackAction() {
    if (!LeavingCounter.IsNone()) return true;
    if (QuotedFee) {
        if (!PendingRecovery.IsValid()) {
            LeaveRecovery();
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
        }
        return true;
    }
    if (!InspectedItem.IsValid() || VendorShelf) {
        if (CollectionBar && CollectionBar->HandleBack()) return true;
        LeaveCounter();
        return true;
    }
    CloseInspection();
    UpdateInspection();
    UpdateCommands();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    return true;
}

FReply UMythicContainerMenuWidget::NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) {
    if (InspectedItem.IsValid() && Event.GetKey() == EKeys::Gamepad_RightY && FMath::Abs(Event.GetAnalogValue()) > FMythicUIStyle::Get().DetailStickThreshold &&
        InspectCard->ScrollDetailsBy(-Event.GetAnalogValue() * FMythicUIStyle::Get().DetailScrollSpeed * float(FApp::GetDeltaTime()))) {
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

void UMythicContainerMenuWidget::UpdateInspection() {
    if (!InspectBinding.IsValid()) return;
    auto *Item = GetContainer() && GetPatron() ? SelectedItem() : nullptr;
    const bool bAvailable = IsValid(Item) && IsValid(Item->GetItemDefinition());
    OccupiedTargets.Reset();
    if (QuotedFee && (RecoveryItem.Get() != Item || !bAvailable) && !PendingRecovery.IsValid()) return LeaveRecovery();
    auto *Pack = BorrowedBackpack.Get();
    if (!bAvailable) {
        if (Pack) Pack->HighlightEquipment({});
        CloseInspection();
        return;
    }
    auto *Inventory = GetPatron()->GetInventoryComponent();
    TArray<int32, TInlineAllocator<4>> Fits;
    if (!IsEquipment() && Inventory && Item->GetItemDefinition()->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT)) {
        const auto &All = Inventory->GetAllSlots();
        for (int32 Index = 0; Index < All.Num(); ++Index) {
            const auto &Entry = All[Index];
            if (!Entry.IsGearSlot() || !Entry.bCanPlayerPut || Entry.SlottedItemInstance == Item
                || !Inventory->CanSlotAcceptItem(Index, Item, true, Item)) continue;
            Fits.Add(Index);
            if (Entry.SlottedItemInstance) OccupiedTargets.Add(Index);
        }
    }
    if (Pack) Pack->HighlightEquipment(Fits);
    InspectBinding.SetDisplayName(!OccupiedTargets.IsEmpty() ? NSLOCTEXT("MythicInventory", "ShowComparison", "Show Comparison")
                                                            : NSLOCTEXT("MythicItems", "Inspect", "Inspect"));
    const auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    if (!Local) return;
    const auto &Choice = Local->GearComparison;
    const auto Id = Item->GetItemInstanceGuid();
    if (DismissedPreview != Id) DismissedPreview.Invalidate();
    if (ReviewedHost != Id) ReviewedHost.Invalidate();
    const int32 Target = Choice.Resolve(OccupiedTargets);
    if (VendorShelf || (IsInPack() && Target != INDEX_NONE && !DismissedPreview.IsValid())) {
        InspectedItem = Id;
    } else if (InspectedItem != Id && !QuotedFee) {
        return CloseInspection();
    }
    if (!InspectedItem.IsValid()) return;
    if (!VendorShelf) UMythicUIManagerSubsystem::Transition(Counter, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Inspection, ESlateVisibility::SelfHitTestInvisible);
    InspectCard->SetInspectionSource(QuotedFee ? NSLOCTEXT("MythicItems", "PickSocket", "Choose a socket") : InspectionSource(),
        QuotedFee ? 0 : GetInspectionPrice(), QuotedFee ? FText() : InspectionStock());
    FMythicItemDetailsComparisonContext Context;
    if (Inventory && Target != INDEX_NONE) {
        Context.TargetSlotIndex = Target;
        const auto &Entry = Inventory->GetAllSlots()[Target];
        Context.TargetLabel = FMythicItemFacts::SlotLabel(*Inventory, Target);
        Context.BaselineItem = Entry.SlottedItemInstance;
        Context.bComparisonActive = true;
        Context.bCanCycleTarget = OccupiedTargets.Num() > 1;
        Context.bTargetEmpty = false;
        Context.ExpectedBaselineGuid = Entry.SlottedItemInstance->GetItemInstanceGuid();
    }
    if (VendorShelf) FrameOffer(Context.bComparisonActive);
    InspectCard->PresentItemStatSections(Item, Context);
}

void UMythicContainerMenuWidget::FrameOffer(bool bPair) {
    // Only a comparison needs the keeper's space.
    KeeperSpace->SetVisibility(bPair ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(PairShade, bPair ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

UWidget *UMythicContainerMenuWidget::NativeGetDesiredFocusTarget() const {
    if (CollectionBar) {
        if (UWidget *Control = CollectionBar->FocusedControl()) return Control;
    }
    if (HasCategoryFocus()) return BorrowedBackpack->GetCategories();
    if (QuotedFee && InspectCard && InspectCard->FirstSocket()) return InspectCard->FirstSocket();
    if (IsInspecting()) return InspectCard;
    return CurrentList;
}

bool UMythicContainerMenuWidget::HasCategoryFocus() const {
    return BorrowedBackpack.IsValid() && BorrowedBackpack->HasCategoryFocus();
}

void UMythicContainerMenuWidget::EnterCategory() {
    auto *Pack = BorrowedBackpack.Get();
    if (!Pack || !IsActivated()) return;
    auto *Previous = CurrentList.Get();
    CurrentList = Pack->GetPackGrid();
    if (Previous && Previous != CurrentList) Previous->ClearSelection();
    ShowActions();
}

UWidget *UMythicContainerMenuWidget::VisitPockets(EUINavigation Direction) {
    if (!BorrowedBackpack.IsValid()) return nullptr;
    auto *Target = BorrowedBackpack->FocusPocket(Direction, true);
    if (Target == BorrowedBackpack->GetCategories()) EnterCategory();
    return Target;
}

UWidget *UMythicContainerMenuWidget::ReturnToCounter(EUINavigation Direction) {
    if (!IsActivated() || Lists.IsEmpty()) return nullptr;
    if (!VendorShelf) CloseInspection();
    auto *List = CounterList.Get();
    if (!List || !List->GetNumItems()) List = PackNeighbour();
    if (!List->GetNumItems()) List = Lists[0];
    if (VendorShelf && !List->GetNumItems()) return CollectionBar->EmptyTarget();
    if (List->GetNumItems() > 0) {
        // A sale can reorder stock while the player is still in their own bag.
        const int32 Match = List->GetIndexForItem(CounterItem.Get());
        SelectListRow(*List, Match == INDEX_NONE ? FMath::Clamp(CounterRow, 0, List->GetNumItems() - 1) : Match);
    } else {
        CurrentList = List;
        ShowSelection();
    }
    return List;
}

void UMythicContainerMenuWidget::ReturnPack() {
    OccupiedPackRow.Reset();
    Replacement.Reset();
    CounterList.Reset();
    CounterItem.Reset();
    HoveredRow.Reset();
    HoveredList.Reset();
    CounterRow = 0;
    if (auto *Widget = BorrowedBackpack.Get()) {
        Widget->HighlightEquipment({});
        Widget->OnActivateItem.Unbind();
        auto *Grid = Widget->GetPackGrid();
        for (UTileView *List : Widget->GetSlotViews()) {
            List->OnItemSelectionChanged().RemoveAll(this);
            List->OnItemIsHoveredChanged().RemoveAll(this);
            Lists.RemoveSingle(List);
        }
        for (UListView *List : Lists) List->SetNavigationRuleBase(EUINavigation::Left, EUINavigationRule::Escape);
        Widget->GetAccessories()->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
        Grid->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Escape);
        Widget->DeactivateWidget();
        Widget->RemoveFromParent();
        if (auto *Layout = Lender.Get()) Layout->ReturnInventoryWidget(Widget);
    }
    BorrowedBackpack.Reset();
    Lender.Reset();
}

bool UMythicContainerMenuWidget::IsInPack() const {
    return BorrowedBackpack.IsValid() && IsIn(*BorrowedBackpack->GetPackGrid());
}

bool UMythicContainerMenuWidget::IsEquipment() const {
    if (!BorrowedBackpack.IsValid() || IsInPack()) return false;
    return BorrowedBackpack->GetSlotViews().ContainsByPredicate(
        [this](const UTileView *List) { return List == CurrentList; });
}

int32 UMythicContainerMenuWidget::RecoveryQuote() const {
    if (!InspectBinding.IsValid() || !InspectCard || !GetPatron() || (!IsInPack() && !IsEquipment())) return 0;
    const auto *Item = SelectedItem();
    const auto *Sockets = IsValid(Item) ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (!Sockets || !Sockets->HasStoredGems() || !InspectCard->GetSocketRow()) return 0;
    return UMythicSocketComponent::RecoveryFee(*GetPatron());
}

void UMythicContainerMenuWidget::BeginRecovery(int32 Fee) {
    auto *Item = SelectedItem();
    const auto *Sockets = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (!Sockets || Fee <= 0 || QuotedFee) return;
    auto *Wells = InspectCard->GetSocketRow();
    OfferedStones.Reset();
    for (int32 I = 0; I < Sockets->GetSocketCount(); ++I) {
        const auto *Stone = Sockets->GetStone(I);
        OfferedStones.Add(Stone ? Stone->Identity : FGuid());
    }
    QuotedFee = Fee;
    RecoveryItem = Item;
    bRestorePreview = InspectedItem.IsValid();
    InspectedItem = Item->GetItemInstanceGuid();
    Wells->OnRecover.BindUObject(this, &ThisClass::RecoverStone);
    if (auto *Pack = BorrowedBackpack.Get()) Pack->SetVisibility(ESlateVisibility::HitTestInvisible);
    UpdateInspection();
    UpdateCommands();
    // After opening a comparison, respect any well the player reached while the card faded in.
    UMythicUIManagerSubsystem::Transition(Inspection, ESlateVisibility::SelfHitTestInvisible,
        FSimpleDelegate::CreateWeakLambda(this, [this] {
            if (!QuotedFee || !IsActivated() || PendingRecovery.IsValid()) return;
            auto *Row = InspectCard->GetSocketRow();
            if (Row->HasUserFocusedDescendants(GetOwningPlayer())) return;
            if (auto *First = InspectCard->FirstSocket()) First->SetUserFocus(GetOwningPlayer());
            else LeaveRecovery();
        }));
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
}

void UMythicContainerMenuWidget::RecoverStone(int32 Index) {
    if (!QuotedFee || PendingRecovery.IsValid() || !OfferedStones.IsValidIndex(Index) || !OfferedStones[Index].IsValid()) return;
    auto *Row = Cast<UItemSlotVM>(GetSelectedRow());
    auto *Inventory = Row ? Row->TryGetOwningInventoryComponent() : nullptr;
    const auto *Pawn = GetOwningPlayerPawn();
    auto *Component = Pawn ? Pawn->FindComponentByClass<UMythicSocketComponent>() : nullptr;
    const auto Host = Inventory ? Inventory->LocateItem(Row->GetAbsoluteIndex()) : FMythicInventorySourceLocator{};
    PendingRecovery = FGuid::NewGuid();
    if (!Component || !Host.IsStructurallyValid() || Host.ExpectedItem != RecoveryItem.Get()) {
        FinishRecovery(PendingRecovery, {});
        return;
    }
    Workshop = Component;
    Component->OnGemSet.AddUObject(this, &ThisClass::FinishRecovery);
    UpdateCommands();
    Component->ServerRecoverGem(PendingRecovery, VisitNumber, Host, Index, OfferedStones[Index], QuotedFee);
}

void UMythicContainerMenuWidget::FinishRecovery(FGuid Operation, const FMythicSocketReceipt &Receipt) {
    if (!Operation.IsValid() || PendingRecovery != Operation) return;
    FText Message;
    switch (Receipt.Result) {
    case EMythicSocketResult::Success:
        Message = FText::Format(NSLOCTEXT("MythicItems", "ReturnedFitting", "Recovered {0}"), Receipt.RecoveredItem);
        break;
    case EMythicSocketResult::NeedGold: Message = NSLOCTEXT("Vendor", "Shortfall", "Short by"); break;
    case EMythicSocketResult::NeedSpace: Message = NSLOCTEXT("MythicItems", "ServiceRoom", "Free a slot in your bag"); break;
    case EMythicSocketResult::Fighting: Message = NSLOCTEXT("MythicItems", "ServiceBusy", "Unavailable in combat"); break;
    default: Message = NSLOCTEXT("MythicItems", "ChangedOffer", "The offer changed"); break;
    }
    const bool bSuccess = Receipt.Result == EMythicSocketResult::Success;
    if (const auto *Item = RecoveryItem.Get(); Item && Item == SelectedItem()) {
        ReviewedHost = Item->GetItemInstanceGuid();
        bRestorePreview = true;
    }
    LeaveRecovery();
    ShowReceipt(Message, bSuccess ? EReceipt::Paid : EReceipt::Refused, bSuccess ? -Receipt.Amount : Receipt.Amount);
    UMythicInterfaceAudioSubsystem::Respond(this, bSuccess ? EMythicInterfaceSound::Receipt : EMythicInterfaceSound::Denied);
    RefreshSoon();
}

void UMythicContainerMenuWidget::ShowReceipt(const FText &Message, EReceipt Result, int32 Total) {
    if (!ReceiptLine || !Txt_Receipt || !PaidAmount) return;
    const auto &Style = FMythicUIStyle::Get();
    const auto &Colour = Result == EReceipt::Pending ? Style.InkSubtle : Result == EReceipt::Paid ? Style.Ink : Style.Negative;
    FMythicUIStyle::SetOptionalText(Txt_Receipt, Message, Colour);
    // Quotes are prices. A completed receipt shows the actual change in the purse.
    if (Result == EReceipt::Paid && Total != 0) PaidAmount->SetAmount(Total, true, true);
    else PaidAmount->SetPrice(Total, false);
    UMythicUIManagerSubsystem::Transition(ReceiptLine, ESlateVisibility::HitTestInvisible);
    auto &Timers = GetWorld()->GetTimerManager();
    Timers.ClearTimer(ReceiptTimer);
    if (Result != EReceipt::Pending) {
        Timers.SetTimer(ReceiptTimer, this, &ThisClass::HideReceipt,
            FMythicHudNoticeRules::LifetimeFor(EMythicNoticeKind::Receipt), false);
    }
    RefreshReceiptState();
}

void UMythicContainerMenuWidget::HideReceipt() {
    UMythicUIManagerSubsystem::Transition(ReceiptLine, ESlateVisibility::Collapsed);
    if (Replacement.IsValid()) {
        Replacement.Reset();
        UpdateCommands();
    }
}

void UMythicContainerMenuWidget::LeaveRecovery() {
    if (!QuotedFee) return;
    if (auto *Source = Workshop.Get()) Source->OnGemSet.RemoveAll(this);
    Workshop.Reset();
    QuotedFee = 0;
    OfferedStones.Reset();
    RecoveryItem.Reset();
    PendingRecovery.Invalidate();
    InspectCard->GetSocketRow()->OnRecover.Unbind();
    if (auto *Pack = BorrowedBackpack.Get()) Pack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    if (!IsActivated()) return;
    if (!bRestorePreview) CloseInspection();
    ShowActions();
    if (CurrentList) CurrentList->SetUserFocus(GetOwningPlayer());
}

void UMythicContainerMenuWidget::InteractSelection() {
    if (QuotedFee || !CanConfirm() || (CollectionBar && CollectionBar->HasControlsFocus())) return;
    if (const int32 Fee = RecoveryQuote()) return BeginRecovery(Fee);
    if (CanTrade() && CanInteract()) Interact();
}

void UMythicContainerMenuWidget::AcceptSelection() {
    if (QuotedFee && !PendingRecovery.IsValid()) return InspectCard->ChooseSocket();
    if (ReviewedHost.IsValid() || QuotedFee) return;
    if (IsInspecting()) {
        if (CanConfirm() && CanAccept()) Accept();
        return;
    }
    if (CollectionBar && CollectionBar->HandleAccept()) return;
    if (HasCategoryFocus()) return BorrowedBackpack->OpenCategory(true);
    if (!CanConfirm()) return;
    if (IsEquipment()) {
        if (!VendorShelf) Inspect();
        return;
    }
    if (CanTrade() && CanAccept()) Accept();
}

void UMythicContainerMenuWidget::KeepPlace(UListView &List, UTextBlock &Empty, const int32 Selected) {
    const int32 Rows = List.GetNumItems();
    if (!Rows && IsIn(List) && BorrowedBackpack.IsValid() && (!CollectionBar || CollectionBar->IsShortShelf())) {
        CloseInspection();
        if (auto *Pocket = VisitPockets(EUINavigation::Left)) {
            Pocket->SetUserFocus(GetOwningPlayer());
            ProtectReplacement();
        }
    }
    // An empty list leaves its room to the others. The list the player is on stays, to hold the focus.
    const auto EmptyList = &List == CurrentList ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    List.SetVisibility(Rows ? ESlateVisibility::Visible : EmptyList);
    Empty.SetVisibility(Rows ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!Rows) {
        // An emptied list keeps the selection of a row that has left.
        List.ClearSelection();
    } else if (Selected != INDEX_NONE && CurrentList == &List && List.GetIndexForItem(List.GetSelectedItem()) != Selected) {
        const int32 Next = FMath::Min(Selected, Rows - 1);
        if (CollectionBar && CollectionBar->HasControlsFocus()) {
            List.SetSelectedIndex(Next);
            List.ScrollIndexIntoView(Next);
        } else {
            SelectListRow(List, Next);
        }
    }
}

void UMythicContainerMenuWidget::AdvanceEmptySlot() {
    if (!IsInPack() || !OccupiedPackRow.IsValid() || OccupiedPackRow.Get() != GetSelectedRow() || SelectedItem()) return;
    OccupiedPackRow.Reset();
    auto &Grid = *CurrentList;
    const int32 Origin = Grid.GetIndexForItem(GetSelectedRow());
    const int32 Count = Grid.GetNumItems();
    if (Origin == INDEX_NONE) return;
    for (int32 Distance = 1; Distance < Count; ++Distance) {
        for (const int32 Index : {Origin + Distance, Origin - Distance}) {
            if (Index < 0 || Index >= Count) continue;
            const auto *Candidate = Cast<UItemSlotVM>(Grid.GetItemAt(Index));
            if (Candidate && Candidate->TryGetItemInstance()) {
                SelectListRow(Grid, Index);
                ProtectReplacement();
                return;
            }
        }
    }
}

void UMythicContainerMenuWidget::ProtectReplacement() {
    // A second press belongs to the departing offer while its receipt is visible.
    // Queues and transfers without a receipt still get the player's double-click interval.
    Replacement = GetSelectedRow();
    AutomaticSelectionUntil = FPlatformTime::Seconds() + GetDefault<UInputSettings>()->DoubleClickTime;
}

bool UMythicContainerMenuWidget::IsClosingInspection() const {
    return !VendorShelf && !IsCounterCovered() && Inspection && Inspection->IsVisible();
}

bool UMythicContainerMenuWidget::CanTrade() const {
    if (!LeavingCounter.IsNone() || QuotedFee || ReviewedHost.IsValid() || IsEquipment()) return false;
    if (!VendorShelf && !IsInspecting()) return true;
    // The offered price can change while the same tile still has focus.
    const auto *Item = SelectedItem();
    return IsValid(Item) && Item->GetItemInstanceGuid() == InspectedItem && InspectCard && Inspection->IsVisible()
        && InspectCard->ShowsOffer(InspectedItem, GetInspectionPrice());
}

bool UMythicContainerMenuWidget::CanConfirm() const {
    if (!LeavingCounter.IsNone() || HasCategoryFocus() || IsClosingInspection()) return false;
    if (Replacement.IsValid() && (FPlatformTime::Seconds() < AutomaticSelectionUntil ||
        GetWorld()->GetTimerManager().IsTimerActive(ReceiptTimer))) return false;

    if (IsInspecting()) return CanTrade();
    auto *Item = GetSelectedRow();
    return !Item || UMythicCollectionBar::IsInView(*CurrentList, Item);
}

void UMythicContainerMenuWidget::ShowSelection() {
    // A sale or deposit can empty a persistent pack cell. Leave deliberate visits to empty cells alone.
    AdvanceEmptySlot();
    if (!CurrentList) {
        const auto *Filled = Lists.FindByPredicate([](const UListView *List) { return List->IsVisible() && List->GetNumItems() > 0; });
        CurrentList = Filled ? *Filled : Lists[0];
    }
    const bool bEditing = HasCategoryFocus() || (CollectionBar && CollectionBar->HasControlsFocus());
    if (!CurrentList->GetNumItems()) {
        CurrentList->SetVisibility(ESlateVisibility::HitTestInvisible);
        if (!bEditing) CurrentList->SetFocus();
    } else if (!CurrentList->GetSelectedItem()) {
        if (bEditing) CurrentList->SetSelectedIndex(0);
        else SelectListRow(*CurrentList, 0);
    }
    ShowActions();
}

FReply UMythicContainerMenuWidget::NativeOnPreviewMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton) PressedRevision = OfferRevision;
    return Super::NativeOnPreviewMouseButtonDown(Geometry, Event);
}

void UMythicContainerMenuWidget::ClickRow(UObject *Entry) {
    if (IsActivated() && Entry && GetSelectedRow() == Entry && CanTrade() && CanConfirm()
        && CanAccept() && CheckPress(PressedRevision)) Accept();
}

uint32 UMythicContainerMenuWidget::CommandRevision(FUIActionBindingHandle Binding) const {
    return Binding == AcceptBinding || Binding == InteractBinding ? OfferRevision : 0;
}

bool UMythicContainerMenuWidget::CheckPress(uint32 Revision) const {
    if (Revision == OfferRevision) return true;
    OnOfferChangedDuringPress.ExecuteIfBound();
    return false;
}

FReply UMythicContainerMenuWidget::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (!Event.IsTouchEvent() && !Event.GetCursorDelta().IsNearlyZero() && !Event.IsMouseButtonDown(EKeys::LeftMouseButton)
        && UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())
        && IsActivated() && !IsInspecting() && AcceptBinding.IsValid()) {
        auto *List = HoveredList.Get();
        auto *Item = HoveredRow.Get();
        auto *Entry = List && Item ? List->GetEntryWidgetFromItem(Item) : nullptr;
        if (Entry && Entry->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition())) {
            if (CollectionBar && CollectionBar->IsSearching()) return Super::NativeOnMouseMove(Geometry, Event);
            if (List->GetSelectedItem() != Item) List->SetSelectedItem(Item);
            if (!Entry->HasUserFocus(GetOwningPlayer()) && !Entry->HasUserFocusedDescendants(GetOwningPlayer())) {
                Entry->SetUserFocus(GetOwningPlayer());
            }
        }
    }
    return Super::NativeOnMouseMove(Geometry, Event);
}

void UMythicContainerMenuWidget::HandleRowHover(UObject *Item, bool bHovered, UListView *List) {
    if (bHovered) {
        HoveredList = List;
        HoveredRow = Item;
        return;
    }
    if (HoveredList.Get() != List || HoveredRow.Get() != Item) return;
    HoveredList.Reset();
    HoveredRow.Reset();
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (VendorShelf || !InspectedItem.IsValid() || (Input && Input->GetCurrentInputType() != ECommonInputType::MouseAndKeyboard)) return;
    // Moving directly to the next cell must not flash the counter between the two readings.
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, Row = TWeakObjectPtr<UObject>(Item)] {
        if (!IsActivated() || HoveredRow.IsValid() || ReviewedHost.IsValid() || !InspectedItem.IsValid() || IsInspecting() || GetSelectedRow() != Row.Get()) return;
        CloseInspection();
        DismissedPreview.Invalidate();
        UpdateCommands();
    }));
}

void UMythicContainerMenuWidget::HandleItemSelected(UObject *Item, UListView *List) {
    if (!Item && List == CurrentList && AcceptBinding.IsValid() && IsActivated()) ShowActions();
    if (Item) {
        if (Item != Replacement.Get()) Replacement.Reset();
        const bool bLeavingPack = IsInPack() || IsEquipment();
        CurrentList = List;
        if (!IsInPack() && !IsEquipment()) {
            CounterList = List;
            CounterItem = Item;
            CounterRow = List->GetIndexForItem(Item);
            if (bLeavingPack && !VendorShelf) CloseInspection();
        }
        for (UListView *Other : Lists) {
            if (Other != List) Other->ClearSelection();
        }
        ShowActions();
    }
}

void UMythicContainerMenuWidget::ShowActions() {
    if (IsInPack() && SelectedItem()) OccupiedPackRow = GetSelectedRow();
    else if (OccupiedPackRow.Get() != GetSelectedRow()) OccupiedPackRow.Reset();
    ShowDetails();
    UpdateInspection();
    UpdateCommands();
}

int32 UMythicContainerMenuWidget::GetActionPrice(FUIActionBindingHandle Binding, FText &Verb) const {
    const auto *Cost = Binding == AcceptBinding ? &SinglePrice : Binding == InteractBinding ? &AlternatePrice : nullptr;
    if (!Cost || Cost->Coins <= 0) return 0;
    Verb = Cost->Verb;
    return Cost->Coins;
}

void UMythicContainerMenuWidget::PriceAction(FUIActionBindingHandle Binding, const FText &Verb, int32 Price) {
    // Screen readers hear the same total as the coin next to this action.
    auto &Cost = Binding == AcceptBinding ? SinglePrice : AlternatePrice;
    Cost = {Verb, Price};
    Binding.SetDisplayName(Price > 0
        ? FText::Format(NSLOCTEXT("MythicItems", "PricedAction", "{0}, {1}"), Verb,
            UMythicGoldAmount::SpokenAmount(FText::AsNumber(Price)))
        : Verb);
}

bool UMythicContainerMenuWidget::IsWaitingForReceipt(FUIActionBindingHandle Binding) const {
    return bWaitingForReceipt && !QuotedFee && !HasCategoryFocus() && !(CollectionBar && CollectionBar->HasControlsFocus())
        && (Binding == AcceptBinding || Binding == InteractBinding);
}

void UMythicContainerMenuWidget::RefreshReceiptState() {
    const bool bWaiting = Replacement.IsValid() && GetWorld()->GetTimerManager().IsTimerActive(ReceiptTimer);
    if (bWaitingForReceipt == bWaiting) return;
    bWaitingForReceipt = bWaiting;
    // Two identical offers can follow one another without any binding or label change.
    if (const auto *Router = UCommonUIActionRouterBase::Get(*this)) Router->OnBoundActionsUpdated().Broadcast();
}

void UMythicContainerMenuWidget::UpdateCommands() {
    RefreshReceiptState();
    if (IsClosingInspection()) {
        if (InspectBinding.IsValid()) InspectBinding.SetDisplayInActionBar(false);
        AcceptBinding.SetDisplayInActionBar(false);
        InteractBinding.SetDisplayInActionBar(false);
        return;
    }
    if (InspectBinding.IsValid()) {
        const auto *Item = SelectedItem();
        InspectBinding.SetDisplayInActionBar(!QuotedFee && !HasCategoryFocus() && (!CollectionBar || !CollectionBar->HasControlsFocus())
            && ((!VendorShelf && !IsCounterCovered()) || !OccupiedTargets.IsEmpty()) && IsValid(Item) && IsValid(Item->GetItemDefinition()));
    }
    if (QuotedFee) {
        PriceAction(AcceptBinding, NSLOCTEXT("MythicItems", "RecoverOne", "Recover"), QuotedFee);
        AcceptBinding.SetDisplayInActionBar(!PendingRecovery.IsValid());
        InteractBinding.SetDisplayInActionBar(false);
        return;
    }
    if (CollectionBar && CollectionBar->HasControlsFocus()) {
        SinglePrice = {};
        AlternatePrice = {};
        CollectionBar->PresentControlAction(AcceptBinding);
        InteractBinding.SetDisplayInActionBar(false);
        return;
    }
    if (HasCategoryFocus()) {
        const FText Action = BorrowedBackpack->CategoryAction(true);
        PriceAction(AcceptBinding, Action, 0);
        AcceptBinding.SetDisplayInActionBar(!Action.IsEmpty());
        InteractBinding.SetDisplayInActionBar(false);
        return;
    }
    const bool bTrading = CanTrade();
    const bool bSingle = bTrading && CanAccept();
    PriceAction(AcceptBinding, GetAcceptLabel(), bSingle ? GetAcceptPrice() : 0);
    AcceptBinding.SetDisplayInActionBar(bSingle);
    const int32 Fee = RecoveryQuote();
    const bool bAlternate = bTrading && CanInteract();
    if (Fee) PriceAction(InteractBinding, NSLOCTEXT("MythicItems", "Unsocket", "Unsocket"), Fee);
    else PriceAction(InteractBinding, GetInteractLabel(), bAlternate ? GetStackPrice() : 0);
    InteractBinding.SetDisplayInActionBar(Fee > 0 || bAlternate);
}

void UMythicContainerMenuWidget::NativeOnDeactivated() {
    if (CollectionBar) CollectionBar->Reset();
    LeaveRecovery();
    auto *Local = GetOwningLocalPlayer();
    const bool bDeparting = !LeavingCounter.IsNone();
    if (bDeparting) {
        UMythicUIManagerSubsystem::CancelTransition(this);
        UCommonUIExtensions::ResumeInputForPlayer(Local, LeavingCounter);
        LeavingCounter = NAME_None;
        SetRenderOpacity(1.f);
        SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    }
    if (auto *Player = Cast<UMythicLocalPlayer>(Local)) Player->ReleaseMenuView(*this, bDeparting);
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(PendingRefresh);
        World->GetTimerManager().ClearTimer(ReceiptTimer);
    }
    for (const auto &Weak : WatchedInventories) {
        if (UMythicInventoryComponent *Inventory = Weak.Get()) {
            Inventory->OnSlotUpdated.RemoveDynamic(this, &ThisClass::HandleSlotUpdated);
        }
    }
    WatchedInventories.Reset();
    if (AMythicPlayerController *Player = Patron.Get()) {
        Player->OnContainerVisitChanged.RemoveAll(this);
        const auto &Visit = Player->GetContainerVisit();
        if (VendorShelf && Visit.Number == VisitNumber && Visit.bSiteClosed) {
            FMythicHudNotice Notice;
            Notice.Kind = EMythicNoticeKind::Warning;
            Notice.bTerminal = true;
            Notice.Text = NSLOCTEXT("MythicTrade", "MarketClosed", "The stall has closed.");
            Player->RaiseHudNotice(Notice);
        } else if (Container.IsValid()) {
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
        }
        if (Visit.Number == VisitNumber && Visit.Container) Player->ServerCloseContainer(VisitNumber);
    }
    CloseInspection();
    DismissedPreview.Invalidate();
    InspectBinding.Unregister();
    AcceptBinding.Unregister();
    InteractBinding.Unregister();
    for (UListView *List : Lists) List->ClearSelection();
    CurrentList = nullptr;
    Replacement.Reset();
    bWaitingForReceipt = false;
    ReturnPack();
    Container.Reset();
    Patron.Reset();
    Super::NativeOnDeactivated();
}

void UMythicContainerMenuWidget::Watch(UMythicInventoryComponent *Inventory) {
    if (Inventory && !WatchedInventories.Contains(Inventory)) {
        Inventory->OnSlotUpdated.AddDynamic(this, &ThisClass::HandleSlotUpdated);
        WatchedInventories.Add(Inventory);
    }
}

void UMythicContainerMenuWidget::HandleSlotUpdated(int32 UpdatedSlotIndex) {
    // One trade or transfer updates several slots.
    RefreshSoon();
}

void UMythicContainerMenuWidget::RefreshSoon() {
    if (LeavingCounter.IsNone() && !PendingRefresh.IsValid()) {
        PendingRefresh = GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::RefreshNow);
    }
}

void UMythicContainerMenuWidget::RefreshNow() {
    PendingRefresh.Invalidate();
    if (!LeavingCounter.IsNone()) return;
    if (!Container.IsValid() || !Patron.IsValid()) return LeaveCounter();
    // Receiving a stack can fill a different group while the player is still browsing the shelf.
    if (CurrentList && BorrowedBackpack.IsValid() && CurrentList == CounterList.Get() && !HasCategoryFocus()) {
        if (auto *Bag = BorrowedBackpack->GetInventory()) Bag->OpenBackpack();
    }
    Refresh();
}
