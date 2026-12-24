#include "UI/Widgets/MythicContainerMenuWidget.h"

#include "Components/TextBlock.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/MythicControlsComponent.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"

namespace {
void SelectListRow(UListView &List, const int32 Index) {
    List.SetSelectedIndex(Index);
    // Only a row with the focus is framed.
    List.NavigateToIndex(Index);
}
}

void UMythicContainerMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    UMythicContainerInventory *Opened = Player ? Player->GetOpenContainer() : nullptr;
    if (!Opened) {
        DeactivateWidget();
        return;
    }
    Container = Opened;
    Patron = Player;
    VisitNumber = Player->GetContainerVisitNumber();
    Player->OnContainerVisitChanged.AddUObject(this, &ThisClass::DeactivateWidget);
    Watch(Opened);
    for (UMythicInventoryComponent *Inventory : Player->GetInventoryView()) {
        Watch(Inventory);
    }
    AcceptBinding = BindKey(ICommonInputModule::GetSettings().GetEnhancedInputClickAction(), &ThisClass::Accept);
    InteractBinding = BindKey(Player->ControlsComponent->GetInputAction(EMythicControl::Interact), &ThisClass::Interact);
    Refresh();
}

FUIActionBindingHandle UMythicContainerMenuWidget::BindKey(const UInputAction *Action, void (ThisClass::*Press)()) {
    if (!Action) return {};
    FBindUIActionArgs Args(Action, true, FSimpleDelegate::CreateUObject(this, Press));
    Args.InputMode = ECommonInputMode::Menu;
    return RegisterUIActionBinding(Args);
}

void UMythicContainerMenuWidget::SetLists(std::initializer_list<UListView *> InLists) {
    for (UListView *List : InLists) {
        Lists.Add(List);
        List->OnItemSelectionChanged().AddUObject(this, &ThisClass::HandleItemSelected, List);
        // A row of text and pictures lets the mouse through unless the row itself can be hit.
        List->OnEntryWidgetGenerated().AddLambda([](UUserWidget &Row) { Row.SetVisibility(ESlateVisibility::Visible); });
    }
}

void UMythicContainerMenuWidget::KeepPlace(UListView &List, UTextBlock &Empty, const int32 Selected) {
    const int32 Rows = List.GetNumItems();
    // An empty list leaves its room to the others. The list the player is on stays, to hold the focus.
    const auto EmptyList = &List == CurrentList ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    List.SetVisibility(Rows ? ESlateVisibility::Visible : EmptyList);
    Empty.SetVisibility(Rows ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!Rows) {
        // An emptied list keeps the selection of a row that has left.
        List.ClearSelection();
    } else if (Selected != INDEX_NONE) {
        SelectListRow(List, FMath::Min(Selected, Rows - 1));
    }
}

void UMythicContainerMenuWidget::ShowSelection() {
    if (!CurrentList) {
        const auto *Filled = Lists.FindByPredicate([](const UListView *List) { return List->GetNumItems() > 0; });
        CurrentList = Filled ? *Filled : Lists.Last();
    }
    if (!CurrentList->GetNumItems()) {
        CurrentList->SetVisibility(ESlateVisibility::HitTestInvisible);
        CurrentList->SetFocus();
    } else if (!CurrentList->GetSelectedItem()) {
        SelectListRow(*CurrentList, 0);
    }
    ShowActions();
}

void UMythicContainerMenuWidget::HandleItemSelected(UObject *Item, UListView *List) {
    if (Item) {
        CurrentList = List;
        for (UListView *Other : Lists) {
            if (Other != List) Other->ClearSelection();
        }
        ShowActions();
    }
}

void UMythicContainerMenuWidget::ShowActions() {
    ShowDetails();
    AcceptBinding.SetDisplayName(GetAcceptLabel());
    AcceptBinding.SetDisplayInActionBar(CanAccept());
    InteractBinding.SetDisplayName(GetInteractLabel());
    InteractBinding.SetDisplayInActionBar(CanInteract());
}

void UMythicContainerMenuWidget::NativeOnDeactivated() {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(PendingRefresh);
    }
    for (const auto &Weak : WatchedInventories) {
        if (UMythicInventoryComponent *Inventory = Weak.Get()) {
            Inventory->OnSlotUpdated.RemoveDynamic(this, &ThisClass::HandleSlotUpdated);
        }
    }
    WatchedInventories.Reset();
    if (AMythicPlayerController *Player = Patron.Get()) {
        Player->OnContainerVisitChanged.RemoveAll(this);
        Player->ServerCloseContainer(VisitNumber);
    }
    AcceptBinding.Unregister();
    InteractBinding.Unregister();
    for (UListView *List : Lists) List->ClearSelection();
    CurrentList = nullptr;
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
    if (!PendingRefresh.IsValid()) {
        PendingRefresh = GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::RefreshNow);
    }
}

void UMythicContainerMenuWidget::RefreshNow() {
    PendingRefresh.Invalidate();
    if (Container.IsValid() && Patron.IsValid()) {
        Refresh();
    } else {
        DeactivateWidget();
    }
}
