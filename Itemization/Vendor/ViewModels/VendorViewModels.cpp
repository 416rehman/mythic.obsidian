
#include "VendorViewModels.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Player/MythicPlayerController.h"

#define VENDOR_VM_SETTER(Class, Type, Field)                     \
    void Class::Set##Field(Type In) {                            \
        if (UE_MVVM_SET_PROPERTY_VALUE(Field, In)) {             \
            UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Field);        \
        }                                                        \
    }

VENDOR_VM_SETTER(UVendorStockLineVM, bool, CanBuyAll)
VENDOR_VM_SETTER(UVendorStockLineVM, FText, StockName)
VENDOR_VM_SETTER(UVendorStockLineVM, FText, StockQtyText)
VENDOR_VM_SETTER(UVendorStockLineVM, int32, Quantity)
VENDOR_VM_SETTER(UVendorStockLineVM, int32, UnitPrice)
VENDOR_VM_SETTER(UVendorStockLineVM, bool, Affordable)
VENDOR_VM_SETTER(UVendorStockLineVM, int32, Shortfall)
VENDOR_VM_SETTER(UVendorStockLineVM, FLinearColor, RarityColor)
VENDOR_VM_SETTER(UVendorStockLineVM, int32, SlotIndex)

VENDOR_VM_SETTER(UVendorMenuVM, FText, VendorName)
VENDOR_VM_SETTER(UVendorMenuVM, int32, Wallet)
VENDOR_VM_SETTER(UVendorMenuVM, FText, WalletText)
VENDOR_VM_SETTER(UVendorMenuVM, FText, StandingText)
VENDOR_VM_SETTER(UVendorMenuVM, FLinearColor, StandingColor)
VENDOR_VM_SETTER(UVendorMenuVM, bool, CanSell)
VENDOR_VM_SETTER(UVendorMenuVM, bool, CanRepair)
VENDOR_VM_SETTER(UVendorMenuVM, bool, StockEmpty)

void UVendorMenuVM::SetStockLines(TArray<TObjectPtr<UVendorStockLineVM>> In) {
    StockLines = MoveTemp(In);
    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(StockLines);
}

#undef VENDOR_VM_SETTER

void UVendorStockLineVM::RequestBuyAll() {
    RequestBuy(Quantity);
}

void UVendorStockLineVM::RequestBuy(int32 Count) {
    auto *Shop = Vendor.Get();
    auto *Player = Patron.Get();
    if (!Shop || !Player || Count <= 0 || Count > Quantity) return;
    FMythicVendorOffer Offer;
    Offer.Source = Snapshot;
    Offer.Quantity = Count;
    Offer.Visit = Visit;
    Offer.Gold = Count == 1 ? UnitPrice : Count == Quantity ? TotalPrice
        : Shop->GetBuyPriceForItem(Snapshot.ExpectedItem, Count, Shop->FindPatron(Player));
    Player->ServerVendorBuy(Shop, Offer);
}

namespace {
    const FLinearColor StandingGood(0.35f, 0.80f, 0.40f, 1.0f);
    const FLinearColor StandingBad(0.85f, 0.30f, 0.28f, 1.0f);
    const FLinearColor StandingPlain(0.75f, 0.72f, 0.65f, 1.0f);
}

UVendorMenuVM *UVendorMenuVM::CreateVendorMenuVM(UObject *Owner) {
    return NewObject<UVendorMenuVM>(Owner ? Owner : GetTransientPackage());
}

