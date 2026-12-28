#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicTransferMenuWidget.h"
#include "MythicStorageMenuWidget.generated.h"

class UImage;
class UItemSlotVM;
class UListView;
class UTextBlock;

/** One stack in a storage window. Pressing it moves the stack to the other side. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStorageRowWidget : public UMythicListEntry {
    GENERATED_BODY()

public:
    void SetPrice(int32 Price);
    void ShowStack();

protected:
    virtual void NativeOnListItemObjectSet(UObject *ListItemObject) override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UImage> Img_Icon;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Name;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Quantity;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<class UMythicGoldAmount> RowPrice;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> RowPriceDock;
};

/** Takes items out of a chest and puts items into it. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStorageMenuWidget : public UMythicTransferMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void Refresh() override;
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual bool CanInteract() const override;
    virtual bool CanAccept() const override;
    virtual bool NeedsPack() const override;
    virtual void Accept() override;
    virtual void Interact() override;

    /** What a row says on its right side. */
    virtual int32 GetUnitPrice(const UItemSlotVM &) const { return 0; }
    virtual int32 GetInspectionPrice() const override;
    /** True when a stack from the bags belongs in the list of things to put in. */
    virtual bool CanStore(const UItemSlotVM &Stack) const { return true; }

    bool IsInContainer() const { return IsIn(*ContainerList); }

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_ContainerName;

    /** Whose property this is, and that taking from it is theft. Hidden when nobody owns it. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Owner;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> ContainerList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_ContainerEmpty;

private:
    bool IsTheft() const;
    void ShowOwner();
    FText GetMoveLabel(bool bInContainer) const;
    void PriceRow(UUserWidget &Entry) const;
    void RedrawRows(const UListView &List) const;
    void HandleItemClicked(UObject *Item);
};
