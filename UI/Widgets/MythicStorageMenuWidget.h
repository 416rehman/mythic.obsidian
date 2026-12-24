#pragma once

#include "CoreMinimal.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "UI/Widgets/MythicTransferMenuWidget.h"
#include "MythicStorageMenuWidget.generated.h"

class UImage;
class UItemSlotVM;
class UListView;
class UTextBlock;

/** One stack in a storage window. Pressing it moves the stack to the other side. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStorageRowWidget : public UUserWidget, public IUserObjectListEntry {
    GENERATED_BODY()

public:
    void SetMoveLabel(const FText &Label);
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
    TObjectPtr<UTextBlock> Txt_Move;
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
    virtual void Accept() override;
    virtual void Interact() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_ContainerName;

    /** Whose property this is, and that taking from it is theft. Hidden when nobody owns it. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Owner;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> ContainerList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_ContainerEmpty;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> BagList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_BagEmpty;

private:
    bool IsTheft() const;
    void ShowOwner();
    FText GetMoveLabel(bool bInContainer) const;
    void LabelRow(UUserWidget &Entry, bool bInContainer) const;
    void HandleItemClicked(UObject *Item);
};
