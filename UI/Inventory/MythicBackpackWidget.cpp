// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/MythicSignalPalette.h"
#include "UI/Widgets/MythicGoldAmount.h"

#include "Algo/Compare.h"
#include "CommonUserWidget.h"
#include "UI/Inventory/MythicGemSelection.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "CommonActionWidget.h"
#include "CommonTextBlock.h"
#include "CommonInputSubsystem.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Input/CommonUIInputTypes.h"
#include "InputAction.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "Engine/LocalPlayer.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/PanelWidget.h"
#include "Components/OverlaySlot.h"
#include "Components/TileView.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Player/MythicPlayerController.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicIllustration.h"

#define LOCTEXT_NAMESPACE "MythicPack"

namespace {
bool Occupied(const UObject *Item) {
    const auto *Slot = Cast<UItemSlotVM>(Item);
    return Slot && Slot->TryGetItemInstance();
}

UMythicBackpackWidget::ECounterStep SelectAtCounter(UListView &Target, int32 Index) {
    Target.SetSelectedIndex(Index);
    Target.NavigateToIndex(Index);
    return UMythicBackpackWidget::ECounterStep::Handled;
}
}

void UMythicBackpackWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    // The cursor owns this visual while a source tile can be recycled by filtering or scrolling.
    CarriedItem->RemoveFromParent();
    Gems = NewObject<UInventoryTabVM>(this);
    Gems->Initialize(LOCTEXT("GemsTab", "Gems"), GemsIcon, {}, true, false, {});
    UMythicPackTab::BindCaption(*Compartments, *PackFooter, *TabPreview);
    Compartments->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectCategory);
    Compartments->OnItemClicked().AddUObject(this, &ThisClass::SelectCategory);
    BagGrid->OnItemSelectionChanged().AddWeakLambda(this, [this](UObject *Item) {
        if (Item && DisplayedTab.IsValid() && !bFitting) PocketByTab.Add(DisplayedTab, Item);
    });
    SlotViews = {BagGrid, Tools, WornGrid, Weapon, Accessories, Pouches};

    // Preserve the Blueprint's title, footer and protruding selection stamp at any row count.
    GearWidth = BookSize->GetWidthOverride();
    PageTrim = BookSize->GetHeightOverride() - PocketSize->GetHeightOverride();
    GridTrim = FMath::Fmod(PocketSize->GetHeightOverride(), FMath::Max(1.f, BagGrid->GetEntryHeight()));
    BagGrid->OnListViewScrolled().AddUObject(this, &ThisClass::UpdateOverflow);
    FMythicActionRim::Attach(*PreviousCategoryGlyph);
    FMythicActionRim::Attach(*NextCategoryGlyph);
    Tools->SetNavigationRuleExplicit(EUINavigation::Left, Weapon);
    Tools->SetNavigationRuleExplicit(EUINavigation::Right, Pouches);
    Tools->SetNavigationRuleExplicit(EUINavigation::Up, WornGrid);
    WornGrid->SetNavigationRuleExplicit(EUINavigation::Right, Accessories);
    WornGrid->SetNavigationRuleExplicit(EUINavigation::Left, BagGrid);
    WornGrid->SetNavigationRuleExplicit(EUINavigation::Down, Weapon);
    Weapon->SetNavigationRuleExplicit(EUINavigation::Up, WornGrid);
    Weapon->SetNavigationRuleExplicit(EUINavigation::Left, BagGrid);
    Weapon->SetNavigationRuleExplicit(EUINavigation::Right, Tools);
    Accessories->SetNavigationRuleExplicit(EUINavigation::Left, WornGrid);
    Accessories->SetNavigationRuleExplicit(EUINavigation::Down, Pouches);
    Pouches->SetNavigationRuleExplicit(EUINavigation::Up, Accessories);
    Pouches->SetNavigationRuleExplicit(EUINavigation::Left, Tools);
    BagGrid->SetNavigationRuleExplicit(EUINavigation::Right, WornGrid);
    Compartments->SetNavigationRuleExplicit(EUINavigation::Right, WornGrid);
    Compartments->SetNavigationRuleExplicit(EUINavigation::Down, BagGrid);
    BagGrid->SetNavigationRuleExplicit(EUINavigation::Up, Compartments);
}

void UMythicBackpackWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    const auto Bind = [this](const UInputAction *Action, int32 Direction, UCommonActionWidget &Glyph) {
        FBindUIActionArgs Args(Action, false, FSimpleDelegate::CreateUObject(this, &ThisClass::StepCategory, Direction));
        Args.InputMode = ECommonInputMode::Menu;
        auto Handle = RegisterUIActionBinding(Args);
        Glyph.SetInputActionBinding(Handle);
        return Handle;
    };
    if (PreviousCategory) PreviousBinding = Bind(PreviousCategory, -1, *PreviousCategoryGlyph);
    if (NextCategory) NextBinding = Bind(NextCategory, 1, *NextCategoryGlyph);
    if (SortCategory) {
        FBindUIActionArgs Args(SortCategory, false, FSimpleDelegate::CreateUObject(this, &ThisClass::SortContents));
        Args.InputMode = ECommonInputMode::Menu;
        SortBinding = RegisterUIActionBinding(Args);
        SortButton->SetActionBarPromptOnly(false);
        SortButton->SetRepresentedAction(SortBinding);
        SortButton->SetGlyphEnhancedAction(SortCategory);
        SortButton->SetIsFocusable(false);
        SortButton->SetLabelOverride(LOCTEXT("SortCarried", "Sort"));
    }
    if (auto *Coordinator = ULocalPlayer::GetSubsystem<UMythicInventoryInteractionCoordinator>(GetOwningLocalPlayer())) {
        Coordinator->OnCompleted.AddUniqueDynamic(this, &ThisClass::OnPackReceipt);
    }
    AllowSorting(true);

    // A tab can reparent the bag after Slate's prepass. Its outer frame still has zero size.
    ForceLayoutPrepass();
}

void UMythicBackpackWidget::NativeOnDeactivated() {
    PreviousBinding.Unregister();
    NextBinding.Unregister();
    SortBinding.Unregister();
    SortedItem.Invalidate();
    if (auto *Coordinator = ULocalPlayer::GetSubsystem<UMythicInventoryInteractionCoordinator>(GetOwningLocalPlayer())) {
        Coordinator->OnCompleted.RemoveDynamic(this, &ThisClass::OnPackReceipt);
    }
    OnStepCategory.Unbind();
    OnChooseCategory.Unbind();
    OnCategoryFocusChanged.Unbind();
    OnPocketReplaced.Unbind();
    Super::NativeOnDeactivated();
}

void UMythicBackpackWidget::AllowSorting(bool bAllowed) {
    bSortAllowed = bAllowed;
    UpdateSortButton();
}

