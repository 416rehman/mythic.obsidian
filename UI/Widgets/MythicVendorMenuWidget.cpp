// Copyright Stellar Games. All Rights Reserved.

#include "MythicVendorMenuWidget.h"
#include "UI/MythicSignalPalette.h"

#include "UI/Widgets/MythicIllustration.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Components/PanelWidget.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "CommonTextBlock.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Player/MythicPlayerController.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "Vendor"

void UMythicVendorStockRowBase::NativeOnListItemObjectSet(UObject *ListItemObject) {
    Super::NativeOnListItemObjectSet(ListItemObject);
    RefreshLine();
}

void UMythicVendorStockRowBase::RefreshLine() {
    const auto *Line = GetListItem<UVendorStockLineVM>();
    if (!Line) return;
    const auto *Item = Line->Snapshot.ExpectedItem.Get();
    if (Item) StockIcon->SetItem(Item->GetItemDefinition());
    else StockIcon->SetIcon(Line->Icon);
    const auto &Style = FMythicUIStyle::Get();
    const auto *Definition = Item ? Item->GetItemDefinition() : nullptr;
    const int32 Rank = Definition ? int32(Definition->Rarity) : 0;
    PaintPocket(*Pocket, *TierMarks, FMythicSignalPalette::Rank(Rank, Line->GetRarityColor()), Rank, Line->GetSlotIndex());
#if WITH_ACCESSIBILITY
    if (auto Cell = GetCachedWidget()) {
        Cell->SetAccessibleBehavior(EAccessibleBehavior::Custom, FText::Format(
            LOCTEXT("ReadStock", "{0}, {1} in stock, {2} gold each"), Line->GetStockName(), Line->GetQuantity(), Line->GetUnitPrice()));
    }
#endif
    Txt_Qty->SetText(Line->GetQuantity() > 1 ? FText::Format(LOCTEXT("StockCount", "×{0}"), Line->GetStockQtyText()) : FText());
    Txt_Qty->SetColorAndOpacity(Style.InkSubtle);
    UnitPrice->SetPrice(Line->GetUnitPrice(), Line->GetAffordable());
}

void UMythicVendorMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ViewModel = UVendorMenuVM::CreateVendorMenuVM(this);
    SetLists({StockList});
    ConnectCollection(*StockList, *Txt_StockEmpty);
    StockList->OnItemClicked().AddWeakLambda(this, [this](UObject *Entry) {
        if (IsActivated() && Entry && GetSelectedRow() == Entry && CanTrade() && CanConfirm() && CanAccept()) Accept();
    });
}

void UMythicVendorMenuWidget::NativeOnActivated() {
    bWaiting = false;
    Super::NativeOnActivated();
    if (auto *Player = GetPatron()) Player->OnVendorReceipt.AddUObject(this, &ThisClass::ReceiveTrade);
}

void UMythicVendorMenuWidget::NativeOnDeactivated() {
    if (auto *Player = GetPatron()) Player->OnVendorReceipt.RemoveAll(this);
    Offer = {};
    StockList->ClearListItems();
    ViewModel->RefreshFromVendor(nullptr, nullptr);
    Super::NativeOnDeactivated();
}

void UMythicVendorMenuWidget::Refresh() {
    ViewModel->RefreshFromVendor(CastChecked<UMythicVendorInventory>(GetContainer()), GetPatron());
    Txt_VendorName->SetText(ViewModel->GetVendorName());
    Txt_Standing->SetText(ViewModel->GetStandingText());
    Txt_Standing->SetColorAndOpacity(ViewModel->GetStandingColor());
    Txt_Standing->SetVisibility(ViewModel->GetStandingText().IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    TArray<FMythicCollectionChoice> Stock;
    Stock.Reserve(ViewModel->GetStockLines().Num());
    for (UVendorStockLineVM *Line : ViewModel->GetStockLines()) {
        auto &Choice = Stock.Emplace_GetRef(Line, Line->GetStockName());
        if (const auto *Item = Line->Snapshot.ExpectedItem.Get()) {
            if (const auto *Definition = Item->GetItemDefinition()) {
                Choice.Tags.AddTag(Definition->ItemType);
                Choice.Include(Definition->Description);
            }
        }
    }
    CollectionBar->Present(MoveTemp(Stock));
    ShowCollection(*StockList, *Txt_StockEmpty);
    for (UUserWidget *Entry : StockList->GetDisplayedEntryWidgets()) {
        if (auto *Row = Cast<UMythicVendorStockRowBase>(Entry)) Row->RefreshLine();
    }
    ShowSelection();
}

UMythicItemInstance *UMythicVendorMenuWidget::SelectedItem() const {
    const auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow());
    return Goods ? Goods->Snapshot.ExpectedItem.Get() : Super::SelectedItem();
}

