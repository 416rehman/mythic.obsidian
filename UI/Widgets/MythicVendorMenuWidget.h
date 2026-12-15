// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicVendorMenuWidget.generated.h"

class AMythicPlayerController;
class AMythicVendor;
class UListView;
class UMythicInventoryComponent;
class UTextBlock;
class UVendorMenuVM;

UCLASS()
class MYTHIC_API UMythicVendorMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_VendorName;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Wallet;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Standing;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> StockList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> SellList;

    /** "Sold out" / "nothing this trader wants" — shown only when the matching list is genuinely empty. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_StockEmpty;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_SellEmpty;

private:
    void Refresh();
    void Watch(UMythicInventoryComponent *Inventory);

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    UPROPERTY()
    TObjectPtr<UVendorMenuVM> ViewModel;

    UPROPERTY()
    TWeakObjectPtr<AMythicVendor> BoundVendor;

    UPROPERTY()
    TWeakObjectPtr<AMythicPlayerController> BoundPatron;

    UPROPERTY()
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> WatchedInventories;

    FTimerHandle PendingRefresh;
};
