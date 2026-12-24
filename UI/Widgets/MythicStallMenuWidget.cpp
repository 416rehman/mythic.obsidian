#include "UI/Widgets/MythicStallMenuWidget.h"

#include "Components/TextBlock.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Vendor/MythicPlayerStallInventory.h"
#include "Player/MythicPlayerController.h"

#define LOCTEXT_NAMESPACE "MythicPlayerStall"

void UMythicStallMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (!GetStall()) return;
    LowerPriceBinding = BindKey(LowerPriceAction, &ThisClass::LowerPrice);
    LowerPriceBinding.SetDisplayName(LOCTEXT("LowerPrice", "Lower prices"));
    RaisePriceBinding = BindKey(RaisePriceAction, &ThisClass::RaisePrice);
    RaisePriceBinding.SetDisplayName(LOCTEXT("RaisePrice", "Raise prices"));
    Refresh();
}

void UMythicStallMenuWidget::NativeOnDeactivated() {
    LowerPriceBinding.Unregister();
    RaisePriceBinding.Unregister();
    Super::NativeOnDeactivated();
}

UMythicPlayerStallInventory *UMythicStallMenuWidget::GetStall() const {
    return Cast<UMythicPlayerStallInventory>(GetContainer());
}

void UMythicStallMenuWidget::Refresh() {
    Super::Refresh();
    const auto &Stall = *GetStall();
    const float Asking = Stall.GetAskingPrice();
    Txt_Price->SetText(FText::Format(LOCTEXT("Asking", "You ask {0} of what your goods are worth"), FText::AsPercent(Asking)));
    LowerPriceBinding.SetDisplayInActionBar(Asking > Stall.GetPriceRange().Lowest);
    RaisePriceBinding.SetDisplayInActionBar(Asking < Stall.GetPriceRange().Highest);
}

FText UMythicStallMenuWidget::GetAcceptLabel() const {
    return IsInContainer() ? LOCTEXT("TakeBack", "Take back") : LOCTEXT("Offer", "Put on sale");
}

FText UMythicStallMenuWidget::GetInteractLabel() const {
    return LOCTEXT("TakeAllBack", "Take everything back");
}

int32 UMythicStallMenuWidget::GetUnitPrice(const UItemSlotVM &Stack) const {
    auto *Inventory = Stack.TryGetOwningInventoryComponent();
    return Inventory ? GetStall()->GetBuyPriceForItem(Inventory->GetItem(Stack.GetAbsoluteIndex()), 1, nullptr) : 0;
}

FText UMythicStallMenuWidget::GetRowLabel(const UItemSlotVM &Stack, bool) const {
    return FText::Format(LOCTEXT("UnitPrice", "{0} gold each"), GetUnitPrice(Stack));
}

bool UMythicStallMenuWidget::CanStore(const UItemSlotVM &Stack) const {
    return GetUnitPrice(Stack) > 0;
}

void UMythicStallMenuWidget::LowerPrice() {
    GetPatron()->ServerStepStallPrice(false);
}

void UMythicStallMenuWidget::RaisePrice() {
    GetPatron()->ServerStepStallPrice(true);
}

#undef LOCTEXT_NAMESPACE