void UMythicVendorMenuWidget::ShowDetails() {
    Offer = {};
    StackGold = 0;
    if (!GetContainer() || !GetPatron()) return;
    auto *Shop = CastChecked<UMythicVendorInventory>(GetContainer());
    int32 Missing = 0;
    const auto &Style = FMythicUIStyle::Get();
    if (auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow())) {
        Offer.Source = Goods->Snapshot;
        Offer.Gold = Goods->GetUnitPrice();
        Offer.Visit = Goods->Visit;
        StackGold = Goods->GetCanBuyAll() ? Goods->TotalPrice : 0;
        if (Offer.Gold > 0 && !Goods->GetAffordable()) Missing = Goods->GetShortfall();
    } else if (auto *Own = Cast<UItemSlotVM>(GetSelectedRow()); Own && Own->TryGetItemInstance()) {
        auto *Inventory = Own->TryGetOwningInventoryComponent();
        if (IsInPack() && Inventory && Inventory->CanPlayerTakeFromSlot(Own->GetAbsoluteIndex()) && !Own->GetIsEquipped()) {
            Offer.Source = Inventory->LocateItem(Own->GetAbsoluteIndex());
            Offer.Visit = GetPatron()->GetContainerVisit().Number;
            const auto Customer = Shop->FindPatron(GetPatron());
            Offer.Gold = Shop->GetSalePriceForItem(Offer.Source.ExpectedItem, 1, Customer);
            StackGold = Shop->GetSalePriceForItem(Offer.Source.ExpectedItem, Offer.Source.ExpectedQuantity, Customer);
        }
    }
    Offer.Quantity = 1;
    FText Note;
    if (Missing > 0) Note = LOCTEXT("Shortfall", "Short by");
    else if (IsInPack() && SelectedItem() && Offer.Gold <= 0) Note = LOCTEXT("Declined", "No offer");
    else if (IsIn(*StockList) && Offer.Source.ExpectedItem.Get() && Offer.Gold <= 0) {
        Note = MythicTrade::DescribeResult(EMythicTradeResult::NotForSale);
    }
    FMythicUIStyle::SetOptionalText(Shortfall, Note, Missing > 0 ? Style.Negative : Style.InkLabel);
    UnitOffer->SetPrice(Missing, false);
}

FText UMythicVendorMenuWidget::InspectionSource() const {
    if (IsEquipment()) return Super::InspectionSource();
    if (Offer.Gold <= 0) return FText();
    if (Offer.Source.ExpectedQuantity <= 1) return GetAcceptLabel();
    return IsInPack() ? LOCTEXT("SellOne", "Sell each") : LOCTEXT("BuyOne", "Buy each");
}

FText UMythicVendorMenuWidget::GetAcceptLabel() const {
    return IsInPack() ? LOCTEXT("Sell", "Sell") : LOCTEXT("Buy", "Buy");
}

FText UMythicVendorMenuWidget::GetInteractLabel() const {
    return IsInPack() ? LOCTEXT("SellStack", "Sell all") : LOCTEXT("BuyStack", "Buy all");
}

bool UMythicVendorMenuWidget::CanAccept() const {
    return !bWaiting && Offer.IsComplete() && Offer.Source.ExpectedItem.Get() == SelectedItem() && (IsInPack() || ViewModel->GetWallet() >= Offer.Gold);
}

bool UMythicVendorMenuWidget::CanInteract() const {
    return CanAccept() && Offer.Source.ExpectedQuantity > 1 && StackGold > 0;
}

void UMythicVendorMenuWidget::Accept() {
    if (CanAccept()) Submit(false);
}

void UMythicVendorMenuWidget::Interact() {
    if (CanInteract()) Submit(true);
}

void UMythicVendorMenuWidget::Submit(bool bStack) {
    auto *Player = GetPatron();
    auto *Shop = Cast<UMythicVendorInventory>(GetContainer());
    if (!Shop || !Player) return;
    auto Request = Offer;
    const bool bSale = IsInPack();
    if (bStack) {
        Request.Quantity = Request.Source.ExpectedQuantity;
        Request.Gold = StackGold;
    }
    // A listen host can receive the receipt inside the RPC.
    bWaiting = true;
    ShowReceipt(LOCTEXT("Trading", "Trading…"), EReceipt::Pending, 0);
    ShowActions();
    if (bSale) Player->ServerVendorSell(Shop, Request);
    else Player->ServerVendorBuy(Shop, Request);
}

void UMythicVendorMenuWidget::ReceiveTrade(int32 WalletChange, const FText &Message) {
    bWaiting = false;
    const bool bTraded = WalletChange != 0;
    ShowReceipt(Message, bTraded ? EReceipt::Paid : EReceipt::Refused, WalletChange);
    UMythicInterfaceAudioSubsystem::Respond(this, bTraded ? EMythicInterfaceSound::Receipt : EMythicInterfaceSound::Denied);
    RefreshSoon();
}

#undef LOCTEXT_NAMESPACE
