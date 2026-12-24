// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "MythicVendorMenuWidget.generated.h"

class UListView;
class UTextBlock;
class UVendorMenuVM;

UCLASS()
class MYTHIC_API UMythicVendorMenuWidget : public UMythicContainerMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void Refresh() override;
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual bool CanAccept() const override;
    virtual bool CanInteract() const override;
    virtual void Accept() override;
    virtual void Interact() override;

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
    UPROPERTY()
    TObjectPtr<UVendorMenuVM> ViewModel;
};
