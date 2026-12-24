// Copyright Stellar Games. All Rights Reserved.

#include "MythicVendorMenuWidget.h"

#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Player/MythicPlayerController.h"

#define LOCTEXT_NAMESPACE "Vendor"

void UMythicVendorMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ViewModel = UVendorMenuVM::CreateVendorMenuVM(this);
    SetLists({StockList, SellList});
}

void UMythicVendorMenuWidget::Refresh() {
    ViewModel->RefreshFromVendor(CastChecked<UMythicVendorInventory>(GetContainer()), GetPatron());
    Txt_VendorName->SetText(ViewModel->GetVendorName());
    Txt_Wallet->SetText(ViewModel->GetWalletText());
    Txt_Standing->SetText(ViewModel->GetStandingText());
    Txt_Standing->SetColorAndOpacity(ViewModel->GetStandingColor());

    ShowRows(*StockList, *Txt_StockEmpty, ViewModel->GetStockLines());
    ShowRows(*SellList, *Txt_SellEmpty, ViewModel->GetSellLines());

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
    ShowSelection();
}

FText UMythicVendorMenuWidget::GetAcceptLabel() const {
    return IsIn(*SellList) ? LOCTEXT("Sell", "Sell") : LOCTEXT("Buy", "Buy");
}

FText UMythicVendorMenuWidget::GetInteractLabel() const {
    return IsIn(*SellList) ? LOCTEXT("SellAll", "Sell all") : LOCTEXT("BuyAll", "Buy all");
}

bool UMythicVendorMenuWidget::CanAccept() const {
    // The server says why a purchase fails. It says nothing about goods this trader pays nothing for.
    const auto *Own = Cast<UVendorSellLineVM>(GetSelectedRow());
    return Super::CanAccept() && (!Own || Own->GetSellable());
}

bool UMythicVendorMenuWidget::CanInteract() const {
    if (const auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow())) return Goods->GetBuyHasStack();
    const auto *Own = Cast<UVendorSellLineVM>(GetSelectedRow());
    return Own && Own->GetSellHasStack() && Own->GetCanSellAll();
}

void UMythicVendorMenuWidget::Accept() {
    if (!CanAccept()) return;
    if (auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow())) {
        Goods->RequestBuy();
    } else {
        CastChecked<UVendorSellLineVM>(GetSelectedRow())->RequestSell();
    }
}

void UMythicVendorMenuWidget::Interact() {
    if (!CanInteract()) return;
    if (auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow())) {
        Goods->RequestBuyAll();
    } else {
        CastChecked<UVendorSellLineVM>(GetSelectedRow())->RequestSellAll();
    }
}

#undef LOCTEXT_NAMESPACE
