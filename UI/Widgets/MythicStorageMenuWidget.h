#pragma once

#include "CoreMinimal.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "MythicStorageMenuWidget.generated.h"

class UImage;
class UItemSlotVM;
class UListView;
class UTextBlock;
struct FMythicInventoryActionReceipt;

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
class MYTHIC_API UMythicStorageMenuWidget : public UMythicContainerMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;
    virtual void Refresh() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_ContainerName;

    /** Whose property this is, and that taking from it is theft. Hidden when nobody owns it. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Owner;

    /** Why the last request did not go through. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Problem;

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
    void HandleItemSelected(UObject *Item, UListView *List);
    void ShowMoveAction();
    void MoveSelected();
    void TakeAll();
    void SendNext();

    UFUNCTION()
    void HandleReceipt(const FMythicInventoryActionReceipt &Receipt);

    /** The side the player is on. It stays when that side empties, so a repeated press never sends an item back. */
    UPROPERTY(Transient)
    TObjectPtr<UListView> CurrentList;

    /** Rows pressed and not yet answered, oldest first. The server answers one inventory request at a time. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UItemSlotVM>> Moves;

    bool bTakeAllPressed = false;
    bool bAwaitingReceipt = false;

    FUIActionBindingHandle MoveBinding;
    FUIActionBindingHandle TakeAllBinding;
};
