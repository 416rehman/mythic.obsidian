// Copyright Stellar Games. All Rights Reserved.

#include "MythicVendorMenuWidget.h"

#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Player/MythicPlayerController.h"

void UMythicVendorMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ViewModel = UVendorMenuVM::CreateVendorMenuVM(this);
}

UWidget *UMythicVendorMenuWidget::NativeGetDesiredFocusTarget() const {
    return StockList && StockList->GetNumItems() ? StockList.Get() : SellList.Get();
}

void UMythicVendorMenuWidget::Refresh() {
    ViewModel->RefreshFromVendor(CastChecked<UMythicVendorInventory>(GetContainer()), GetPatron());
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
