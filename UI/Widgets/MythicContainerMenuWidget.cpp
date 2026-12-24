#include "UI/Widgets/MythicContainerMenuWidget.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"

void UMythicContainerMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    auto *Player = GetOwningPlayer<AMythicPlayerController>();
    auto *Opened = Player ? Cast<AMythicStorageContainer>(Player->ActiveContainer.Get()) : nullptr;
    const APawn *Pawn = GetOwningPlayerPawn();
    if (!Opened || !Opened->IsAvailable() || !Pawn) {
        if (Opened) Player->ActiveContainer.Reset();
        DeactivateWidget();
        return;
    }
    Container = Opened;
    Patron = Player;
    WatchedBody = Pawn->GetRootComponent();
    WatchedBody->TransformUpdated.AddUObject(this, &ThisClass::HandlePawnMoved);
    Opened->OnClosed.AddUObject(this, &ThisClass::DeactivateWidget);
    Watch(Opened->GetContainerInventory());
    for (UMythicInventoryComponent *Inventory : Player->GetInventoryView()) {
        Watch(Inventory);
    }
    Refresh();
}

void UMythicContainerMenuWidget::NativeOnDeactivated() {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(PendingRefresh);
    }
    if (USceneComponent *Body = WatchedBody.Get()) {
        Body->TransformUpdated.RemoveAll(this);
    }
    for (const auto &Weak : WatchedInventories) {
        if (UMythicInventoryComponent *Inventory = Weak.Get()) {
            Inventory->OnSlotUpdated.RemoveDynamic(this, &ThisClass::HandleSlotUpdated);
        }
    }
    WatchedInventories.Reset();
    if (AMythicStorageContainer *Opened = Container.Get()) {
        Opened->OnClosed.RemoveAll(this);
        if (AMythicPlayerController *Player = Patron.Get()) {
            Player->ServerCloseContainer(Opened);
            if (Player->ActiveContainer.Get() == Opened) Player->ActiveContainer.Reset();
        }
    }
    Container.Reset();
    Patron.Reset();
    WatchedBody.Reset();
    Super::NativeOnDeactivated();
}

void UMythicContainerMenuWidget::Watch(UMythicInventoryComponent *Inventory) {
    if (Inventory && !WatchedInventories.Contains(Inventory)) {
        Inventory->OnSlotUpdated.AddDynamic(this, &ThisClass::HandleSlotUpdated);
        WatchedInventories.Add(Inventory);
    }
}

void UMythicContainerMenuWidget::HandlePawnMoved(USceneComponent *Body, EUpdateTransformFlags, ETeleportType) {
    if (!Container.IsValid() || !Container->IsActorInRange(Body->GetOwner())) {
        DeactivateWidget();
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