void UMythicBackpackWidget::UpdateSortButton() {
    const auto *Tab = DisplayedTab.Get();
    const bool bCarried = SortCategory && Tab && Tab->GetGroupTag().IsValid() && Tab->GetCanPlayerTake()
        && Tab->GetCanPlayerPut() && Tab->Slots.ContainsByPredicate(Occupied);
    UMythicUIManagerSubsystem::Transition(SortButton, bCarried ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    SortButton->SetIsEnabled(bCarried && bSortAllowed);
}

void UMythicBackpackWidget::SortContents() {
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    auto *View = BoundInventory.Get();
    auto *Tab = DisplayedTab.Get();
    const auto *Coordinator = ULocalPlayer::GetSubsystem<UMythicInventoryInteractionCoordinator>(GetOwningLocalPlayer());
    if (!IsActivated() || !Player || !View || !Tab || !SortButton->GetIsEnabled()
        || (Coordinator && Coordinator->IsMutationPending())) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }
    const auto *Entry = BagGrid->GetSelectedItem<UItemSlotVM>();
    const auto *Item = Entry ? Entry->TryGetItemInstance() : nullptr;
    SortedItem = Item ? Item->GetItemInstanceGuid() : FGuid();
    if (Player->SubmitInventorySort(View->GetOwningInventoryComponent(), Tab->GetGroupTag(), ESortMode::ByType) <= 0) {
        SortedItem.Invalidate();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    }
}

void UMythicBackpackWidget::OnPackReceipt(const FMythicInventoryActionReceipt &Receipt) {
    if (Receipt.Action != EMythicInventoryAction::Sort) return;
    const auto Keep = SortedItem;
    SortedItem.Invalidate();
    if (!Receipt.WasSuccessful() || !Keep.IsValid()) return;
    // The shared backpack also appears at counters, where Gear does not own selection.
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, Keep] {
        auto *View = BoundInventory.Get();
        auto *Entry = View ? View->FindSlotByItemGuid(Keep) : nullptr;
        if (!IsActivated() || !Entry || !BagGrid->GetSelectedItem() || BagGrid->GetIndexForItem(Entry) == INDEX_NONE) return;
        BagGrid->SetSelectedItem(Entry);
        BagGrid->RequestScrollItemIntoView(Entry);
    }));
}

void UMythicBackpackWidget::StepCategory(int32 Direction) {
    if (bFitting) return;
    if (OnStepCategory.IsBound()) OnStepCategory.Execute(Direction);
    else CycleCategory(Direction);
}

