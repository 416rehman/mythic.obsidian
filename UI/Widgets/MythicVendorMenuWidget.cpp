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
    StockList->OnItemClicked().AddUObject(this, &ThisClass::ClickRow);
    OnOfferChangedDuringPress.BindWeakLambda(this, [this] {
        ShowReceipt(MythicTrade::DescribeResult(EMythicTradeResult::Changed), EReceipt::Refused, 0);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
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
    const auto Before = Offer;
    const int32 BeforeCount = StackCount;
    const int32 BeforeTotal = StackGold;
    Offer = {};
    StackCount = 0;
    StackGold = 0;
    if (!GetContainer() || !GetPatron()) return;
    auto *Shop = CastChecked<UMythicVendorInventory>(GetContainer());
    int32 Missing = 0;
    FText Note;
    const auto &Style = FMythicUIStyle::Get();
    if (auto *Goods = Cast<UVendorStockLineVM>(GetSelectedRow())) {
        Offer.Source = Goods->Snapshot;
        Offer.Gold = Goods->GetUnitPrice();
        Offer.Visit = Goods->Visit;
        StackCount = Goods->AffordableQuantity;
        StackGold = StackCount * Offer.Gold;
        if (Offer.Gold > 0 && !Goods->GetAffordable()) Missing = Goods->GetShortfall();
    } else if (auto *Own = Cast<UItemSlotVM>(GetSelectedRow()); Own && Own->TryGetItemInstance()) {
        auto *Inventory = Own->TryGetOwningInventoryComponent();
        if (IsInPack() && Inventory && Inventory->CanPlayerTakeFromSlot(Own->GetAbsoluteIndex()) && !Own->GetIsEquipped()) {
            Offer.Source = Inventory->LocateItem(Own->GetAbsoluteIndex());
            Offer.Visit = GetPatron()->GetContainerVisit().Number;
            const auto Customer = Shop->FindPatron(GetPatron());
            if (const auto *Item = Offer.Source.ExpectedItem.Get()) {
                const int32 Coins = GetPatron()->GetContainerVisit().MerchantCoins;
                const auto Stack = Shop->QuoteSale(*Item, Offer.Source.ExpectedQuantity, Customer, Coins);
                StackCount = Stack.Quantity;
                StackGold = Stack.TotalPrice;
                Offer.Gold = StackCount > 1 ? Shop->QuoteSale(*Item, 1, Customer, Coins).TotalPrice : StackGold;
                if (Stack.Result == EMythicTradeResult::VendorCannotPay || Stack.Result == EMythicTradeResult::Stolen) {
                    Note = MythicTrade::DescribeResult(Stack.Result);
                }
            }
        }
    }
    Offer.Quantity = 1;
    // Mouse capture can outlive the offer, even when a second visitor leaves the same item selected.
    if (!Before.SameOffer(Offer) || BeforeCount != StackCount || BeforeTotal != StackGold) ++OfferRevision;
    if (Missing > 0) Note = LOCTEXT("Shortfall", "Short by");
    else if (Note.IsEmpty() && IsInPack() && SelectedItem() && GetInspectionPrice() <= 0) Note = LOCTEXT("Declined", "No offer");
    else if (IsIn(*StockList) && Offer.Source.ExpectedItem.Get() && Offer.Gold <= 0) {
        Note = MythicTrade::DescribeResult(EMythicTradeResult::NotForSale);
    }
    FMythicUIStyle::SetOptionalText(Shortfall, Note, Missing > 0 ? Style.Negative : Style.InkLabel);
    UnitOffer->SetPrice(Missing, false);
}

FText UMythicVendorMenuWidget::InspectionSource() const {
    if (IsEquipment()) return Super::InspectionSource();
    if (GetInspectionPrice() <= 0) return {};
    return Offer.Gold > 0 ? GetAcceptLabel() : GetInteractLabel();
}

FText UMythicVendorMenuWidget::InspectionStock() const {
    const auto *Item = Offer.Source.ExpectedItem.Get();
    const auto *Definition = Item ? Item->GetItemDefinition() : nullptr;
    if (!Definition || Definition->StackSizeMax <= 1) return {};
    return FText::Format(IsInPack() ? LOCTEXT("HeldCount", "Carrying {0}  ·  Max {1}") : LOCTEXT("StockLeft", "In stock {0}  ·  Max {1}"),
        Offer.Source.ExpectedQuantity, Definition->StackSizeMax);
}

FText UMythicVendorMenuWidget::TradeLabel(int32 Count) const {
    if (Offer.Source.ExpectedQuantity <= 1) return IsInPack() ? LOCTEXT("Sell", "Sell") : LOCTEXT("Buy", "Buy");
    return FText::Format(IsInPack() ? LOCTEXT("SellAmount", "Sell {0}") : LOCTEXT("BuyAmount", "Buy {0}"), Count);
}

FText UMythicVendorMenuWidget::GetAcceptLabel() const {
    return TradeLabel(Offer.Quantity);
}

FText UMythicVendorMenuWidget::GetInteractLabel() const {
    return TradeLabel(StackCount);
}

bool UMythicVendorMenuWidget::CanAccept() const {
    return !bWaiting && Offer.IsComplete() && Offer.Source.ExpectedItem.Get() == SelectedItem() && (IsInPack() || ViewModel->GetWallet() >= Offer.Gold);
}

bool UMythicVendorMenuWidget::CanInteract() const {
    // A single piece can round to zero while several together earn a coin.
    return !bWaiting && StackCount > 1 && StackGold > 0 && Offer.Source.ExpectedItem.Get() == SelectedItem()
        && (IsInPack() || ViewModel->GetWallet() >= StackGold);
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
        Request.Quantity = StackCount;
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
