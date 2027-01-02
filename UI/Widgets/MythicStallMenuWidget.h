#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicStorageMenuWidget.h"
#include "MythicStallMenuWidget.generated.h"

class UInputMappingContext;
class UMythicBoundActionButton;
class UMythicPlayerStallInventory;

/** A player's own stall: what is on sale, what else they could sell, and what they ask for it. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStallMenuWidget : public UMythicStorageMenuWidget {
    GENERATED_BODY()

protected:
    virtual void ActivateMappingContext() override;
    virtual void DeactivateMappingContext() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void Refresh() override;
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual int32 GetUnitPrice(const UItemSlotVM &Stack) const override;
    virtual FText InspectionSource() const override;
    virtual bool CanStore(const UItemSlotVM &Stack) const override;

    /** Extra bindings for the two price steps while the owner tends the stall. Keep inventory directions free. */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputMappingContext> PriceControls;

    /** The key that asks less for everything on the stall. */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputAction> LowerPriceAction;

    /** The key that asks more for everything on the stall. */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<UInputAction> RaisePriceAction;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> AskLess;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> AskMore;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Rate;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Price;

private:
    UMythicPlayerStallInventory *GetStall() const;
    void StepPrice(bool bUp);
    TOptional<float> LastAsking;

    FUIActionBindingHandle LowerPriceBinding;
    FUIActionBindingHandle RaisePriceBinding;
};