void UMythicBackpackWidget::MountGear(UWidget *Header, UWidget *Side, UWidget *Base) {
    const auto Mount = [](USizeBox &Host, UWidget *Content) {
        if (Content != Host.GetContent()) Host.SetContent(Content);
        Host.SetVisibility(Content ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    };
    Mount(*ProfileMount, Header);
    Mount(*RunesMount, Side);
    Mount(*AbilitiesMount, Base);
    Compartments->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
    BagGrid->SetNavigationRuleExplicit(EUINavigation::Right, WornGrid);
    WornGrid->SetNavigationRuleExplicit(EUINavigation::Left, BagGrid);
    Weapon->SetNavigationRuleExplicit(EUINavigation::Left, BagGrid);
    ResizePockets(BagGrid->GetNumItems());
}

void UMythicBackpackWidget::AllowKitInput(bool bAllow) {
    const auto HitTesting = bAllow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::HitTestInvisible;
    for (auto *Host : {ProfileMount.Get(), RunesMount.Get(), AbilitiesMount.Get()}) {
        if (Host->GetContent()) Host->SetVisibility(HitTesting);
    }
}

float UMythicBackpackWidget::WearerCentre() const {
    // The two pages share a unit width. The body is between the rails of the second page.
    return 1.f - CastChecked<UHorizontalBoxSlot>(BodyPage->Slot)->GetSize().Value * .5f;
}

int32 UMythicBackpackWidget::PocketColumns() const {
    const float Width = FMath::Max(1.f, BagGrid->GetEntryWidth());
    return FMath::Max(1, FMath::FloorToInt(PocketSize->GetWidthOverride() / Width));
}

void UMythicBackpackWidget::ResizePockets(int32 Capacity) {
    const int32 Columns = PocketColumns();
    const int32 Rows = FMath::DivideAndRoundUp(Capacity, Columns);
    const float Controls = ProfileMount->GetContent() ? ProfileMount->GetHeightOverride() + AbilitiesMount->GetHeightOverride() : 0.f;
    const float Height = GridTrim + FMath::Min(Rows, VisibleRowsLimit) * BagGrid->GetEntryHeight();
    PocketSize->SetHeightOverride(Height);
    // A counter borrows the bag without its runes. Leaving their margin in the
    // scale box would shrink every item, key and label in the borrowed bag.
    const bool bWithRunes = RunesMount->GetContent() != nullptr;
    const float RailWidth = RunesMount->GetWidthOverride()
        + CastChecked<UHorizontalBoxSlot>(RunesMount->Slot)->GetPadding().GetTotalSpaceAlong<Orient_Horizontal>();
    BookSize->SetWidthOverride(bWithRunes ? GearWidth : GearWidth - RailWidth);
    const float RuneHeight = bWithRunes ? RunesMount->GetHeightOverride() : 0.f;
    BookSize->SetHeightOverride(PageTrim + FMath::Max(Height, RuneHeight) + Controls);
    LastPageOffset = FMath::Max(Rows - VisibleRowsLimit, 0) * Columns;
    UpdateOverflow(BagGrid->GetScrollOffset(), Rows - VisibleRowsLimit);
}

void UMythicBackpackWidget::UpdateOverflow(float Offset, float) {
    const auto Set = [](UImage *Mark, bool &bVisible, bool bNeeded) {
        if (bVisible == bNeeded) return;
        bVisible = bNeeded;
        UMythicUIManagerSubsystem::Transition(Mark,
            bVisible ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    };
    // TileView stops a fraction of a tile short with evenly distributed columns.
    const int32 First = FMath::RoundToInt(Offset);
    Set(MoreAbove, bAbove, LastPageOffset > 0 && First > 0);
    Set(MoreBelow, bBelow, First < LastPageOffset);
}

UInventoryVM *UMythicBackpackWidget::GetInventory() const {
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    auto *Inventory = Player ? Player->GetInventoryComponent() : nullptr;
    return Inventory ? Inventory->GetViewModel() : nullptr;
}

void UMythicBackpackWidget::Present() {
    UnbindInventory();
    // A borrowed TileView creates a fresh Slate viewport each time it joins a different screen.
    for (UTileView *Grid : SlotViews) {
        Grid->SetScrollbarVisibility(ESlateVisibility::Collapsed);
        Grid->SetAllowOverScroll(false);
        Grid->SetClipping(EWidgetClipping::Inherit);
    }
    Compartments->SetScrollbarVisibility(ESlateVisibility::Collapsed);
    UInventoryVM *View = GetInventory();
    if (!View || !View->SelectionVM) return;
    View->OpenBackpack();
    BoundInventory = View;
    if (auto *Inventory = View->GetOwningInventoryComponent()) {
        Inventory->OnSlotUpdated.AddUniqueDynamic(this, &ThisClass::OnSlotUpdated);
    }
    using FFields = UInventoryVM::FFieldNotificationClassDescriptor;
    const auto Delegate = INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(
        this, &ThisClass::OnInventoryChanged);
    for (const auto Field : {FFields::TotalCurrency, FFields::UsedSlots, FFields::TotalSlots, FFields::InventoryTabs, FFields::EquipmentTabs}) {
        View->AddFieldValueChangedDelegate(Field, Delegate);
    }
    View->SelectionVM->AddFieldValueChangedDelegate(
        UInventorySelectionVM::FFieldNotificationClassDescriptor::SelectedTabVM, Delegate);
    RefreshPack();
}

void UMythicBackpackWidget::UnbindInventory() {
    if (auto *View = BoundInventory.Get()) {
        if (auto *Inventory = View->GetOwningInventoryComponent()) {
            Inventory->OnSlotUpdated.RemoveDynamic(this, &ThisClass::OnSlotUpdated);
        }
        if (View->SelectionVM) View->SelectionVM->RemoveAllFieldValueChangedDelegates(this);
        View->RemoveAllFieldValueChangedDelegates(this);
    }
    bFitting = false;
    PreviousTab.Reset();
    StoneRestriction = {};
    FittingHost.Reset();
    Categories.Reset();
    if (Gems) Gems->SetSlots({});
    BoundInventory.Reset();
    DisplayedTab.Reset();
    PocketByTab.Reset();
}

void UMythicBackpackWidget::NativeDestruct() {
    UnbindInventory();
    OnMove.Unbind();
    OnCheckMove.Unbind();
    OnActivateItem.Unbind();
    Super::NativeDestruct();
}

void UMythicBackpackWidget::OnInventoryChanged(UObject *, UE::FieldNotification::FFieldId Field) {
    if (bRefreshInProgress) return;
    if (Field == UInventoryVM::FFieldNotificationClassDescriptor::InventoryTabs
        || Field == UInventoryVM::FFieldNotificationClassDescriptor::EquipmentTabs) {
        RefreshPack();
    } else if (Field == UInventorySelectionVM::FFieldNotificationClassDescriptor::SelectedTabVM) {
        if (auto *View = BoundInventory.Get()) ChooseTab(View->SelectionVM->GetSelectedTabVM(), false);
    } else {
        if (Field == UInventoryVM::FFieldNotificationClassDescriptor::TotalCurrency) {
            // A second stack can change the caption on a pocket that did not move.
            for (UUserWidget *Entry : BagGrid->GetDisplayedEntryWidgets()) {
                if (auto *Cell = Cast<UMythicInventoryCell>(Entry)) Cell->RefreshQuantity();
            }
        }
        RefreshTotals();
    }
}

void UMythicBackpackWidget::RefreshPack() {
    UInventoryVM *View = BoundInventory.Get();
    if (!View || !View->SelectionVM) return;
    {
        TGuardValue Guard(bRefreshInProgress, true);
        Categories = View->InventoryTabs;
        if (!Categories.IsEmpty()) Categories.Insert(Gems, FMath::Min(Categories.Num(), 2));
        for (auto It = PocketByTab.CreateIterator(); It; ++It) {
            if (!Categories.Contains(It.Key().Get())) It.RemoveCurrent();
        }
        Compartments->SetListItems(Categories);
        TArray<TObjectPtr<UItemSlotVM>> Belt;
        for (UTileView *List : {WornGrid.Get(), Accessories.Get(), Weapon.Get(), Pouches.Get()}) {
            List->ClearListItems();
        }
        for (const UInventoryTabVM *Group : View->EquipmentTabs) {
            if (!Group) continue;
            if (Group->GroupTag == ArmourGroup) WornGrid->SetListItems(Group->Slots);
            else if (Group->GroupTag == AccessoryGroup) Accessories->SetListItems(Group->Slots);
            else if (Group->GroupTag == WeaponGroup) Weapon->SetListItems(Group->Slots);
            else if (Group->GroupTag == PouchGroup) Pouches->SetListItems(Group->Slots);
            else Belt.Append(Group->Slots);
        }
        // A new profile group remains reachable until its final position is assigned.
        Tools->SetListItems(Belt);
        BodyPage->SetVisibility(View->EquipmentTabs.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
        Compartments->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Stop);
        const auto Hints = !bFitting && Categories.Num() > 1 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
        PreviousCategoryGlyph->SetVisibility(Hints);
        NextCategoryGlyph->SetVisibility(Hints);
    }
    auto *Tab = View->SelectionVM->GetSelectedTabVM();
    if (!Categories.Contains(Tab)) Tab = Categories.IsEmpty() ? nullptr : Categories[0].Get();
    ChooseTab(Tab, false);
}

void UMythicBackpackWidget::RefreshTotals() {
    const auto *View = BoundInventory.Get();
    if (!View) return;
    const auto *Category = DisplayedTab.Get();
    int32 Occupied = 0;
    if (Category) {
        for (const auto &Entry : Category->Slots) {
            if (Entry && Entry->GetQuantity() > 0) ++Occupied;
        }
    }
    const bool bGemTab = Category && Category == Gems;
    ActiveCategory->SetText(Category ? Category->GetTabName() : FText());
    if (bGemTab) {
        int64 Count = 0;
        for (const auto &Entry : Category->Slots) {
            if (Entry) Count += Entry->GetQuantity();
        }
        PackCount->SetText(FText::AsNumber(Count));
    } else {
        PackCount->SetText(FText::Format(LOCTEXT("Capacity", "{0} / {1}"),
            FText::AsNumber(Occupied), FText::AsNumber(Category ? Category->Slots.Num() : 0)));
    }
    const bool bEmpty = bGemTab && !Occupied;
    EmptyGems->SetText(bFitting ? LOCTEXT("NoFit", "Nothing fits this socket") : LOCTEXT("NoGems", "No gems"));
    UMythicUIManagerSubsystem::Transition(EmptyGems, bEmpty ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Wallet->SetAmount(View->TotalCurrency);
    UpdateSortButton();
}

void UMythicBackpackWidget::SelectCategory(UObject *Item) {
    if (bRefreshInProgress || bFitting) return;
    auto *Tab = Cast<UInventoryTabVM>(Item);
    if (!Tab || !Categories.Contains(Tab)) return;
    if (auto *View = BoundInventory.Get()) View->RememberCategory();
    if (DisplayedTab.Get() == Tab) return;
    ChooseTab(Tab, true);
    OnChooseCategory.ExecuteIfBound();
}

void UMythicBackpackWidget::ChooseTab(UInventoryTabVM *Tab, bool bPlayFeedback) {
    auto *View = BoundInventory.Get();
    if (!View || !View->SelectionVM || (Tab && !Categories.Contains(Tab))) return;
    TGuardValue Guard(bRefreshInProgress, true);
    View->SelectionVM->SetSelectedTabVM(Tab);
    if (Tab == Gems && Gems) GatherGemSlots();
    if (Compartments->GetSelectedItem() != Tab) Compartments->SetSelectedItem(Tab);
    const bool bChanged = DisplayedTab.Get() != Tab;
    const int32 Capacity = Tab ? Tab->Slots.Num() : 0;
    // The filtered gem tab loses the pocket itself when its last stone leaves.
    auto *Selected = Cast<UItemSlotVM>(BagGrid->GetSelectedItem());
    const int32 Departed = !bChanged && !bFitting && Tab == Gems && Selected && !Tab->Slots.Contains(Selected)
        ? BagGrid->GetIndexForItem(Selected) : INDEX_NONE;
    if (bChanged) BagGrid->ScrollToTop();
    if (bChanged || Capacity != BagGrid->GetNumItems()) ResizePockets(FMath::Max(1, Capacity));
    if (!Tab) {
        BagGrid->ClearListItems();
    } else {
        if (bChanged) BagGrid->ClearSelection();
        if (bChanged || !Algo::Compare(BagGrid->GetListItems(), Tab->Slots)) BagGrid->SetListItems(Tab->Slots);
        Compartments->ScrollIndexIntoView(Compartments->GetIndexForItem(Tab));
        if (bChanged && bPlayFeedback) {
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
            const auto *Settings = UMythicUserSettings::Get();
            if (Browse && (!Settings || !Settings->GetReducedInterfaceMotion())) PlayAnimation(Browse);
        }
    }
    DisplayedTab = Tab;
    if (Departed != INDEX_NONE) {
        if (Capacity) {
            const int32 Index = FMath::Min(Departed, Capacity - 1);
            BagGrid->SetSelectedIndex(Index);
            if (!HasCategoryFocus()) BagGrid->NavigateToIndex(Index);
            OnPocketReplaced.ExecuteIfBound();
        } else {
            BagGrid->ClearSelection();
            Compartments->SetUserFocus(GetOwningPlayer());
        }
    }
    RefreshTotals();
}

int32 UMythicBackpackWidget::PreviousPocketIndex() const {
    if (bFitting) return INDEX_NONE;
    auto *Remembered = PocketByTab.FindRef(DisplayedTab).Get();
    return Remembered ? BagGrid->GetIndexForItem(Remembered) : INDEX_NONE;
}

UWidget *UMythicBackpackWidget::ReturnToPockets(EUINavigation Direction) {
    return FocusPocket(Direction, false);
}

UWidget *UMythicBackpackWidget::FocusPocket(EUINavigation Direction, bool bPreferGoods) {
    if (!BagGrid->GetNumItems()) return Compartments;
    auto *Item = BagGrid->GetItemAt(PreviousPocketIndex());
    if (!UMythicCollectionBar::IsInView(*BagGrid, Item)) {
        // The pool can recycle the last pocket while a rune or ability has focus.
        const bool bFromBelow = Direction == EUINavigation::Up;
        int32 Best = INDEX_NONE;
        for (auto *Entry : BagGrid->GetDisplayedEntryWidgets()) {
            auto *Candidate = UUserObjectListEntryLibrary::GetListItemObject(Entry);
            if (!UMythicCollectionBar::IsInView(*BagGrid, Candidate)) continue;
            const int32 Index = BagGrid->GetIndexForItem(Candidate);
            if (Best == INDEX_NONE || (bFromBelow ? Index > Best : Index < Best)) Best = Index;
        }
        Item = BagGrid->GetItemAt(FMath::Max(0, Best));
    }
    if (bPreferGoods && !Occupied(Item)) {
        for (auto *Entry : BagGrid->GetDisplayedEntryWidgets()) {
            auto *Candidate = UUserObjectListEntryLibrary::GetListItemObject(Entry);
            if (Occupied(Candidate) && UMythicCollectionBar::IsInView(*BagGrid, Candidate)) {
                Item = Candidate;
                break;
            }
        }
        if (!Occupied(Item)) {
            const int32 First = BagGrid->GetListItems().IndexOfByPredicate(Occupied);
            if (First == INDEX_NONE) return Compartments;
            Item = BagGrid->GetItemAt(First);
        }
    }
    // Focus alone leaves the last counter action live.
    BagGrid->SetSelectedItem(Item);
    if (auto *Entry = BagGrid->GetEntryWidgetFromItem(Item)) return Entry;
    BagGrid->NavigateToIndex(BagGrid->GetIndexForItem(Item));
    return BagGrid;
}

int32 UMythicBackpackWidget::NextOccupied(int32 Here, int32 Count, int32 Columns, EUINavigation Direction,
    TFunctionRef<bool(int32)> HasItem) {
    if (Here < 0 || Here >= Count || Columns <= 0) return INDEX_NONE;
    const int32 Column = Here % Columns;
    const int32 Row = Here - Column;
    const int32 Step = Direction == EUINavigation::Left || Direction == EUINavigation::Up ? -1 : 1;
    if (Direction == EUINavigation::Left || Direction == EUINavigation::Right) {
        for (int32 Next = Here + Step; Next >= Row && Next < Count && Next < Row + Columns; Next += Step) {
            if (HasItem(Next)) return Next;
        }
    } else if (Direction == EUINavigation::Up || Direction == EUINavigation::Down) {
        for (int32 Start = Row + Step * Columns; Start >= 0 && Start < Count; Start += Step * Columns) {
            int32 Closest = INDEX_NONE;
            const int32 Aim = Start + Column;
            const int32 End = FMath::Min(Start + Columns, Count);
            for (int32 Next = Start; Next < End; ++Next) {
                if (!HasItem(Next)) continue;
                if (Closest == INDEX_NONE || FMath::Abs(Next - Aim) < FMath::Abs(Closest - Aim)) Closest = Next;
            }
            if (Closest != INDEX_NONE) return Closest;
        }
    }
    return INDEX_NONE;
}

TPair<UTileView *, int32> UMythicBackpackWidget::FirstEquipment() const {
    for (UTileView *Rail : SlotViews) {
        if (Rail == BagGrid) continue;
        const int32 First = Rail->GetListItems().IndexOfByPredicate(Occupied);
        if (First != INDEX_NONE) return {Rail, First};
    }
    return {nullptr, INDEX_NONE};
}

UMythicBackpackWidget::ECounterStep UMythicBackpackWidget::NavigateAtCounter(UListView &List, EUINavigation Direction) {
    if (Direction != EUINavigation::Left && Direction != EUINavigation::Right &&
        Direction != EUINavigation::Up && Direction != EUINavigation::Down) return ECounterStep::Default;
    const bool bPack = &List == BagGrid.Get();
    if (!bPack && &List != Tools.Get() && &List != Pouches.Get()) return ECounterStep::Default;
    const int32 Here = List.GetIndexForItem(List.GetSelectedItem());
    if (Here == INDEX_NONE) return ECounterStep::Default;
    const int32 Count = List.GetNumItems();
    const int32 Columns = bPack ? PocketColumns() : Count;
    const int32 Next = NextOccupied(Here, Count, Columns, Direction, [&List](int32 Index) { return Occupied(List.GetItemAt(Index)); });
    if (Next != INDEX_NONE) return SelectAtCounter(List, Next);
    if (Direction == EUINavigation::Right) {
        if (&List == Tools.Get()) {
            const int32 Pouch = Pouches->GetListItems().IndexOfByPredicate(Occupied);
            if (Pouch != INDEX_NONE) return SelectAtCounter(*Pouches, Pouch);
        }
        return ECounterStep::Stock;
    }
    if (!bPack) {
        if (Direction != EUINavigation::Up) return ECounterStep::Default;
        UTileView *Above = &List == Tools.Get() ? WornGrid.Get() : Accessories.Get();
        const int32 First = Above->GetListItems().IndexOfByPredicate(Occupied);
        if (First != INDEX_NONE) return SelectAtCounter(*Above, First);
        auto *Target = FocusPocket(Direction, true);
        if (Target == Compartments) return ECounterStep::Categories;
        Target->SetUserFocus(GetOwningPlayer());
        return ECounterStep::Handled;
    }
    if (Direction == EUINavigation::Up) return ECounterStep::Categories;
    if (Direction == EUINavigation::Down) {
        const auto First = FirstEquipment();
        if (First.Key) return SelectAtCounter(*First.Key, First.Value);
    }
    return ECounterStep::Handled;
}

bool UMythicBackpackWidget::HasCategoryFocus() const {
    return Compartments->HasAnyUserFocus() || Compartments->HasFocusedDescendants();
}

FText UMythicBackpackWidget::CategoryAction(bool bAtCounter) const {
    if (bAtCounter && !BagGrid->GetListItems().ContainsByPredicate(Occupied)) {
        return FirstEquipment().Key ? LOCTEXT("BrowseEquipment", "Equipment") : FText();
    }
    return BagGrid->GetNumItems() ? LOCTEXT("BrowseCategory", "Browse") : FText();
}

void UMythicBackpackWidget::OpenCategory(bool bAtCounter) {
    auto *Target = FocusPocket(EUINavigation::Down, bAtCounter);
    if (Target != Compartments) {
        Target->SetUserFocus(GetOwningPlayer());
    } else if (bAtCounter) {
        const auto First = FirstEquipment();
        if (First.Key) SelectAtCounter(*First.Key, First.Value);
    }
}

void UMythicBackpackWidget::CycleCategory(int32 Step) {
    if (bFitting || Categories.Num() < 2) return;
    const int32 Count = Categories.Num();
    const int32 Current = Categories.IndexOfByKey(DisplayedTab.Get());
    const int32 Next = (Current + Step + Count) % Count;
    SelectCategory(Categories[Next]);
    if (BagGrid->GetNumItems()) {
        const int32 Index = FMath::Max(0, PreviousPocketIndex());
        BagGrid->SetSelectedIndex(Index);
        BagGrid->NavigateToIndex(Index);
    } else {
        Compartments->SetFocus();
    }
}

void UMythicBackpackWidget::RevealItem(const FGuid &ItemId) {
    auto *View = BoundInventory.Get();
    auto *ItemSlot = View && ItemId.IsValid() ? View->FindSlotByItemGuid(ItemId) : nullptr;
    if (!ItemSlot) return;
    if (DisplayedTab.Get() == Gems && Gems->Slots.Contains(ItemSlot)) return;
    for (UInventoryTabVM *Tab : View->InventoryTabs) {
        if (Tab && Tab->Slots.Contains(ItemSlot)) {
            ChooseTab(Tab, false);
            return;
        }
    }
}

void UMythicBackpackWidget::GatherGemSlots() {
    TArray<UMythicItemInstance *> Items;
    FMythicGemSelection::CollectGems(GetOwningPlayer(), Items, StoneRestriction, FittingHost.Get());
    Items.Sort([](const UMythicItemInstance &A, const UMythicItemInstance &B) {
        const auto Left = FMythicGemSelection::GetGemType(&A).GetTagName();
        const auto Right = FMythicGemSelection::GetGemType(&B).GetTagName();
        if (Left != Right) return Left.LexicalLess(Right);
        return UMythicInventoryComponent::SortsBefore(A, B, ESortMode::ByRarity);
    });
    TArray<TObjectPtr<UItemSlotVM>> Slots;
    Slots.Reserve(Items.Num());
    for (auto *Item : Items) {
        auto *Inventory = Item->GetInventoryComponent();
        auto *View = Inventory ? Inventory->GetViewModel() : nullptr;
        const int32 Position = Item->GetSlot();
        if (View && View->AbsoluteIndexToSlotVM.IsValidIndex(Position)) {
            auto *Entry = View->AbsoluteIndexToSlotVM[Position].Get();
            if (Entry && Entry->TryGetItemInstance() == Item) Slots.Add(Entry);
        }
    }
    Gems->SetSlots(MoveTemp(Slots));
}

void UMythicBackpackWidget::OnSlotUpdated(int32) {
    if (DisplayedTab.Get() != Gems || bGemsDirty) return;
    // One sort can move every stack.
    bGemsDirty = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::RefreshGemSlots));
}

void UMythicBackpackWidget::RefreshGemSlots() {
    bGemsDirty = false;
    if (!IsActivated() || DisplayedTab.Get() != Gems) return;
    ChooseTab(Gems, false);
}

void UMythicBackpackWidget::BrowseGems(UMythicItemInstance *Host, FGameplayTag Restriction) {
    if (!bFitting) {
        PreviousTab = DisplayedTab;
        PreviousOffset = BagGrid->GetScrollOffset();
    }
    bFitting = true;
    StoneRestriction = Restriction;
    FittingHost = Host;
    ChooseTab(Gems, false);
    BagGrid->ScrollToTop();
    for (auto Direction : {EUINavigation::Left, EUINavigation::Right, EUINavigation::Up, EUINavigation::Down}) {
        BagGrid->SetNavigationRuleBase(Direction, EUINavigationRule::Stop);
    }
    Compartments->SetVisibility(ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(PreviousCategoryGlyph, ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(NextCategoryGlyph, ESlateVisibility::Collapsed);
    if (BagGrid->GetNumItems()) {
        BagGrid->SetSelectedIndex(0);
        BagGrid->NavigateToIndex(0);
    }
}

void UMythicBackpackWidget::ReturnFromGems() {
    if (!bFitting) return;
    bFitting = false;
    StoneRestriction = {};
    FittingHost.Reset();
    Compartments->SetVisibility(ESlateVisibility::Visible);
    UMythicUIManagerSubsystem::Transition(PreviousCategoryGlyph, ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(NextCategoryGlyph, ESlateVisibility::HitTestInvisible);
    BagGrid->SetNavigationRuleBase(EUINavigation::Left, EUINavigationRule::Escape);
    BagGrid->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Escape);
    BagGrid->SetNavigationRuleExplicit(EUINavigation::Right, WornGrid);
    BagGrid->SetNavigationRuleExplicit(EUINavigation::Up, Compartments);
    if (PreviousTab.IsValid() && Categories.Contains(PreviousTab.Get())) ChooseTab(PreviousTab.Get(), false);
    else RefreshPack();
    BagGrid->SetScrollOffset(PreviousOffset);
    PreviousTab.Reset();
}

void UMythicBackpackWidget::DragAcrossCategory(UObject *Category) {
    if (bFitting || Category == DisplayedTab.Get()) return;
    if (auto *Tab = Cast<UInventoryTabVM>(Category)) ChooseTab(Tab, true);
}

void UMythicPackTab::BindCaption(UListView &Tabs, UWidget &Current, UTextBlock &Preview) {
    const auto Restore = [&Current, &Preview] {
        if (!Preview.IsVisible()) return;
        UMythicUIManagerSubsystem::Transition(&Preview, ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::Transition(&Current, ESlateVisibility::HitTestInvisible);
    };
    Tabs.OnItemIsHoveredChanged().AddWeakLambda(&Preview, [&Tabs, &Current, &Preview, Restore](UObject *Item, bool bOver) {
        if (!bOver || !Item || Item == Tabs.GetSelectedItem()) return Restore();
        if (!UMythicUIActionRouter::IsPointerMoving(Tabs.GetOwningLocalPlayer())) return;
        Preview.SetText(CastChecked<UInventoryTabVM>(Item)->GetTabName());
        UMythicUIManagerSubsystem::Transition(&Current, ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::Transition(&Preview, ESlateVisibility::HitTestInvisible);
    });
    Tabs.OnItemSelectionChanged().AddWeakLambda(&Preview, [Restore](UObject *) { Restore(); });
    if (auto *Input = UCommonInputSubsystem::Get(Tabs.GetOwningLocalPlayer())) {
        Input->OnInputMethodChangedNative.AddWeakLambda(&Preview, [Restore](ECommonInputType) { Restore(); });
    }
}

void UMythicPackTab::NativeOnListItemObjectSet(UObject *Item) {
    Super::NativeOnListItemObjectSet(Item);
#if WITH_ACCESSIBILITY
    if (auto Row = GetCachedWidget()) {
        Row->SetAccessibleBehavior(EAccessibleBehavior::Custom, CastChecked<UInventoryTabVM>(Item)->GetTabName());
    }
#endif
}

void UMythicPackTab::NativeOnEntryReleased() {
    UMythicUIManagerSubsystem::CancelTransition(FocusMark);
    FocusMark->SetVisibility(ESlateVisibility::Collapsed);
    Super::NativeOnEntryReleased();
}

void UMythicPackTab::RefreshCategoryActions(bool bFocused) {
    UMythicUIManagerSubsystem::Transition(FocusMark, bFocused ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const auto *List = GetOwningListView();
    const auto *Pack = List ? List->GetTypedOuter<UMythicBackpackWidget>() : nullptr;
    // Slate is still moving focus. Resolve the action after it reaches the destination.
    if (Pack && Pack->OnCategoryFocusChanged.IsBound()) UMythicUIManagerSubsystem::NextFrame(Pack->OnCategoryFocusChanged);
}

void UMythicPackTab::NativeOnAddedToFocusPath(const FFocusEvent &Event) {
    Super::NativeOnAddedToFocusPath(Event);
    RefreshCategoryActions(true);
}

void UMythicPackTab::NativeOnRemovedFromFocusPath(const FFocusEvent &Event) {
    Super::NativeOnRemovedFromFocusPath(Event);
    RefreshCategoryActions(false);
}

void UMythicPackTab::NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    Super::NativeOnDragEnter(Geometry, Event, Operation);
    const auto *Drag = Cast<UMythicSlotDrag>(Operation);
    if (Drag && Drag->SourcePack.IsValid() && GetOwningListView() == Drag->SourcePack->GetCategories()) {
        Drag->SourcePack->DragAcrossCategory(GetListItem<UObject>());
    }
}

bool UMythicPackTab::NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    return Operation && Operation->IsA<UMythicSlotDrag>();
}

void UMythicInventoryCell::NativeOnListItemObjectSet(UObject *Object) {
    UnbindSlot();
    auto *Model = CastChecked<UItemSlotVM>(Object);
    ItemSlot = Model;
    bOccupiedSlot = Model->TryGetItemInstance() && Model->GetQuantity() > 0;
    Super::NativeOnListItemObjectSet(Object);
    using FFields = UItemSlotVM::FFieldNotificationClassDescriptor;
    const auto Changed = INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateWeakLambda(
        this, [this](UObject *, UE::FieldNotification::FFieldId) { RefreshMarks(); });
    for (const auto Field : {FFields::IsBroken, FFields::IsManuallyMarkedJunk, FFields::Rarity, FFields::Quantity, FFields::ItemName,
                             FFields::Icon, FFields::EmptySlotIcon, FFields::QuantityText, FFields::ItemType}) {
        Model->AddFieldValueChangedDelegate(Field, Changed);
    }
    RefreshMarks();
}

void UMythicInventoryCell::PaintSelection(bool bSelected) {
    Super::PaintSelection(bSelected && bOccupiedSlot);
    UMythicUIManagerSubsystem::Transition(EmptyFocus,
        bSelected && !bOccupiedSlot ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicInventoryCell::RefreshQuantity() {
    const auto *QuantitySource = ItemSlot.Get();
    if (!bOccupiedSlot || !QuantitySource) {
        StackLabel->SetText(FText::GetEmpty());
        return;
    }
    const auto *Bag = QuantitySource->GetParentInventoryVM();
    StackLabel->SetText(Bag ? Bag->PocketQuantity(*QuantitySource) : QuantitySource->GetQuantityText());
}

void UMythicInventoryCell::RefreshMarks() {
    const auto *Model = ItemSlot.Get();
    if (!Model) return;
    const auto *Item = Model->TryGetItemInstance();
    const bool bOccupied = Item && Model->GetQuantity() > 0;
    if (bOccupiedSlot != bOccupied) {
        bOccupiedSlot = bOccupied;
        PaintSelection(IsListItemSelected());
    }
    IconImage->SetItem(bOccupied ? Item->GetItemDefinition() : nullptr);
    RefreshQuantity();
    auto *Placeholder = bOccupied ? nullptr : Model->GetEmptySlotIcon();
    GhostIcon->SetVisibility(Placeholder ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    GhostIcon->SetBrushFromTexture(Placeholder);
    BrokenMark->SetVisibility(bOccupied && Model->GetIsBroken() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const auto *Preferences = UMythicUserSettings::Get();
    const bool bDiscard = bOccupied && Model->GetIsManuallyMarkedJunk();
    const bool bSameItem = bOccupied && PaintedItem.IsValid() && PaintedItem == Item->GetItemInstanceGuid();
    PaintedItem = bOccupied ? Item->GetItemInstanceGuid() : FGuid();
    const float Dim = Preferences && Preferences->GetHighContrastInterface() ? DiscardContrastOpacity : DiscardOpacity;
    auto Paint = [bSameItem](UWidget *Part, bool bShow, float Opacity) {
        const auto Target = bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
        if (bSameItem) {
            UMythicUIManagerSubsystem::Transition(Part, Target, {}, Opacity);
        } else {
            UMythicUIManagerSubsystem::CancelTransition(Part);
            Part->SetVisibility(Target);
            Part->SetRenderOpacity(bShow ? Opacity : 0.f);
        }
    };
    Paint(IconImage, bOccupied, bDiscard ? Dim : 1.f);
    Paint(Pocket, true, bDiscard ? Dim : 1.f);
    Paint(JunkMark, bDiscard, 1.f);
    const int32 Marks = bOccupied ? static_cast<int32>(Model->GetRarity()) : 0;
    auto *List = GetOwningListView();
    const auto *Pack = List ? List->GetTypedOuter<UMythicBackpackWidget>() : nullptr;
    const bool bLoose = Pack && List != Pack->GetPackGrid();
    const FLinearColor Backing = Model->GetBackgroundColor().GetSpecifiedColor();
    PaintPocket(*Pocket, *TierMarks, bOccupied ? FMythicSignalPalette::Rank(Marks, Backing) : Backing, Marks,
                Model->GetAbsoluteIndex(), bLoose, bOccupied);
}

void UMythicInventoryCell::UnbindSlot() {
    PressedItem = {};
    bFits = bDragTarget = false;
    PaintedItem.Invalidate();
    UMythicUIManagerSubsystem::CancelTransition(IconImage);
    UMythicUIManagerSubsystem::CancelTransition(Pocket);
    UMythicUIManagerSubsystem::CancelTransition(JunkMark);
    for (UImage *Cue : {EmptyFocus.Get(), FitMark.Get(), RejectMark.Get(), TargetLight.Get()}) {
        if (!Cue) continue;
        UMythicUIManagerSubsystem::CancelTransition(Cue);
        Cue->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (auto *Model = ItemSlot.Get()) Model->RemoveAllFieldValueChangedDelegates(this);
    ItemSlot.Reset();
}

void UMythicInventoryCell::NativeOnEntryReleased() {
    UnbindSlot();
    Super::NativeOnEntryReleased();
}

void UMythicBackpackWidget::HighlightEquipment(TConstArrayView<int32> Positions) {
    for (UTileView *List : SlotViews) {
        if (!List || List == BagGrid) continue;
        for (UUserWidget *Entry : List->GetDisplayedEntryWidgets()) {
            if (auto *Cell = Cast<UMythicInventoryCell>(Entry)) Cell->ShowFit(Positions);
        }
    }
}

void UMythicInventoryCell::PreviewTarget(bool bAccept, bool bReject) {
    auto Show = [](UImage *Cue, bool bOn) {
        UMythicUIManagerSubsystem::Transition(Cue, bOn ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    };
    Show(FitMark, bAccept);
    Show(RejectMark, bReject);
    if (bAccept || bReject) {
        const auto &Style = FMythicUIStyle::Get();
        TargetLight->SetColorAndOpacity(bReject ? FMythicSignalPalette::Signal(EMythicSignalRole::Harm, Style.Negative) : Style.Ink);
    }
    Show(TargetLight, bAccept || bReject);
}

void UMythicInventoryCell::ShowFit(TConstArrayView<int32> Positions) {
    const auto *Entry = ItemSlot.Get();
    const bool bNext = Entry && Positions.Contains(Entry->GetAbsoluteIndex());
    if (bNext == bFits) return;
    bFits = bNext;
    if (!bDragTarget) PreviewTarget(bFits, false);
}

FReply UMythicInventoryCell::NativeOnPreviewMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) {
    auto *List = Cast<UListView>(GetOwningListView());
    auto *Pack = List ? List->GetTypedOuter<UMythicBackpackWidget>() : nullptr;
    auto *Model = ItemSlot.Get();
    auto *Inventory = Model ? Model->TryGetOwningInventoryComponent() : nullptr;
    if (!Pack || !Pack->OnActivateItem.IsBound() || !Inventory || !Model->TryGetItemInstance()
        || Event.GetEffectingButton() != EKeys::LeftMouseButton) {
        return Super::NativeOnPreviewMouseButtonDown(Geometry, Event);
    }
    PressedItem = Inventory->LocateItem(Model->GetAbsoluteIndex());
    if (!PressMatches()) return FReply::Handled();
    List->SetSelectedItem(Model);
    Press(true);
    const auto Cell = TakeWidget();
    auto Reply = FReply::Handled().CaptureMouse(Cell);
    if (Pack->OnMove.IsBound()) Reply.DetectDrag(Cell, Event.GetEffectingButton());
    return Reply;
}

bool UMythicInventoryCell::PressMatches() const {
    const auto *Entry = ItemSlot.Get();
    return Entry && PressedItem.IsStructurallyValid() && Entry->GetAbsoluteIndex() == PressedItem.SlotIndex
        && Entry->TryGetOwningInventoryComponent() == PressedItem.Inventory
        && IsValid(PressedItem.ExpectedItem) && Entry->TryGetItemInstance() == PressedItem.ExpectedItem
        && PressedItem.ExpectedItem->GetStacks() == PressedItem.ExpectedQuantity;
}

FReply UMythicInventoryCell::NativeOnMouseButtonUp(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !PressedItem.IsStructurallyValid()) {
        return Super::NativeOnMouseButtonUp(Geometry, Event);
    }
    Press(false);
    auto *List = GetOwningListView();
    auto *Pack = List ? List->GetTypedOuter<UMythicBackpackWidget>() : nullptr;
    const bool bClick = HasMouseCapture() && PressMatches() && Geometry.IsUnderLocation(Event.GetScreenSpacePosition());
    PressedItem = {};
    if (bClick && Pack) Pack->OnActivateItem.ExecuteIfBound(ItemSlot.Get());
    return FReply::Handled().ReleaseMouseCapture();
}

void UMythicInventoryCell::NativeOnMouseCaptureLost(const FCaptureLostEvent &CaptureLostEvent) {
    Super::NativeOnMouseCaptureLost(CaptureLostEvent);
    if (PressedItem.IsStructurallyValid()) {
        PressedItem = {};
        Press(false);
    }
}

FVector2D UMythicBackpackWidget::CarrySize(const FGeometry &Icon, FVector2D Natural, float Dpi) {
    const FVector2D Local = Icon.GetLocalSize();
    if (Dpi <= 0.f || Local.X <= 0. || Local.Y <= 0.) return FVector2D::ZeroVector;
    if (Natural.X <= 0. || Natural.Y <= 0.) Natural = Local;
    const auto &Transform = Icon.GetAccumulatedRenderTransform();
    const double Width = Transform.TransformVector(FVector2f(1.f, 0.f)).Size() * Local.X;
    const double Height = Transform.TransformVector(FVector2f(0.f, 1.f)).Size() * Local.Y;
    return Natural * (FMath::Min(Width / Natural.X, Height / Natural.Y) / Dpi);
}

UWidget *UMythicBackpackWidget::Carry(const UMythicIllustration &Source, const UMythicItemInstance &Item) {
    const FVector2D Size = CarrySize(Source.GetCachedGeometry(), Source.GetBrush().GetImageSize(),
                                     UWidgetLayoutLibrary::GetViewportScale(this));
    if (Size.IsNearlyZero()) return nullptr;
    CarriedItem->SetDesiredSizeOverride(Size);
    if (Source.GetBrush().GetResourceObject()) CarriedItem->SetBrush(Source.GetBrush());
    else CarriedItem->SetItem(Item.GetItemDefinition());
    CarriedItem->SetColorAndOpacity(Source.GetColorAndOpacity());
    CarriedItem->SetRenderOpacity(Source.GetRenderOpacity());
    CarriedItem->SetVisibility(ESlateVisibility::HitTestInvisible);
    return CarriedItem;
}

void UMythicSlotDrag::DragCancelled_Implementation(const FPointerEvent &PointerEvent) {
    UMythicInterfaceAudioSubsystem::Respond(SourcePack.Get(), EMythicInterfaceSound::Release);
    Super::DragCancelled_Implementation(PointerEvent);
}

void UMythicInventoryCell::NativeOnDragDetected(const FGeometry &Geometry, const FPointerEvent &Event,
                                               UDragDropOperation *&Operation) {
    Press(false);
    if (!PressMatches()) {
        PressedItem = {};
        return;
    }
    auto *List = GetOwningListView();
    auto *Pack = List ? List->GetTypedOuter<UMythicBackpackWidget>() : nullptr;
    auto *Visual = Pack ? Pack->Carry(*IconImage, *PressedItem.ExpectedItem) : nullptr;
    if (!Visual) {
        PressedItem = {};
        return;
    }
    auto *Drag = NewObject<UMythicSlotDrag>();
    Drag->Source = PressedItem;
    PressedItem = {};
    Drag->SourcePack = Pack;
    Drag->DefaultDragVisual = Visual;
    Drag->Pivot = EDragPivot::TopLeft;
    Drag->Offset = DragClearance;
    Operation = Drag;
}

void UMythicInventoryCell::NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    Super::NativeOnDragEnter(Geometry, Event, Operation);
    auto *Drag = Cast<UMythicSlotDrag>(Operation);
    auto *Pack = Drag ? Drag->SourcePack.Get() : nullptr;
    auto *Model = ItemSlot.Get();
    if (!Pack || !Model || !Pack->OnCheckMove.IsBound() || Model->GetAbsoluteIndex() == Drag->Source.SlotIndex) return;
    bDragTarget = true;
    const bool bAccept = Pack->OnCheckMove.Execute(Drag->Source, Model->GetAbsoluteIndex());
    PreviewTarget(bAccept, !bAccept);
}

void UMythicInventoryCell::NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) {
    Super::NativeOnDragLeave(Event, Operation);
    if (!bDragTarget) return;
    bDragTarget = false;
    PreviewTarget(bFits, false);
}

bool UMythicInventoryCell::NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    auto *Drag = Cast<UMythicSlotDrag>(Operation);
    auto *Pack = Drag ? Drag->SourcePack.Get() : nullptr;
    auto *Model = ItemSlot.Get();
    if (!Drag) return Super::NativeOnDrop(Geometry, Event, Operation);
    bDragTarget = false;
    PreviewTarget(bFits, false);
    if (Model && Pack && Drag->Source.Inventory == Model->TryGetOwningInventoryComponent()) {
        Pack->OnMove.ExecuteIfBound(Drag->Source, Model->GetAbsoluteIndex());
    }
    return true;
}

void UMythicGroundDrop::NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    Super::NativeOnDragEnter(Geometry, Event, Operation);
    const auto *Drag = Cast<UMythicSlotDrag>(Operation);
    auto *Pack = Drag ? Drag->SourcePack.Get() : nullptr;
    if (Pack && Pack->OnCheckMove.IsBound() && Pack->OnCheckMove.Execute(Drag->Source, INDEX_NONE)) {
        UMythicUIManagerSubsystem::Transition(DropHint, ESlateVisibility::HitTestInvisible);
    }
}

void UMythicGroundDrop::NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) {
    Super::NativeOnDragLeave(Event, Operation);
    UMythicUIManagerSubsystem::Transition(DropHint, ESlateVisibility::Collapsed);
}

bool UMythicGroundDrop::NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    const auto *Drag = Cast<UMythicSlotDrag>(Operation);
    UMythicUIManagerSubsystem::Transition(DropHint, ESlateVisibility::Collapsed);
    if (!Drag) return Super::NativeOnDrop(Geometry, Event, Operation);
    if (auto *Pack = Drag->SourcePack.Get()) Pack->OnMove.ExecuteIfBound(Drag->Source, INDEX_NONE);
    return true;
}

#undef LOCTEXT_NAMESPACE
