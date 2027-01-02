// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/MythicTrade.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicVendorMenuWidget.generated.h"

class UCommonTextBlock;
class UListView;
class UTextBlock;
class UVendorMenuVM;

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicVendorStockRowBase : public UMythicListEntry {
    GENERATED_BODY()

public:
    void RefreshLine();

protected:
    virtual void NativeOnListItemObjectSet(UObject *ListItemObject) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicIllustration> StockIcon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Pocket;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> TierMarks;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_Qty;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGoldAmount> UnitPrice;
};

UCLASS()
class MYTHIC_API UMythicVendorMenuWidget : public UMythicContainerMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void Refresh() override;
    virtual void ShowDetails() override;
    virtual UMythicItemInstance *SelectedItem() const override;
    virtual FText InspectionSource() const override;
    virtual FText InspectionStock() const override;
    virtual int32 GetInspectionPrice() const override { return Offer.Gold > 0 ? Offer.Gold : StackGold; }
    virtual int32 GetAcceptPrice() const override { return Offer.Gold; }
    virtual int32 GetStackPrice() const override { return StackGold; }
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual bool CanAccept() const override;
    virtual bool CanInteract() const override;
    virtual void Accept() override;
    virtual void Interact() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Txt_VendorName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Txt_Standing;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> StockList;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Txt_StockEmpty;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Shortfall;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicGoldAmount> UnitOffer;

private:
    FText TradeLabel(int32 Count) const;
    void Submit(bool bStack);
    void ReceiveTrade(int32 WalletChange, const FText &Message);

    UPROPERTY() TObjectPtr<UVendorMenuVM> ViewModel;
    UPROPERTY(Transient) FMythicVendorOffer Offer;
    int32 StackCount = 0;
    int32 StackGold = 0;
    bool bWaiting = false;
};
