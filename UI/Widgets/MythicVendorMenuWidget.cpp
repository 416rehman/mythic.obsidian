// Copyright Stellar Games. All Rights Reserved.

#include "MythicVendorMenuWidget.h"

#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "TimerManager.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Player/MythicPlayerController.h"

void UMythicVendorMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    AMythicPlayerController *Patron = GetOwningPlayer<AMythicPlayerController>();
    AMythicVendor *Vendor = Patron ? Cast<AMythicVendor>(Patron->ActiveContainer.Get()) : nullptr;
    if (!Vendor || !Vendor->IsAvailable()) {
        if (Vendor) Patron->ActiveContainer.Reset();
        DeactivateWidget();
        return;
    }
    BoundVendor = Vendor;
    Vendor->OnClosed.AddUObject(this, &ThisClass::DeactivateWidget);
    BoundPatron = Patron;
    if (!ViewModel) {
        ViewModel = UVendorMenuVM::CreateVendorMenuVM(this);
    }

    Watch(Vendor->GetContainerInventory());
    for (UMythicInventoryComponent *Inventory : Patron->GetInventoryView()) {
        Watch(Inventory);
    }
    Refresh();
}

void UMythicVendorMenuWidget::Watch(UMythicInventoryComponent *Inventory) {
    if (Inventory && !WatchedInventories.Contains(Inventory)) {
        Inventory->OnSlotUpdated.AddDynamic(this, &UMythicVendorMenuWidget::HandleSlotUpdated);
        WatchedInventories.Add(Inventory);
    }
}

void UMythicVendorMenuWidget::NativeOnDeactivated() {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(PendingRefresh);
    }
    for (const auto &Weak : WatchedInventories) {
        if (UMythicInventoryComponent *Inventory = Weak.Get()) {
            Inventory->OnSlotUpdated.RemoveDynamic(this, &UMythicVendorMenuWidget::HandleSlotUpdated);
        }
    }
    WatchedInventories.Reset();
    if (auto* Vendor = BoundVendor.Get()) {
        Vendor->OnClosed.RemoveAll(this);
        if (auto* Patron = BoundPatron.Get()) {
            Patron->ServerCloseContainer(Vendor);
            if (Patron->ActiveContainer.Get() == Vendor) Patron->ActiveContainer.Reset();
        }
    }
    BoundVendor.Reset();
    BoundPatron.Reset();
    Super::NativeOnDeactivated();
}

UWidget *UMythicVendorMenuWidget::NativeGetDesiredFocusTarget() const {
    return StockList && StockList->GetNumItems() ? StockList.Get() : SellList.Get();
}

void UMythicVendorMenuWidget::HandleSlotUpdated(int32 UpdatedSlotIndex) {
    // A purchase updates the stock, bag and purse together. Requote once after the last slot change.
    if (!PendingRefresh.IsValid()) {
        PendingRefresh = GetWorld()->GetTimerManager().SetTimerForNextTick(this, &UMythicVendorMenuWidget::Refresh);
    }
}

void UMythicVendorMenuWidget::Refresh() {
    PendingRefresh.Invalidate();
    if (!BoundVendor.IsValid() || !BoundPatron.IsValid()) {
        DeactivateWidget();
        return;
    }
    ViewModel->RefreshFromVendor(BoundVendor.Get(), BoundPatron.Get());
    Txt_VendorName->SetText(ViewModel->GetVendorName());
    Txt_Wallet->SetText(ViewModel->GetWalletText());
    Txt_Standing->SetText(ViewModel->GetStandingText());
    Txt_Standing->SetColorAndOpacity(ViewModel->GetStandingColor());

    auto Present = [](UListView &List, UTextBlock &Empty, const auto &Lines) {
        List.SetListItems(Lines);
        List.SetVisibility(Lines.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
        Empty.SetVisibility(Lines.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    };
    Present(*StockList, *Txt_StockEmpty, ViewModel->GetStockLines());
    Present(*SellList, *Txt_SellEmpty, ViewModel->GetSellLines());

    // The VM reuses lines. Slate only assigns new objects, so update retained visible rows in place.
    for (UUserWidget *Entry : StockList->GetDisplayedEntryWidgets()) {
        if (auto *Row = Cast<UMythicVendorStockRowBase>(Entry)) {
            Row->OnLineAssigned(Row->Line);
        }
    }
    for (UUserWidget *Entry : SellList->GetDisplayedEntryWidgets()) {
        if (auto *Row = Cast<UMythicVendorSellRowBase>(Entry)) {
            Row->OnSellLineAssigned(Row->SellLine);
        }
    }
}
