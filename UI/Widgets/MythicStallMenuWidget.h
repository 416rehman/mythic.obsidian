#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicStorageMenuWidget.h"
#include "MythicStallMenuWidget.generated.h"

class UMythicPlayerStallInventory;

/** A player's own stall: what is on sale, what else they could sell, and what they ask for it. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStallMenuWidget : public UMythicStorageMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void Refresh() override;
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual FText GetRowLabel(const UItemSlotVM &Stack, bool bInContainer) const override;
    virtual bool CanStore(const UItemSlotVM &Stack) const override;

    /** The key that asks less for everything on the stall. */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputAction> LowerPriceAction;

    /** The key that asks more for everything on the stall. */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputAction> RaisePriceAction;

    /** What the owner asks, as a share of what their goods are worth. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Price;

private:
    UMythicPlayerStallInventory *GetStall() const;
    int32 GetUnitPrice(const UItemSlotVM &Stack) const;
    void LowerPrice();
    void RaisePrice();

    FUIActionBindingHandle LowerPriceBinding;
    FUIActionBindingHandle RaisePriceBinding;
};