void UVendorMenuVM::RefreshFromVendor(UMythicVendorInventory *Vendor, AMythicPlayerController *Patron) {
    if (!Vendor) {
        SetStockLines({});
        SetStockEmpty(true);
        return;
    }

    SetVendorName(Vendor->GetPlaceName());

    const int32 Purse = Patron ? Patron->GetCarriedCurrency() : 0;
    SetWallet(Purse);
    SetWalletText(FText::AsNumber(Purse));
    SetCanSell(Vendor->ResolveCurrencyItemDefinition() != nullptr);
    SetCanRepair(Vendor->GetTerms().bCanRepair);

    const auto *PlayerState = Patron && Vendor->GetFaction().IsValid() ? Patron->GetPlayerState<AMythicPlayerState>() : nullptr;
    FText Standing;
    FLinearColor Tint = StandingPlain;
    if (PlayerState) {
        const auto &Word = PlayerState->GetReputation()->GetWord(Vendor->GetFaction());
        const int32 Change = FMath::RoundToInt32((Word.BuyMultiplier - 1.f) * 100.f);
        const auto Prices = Change < 0 ? NSLOCTEXT("Vendor", "StandingCheaper", "{0}  ·  {1}% off")
            : NSLOCTEXT("Vendor", "StandingDearer", "{0}  ·  {1}% more");
        Standing = Change ? FText::Format(Prices, Word.Name, FMath::Abs(Change)) : Word.Name;
        Tint = Change < 0 ? StandingGood : Change > 0 ? StandingBad : StandingPlain;
    }
    const auto Customer = Vendor->FindPatron(Patron);
    if (Vendor->GetTerms().StoneRecoveryFee > 0) {
        Standing = Standing.IsEmpty()
            ? NSLOCTEXT("Vendor", "Jeweller", "Jeweller")
            : FText::Format(NSLOCTEXT("Vendor", "JewellerStanding", "Jeweller  ·  {0}"), Standing);
    }
    SetStandingText(Standing);
    SetStandingColor(Tint);

    // Keep selection on the same physical item when another player empties a shelf before it.
    TMap<UMythicItemInstance *, UVendorStockLineVM *> Previous;
    Previous.Reserve(StockLines.Num());
    for (UVendorStockLineVM *Line : StockLines) if (Line) Previous.Add(Line->Snapshot.ExpectedItem.Get(), Line);
    TArray<TObjectPtr<UVendorStockLineVM>> Lines;
    Lines.Reserve(StockLines.Num());

    const TArray<FMythicInventorySlotEntry> &Slots = Vendor->GetAllSlots();
    for (int32 i = 0; i < Slots.Num(); ++i) {
        UMythicItemInstance *Item = Slots[i].SlottedItemInstance;
        if (!Item) {
            continue;
        }
        const UItemDefinition *Def = Item->GetItemDefinition();
        if (!Def) {
            continue;
        }

        auto *Line = Previous.FindRef(Item);
        if (!Line) Line = NewObject<UVendorStockLineVM>(this);
        Lines.Add(Line);

        const int32 Price = Vendor->GetBuyPriceForSlot(i, 1, Customer);
        const bool bAfford = Price > 0 && Purse >= Price;

        Line->Vendor = Vendor;
        Line->Patron = Patron;
        Line->Snapshot = Vendor->LocateItem(i);
        Line->Visit = Patron ? Patron->GetContainerVisit().Number : 0;
        Line->SetSlotIndex(i);
        Line->Icon = Def->Icon2d;
        Line->SetStockName(Def->Name);
        Line->SetStockQtyText(FText::AsNumber(Item->GetStacks()));
        Line->SetQuantity(Item->GetStacks());
        Line->SetUnitPrice(Price);
        Line->SetAffordable(bAfford);
        Line->SetShortfall(bAfford ? 0 : Price - Purse);
        Line->SetRarityColor(UItemDefinition::GetRarityColor(Def->Rarity));
        const int32 Stacks = Item->GetStacks();
        const int32 Total = Stacks > 1 ? Vendor->GetBuyPriceForSlot(i, Stacks, Customer) : Price;
        Line->TotalPrice = Total;
        Line->SetCanBuyAll(Total > 0 && Purse >= Total);
    }
    Lines.StableSort([](const UVendorStockLineVM &A, const UVendorStockLineVM &B) {
        const auto *Left = A.Snapshot.ExpectedItem->GetItemDefinition();
        const auto *Right = B.Snapshot.ExpectedItem->GetItemDefinition();
        if (Left->Rarity != Right->Rarity) return Left->Rarity > Right->Rarity;
        if (Left->ItemType != Right->ItemType) return Left->ItemType.GetTagName().LexicalLess(Right->ItemType.GetTagName());
        return Left != Right && Left->Name.CompareTo(Right->Name) < 0;
    });
    SetStockEmpty(Lines.IsEmpty());
    SetStockLines(MoveTemp(Lines));
}
