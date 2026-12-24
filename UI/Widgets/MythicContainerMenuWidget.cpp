#include "UI/Widgets/MythicContainerMenuWidget.h"

#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"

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
    Refresh();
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
    // One trade or transfer updates several slots. Redraw once after the last one.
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
