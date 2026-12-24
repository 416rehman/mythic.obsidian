#pragma once

#include "CoreMinimal.h"
#include "Components/ListView.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicContainerMenuWidget.generated.h"

class AMythicPlayerController;
class UInputAction;
class UMythicContainerInventory;
class UMythicInventoryComponent;
class UTextBlock;

/** A window over the container a player has open and that player's bags. It leaves when the server closes the container.
 *  Mouse, keyboard and controller all act on the selected row, through the Accept and Interact keys. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicContainerMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override { return CurrentList; }

    /** Redraws from the container and the bags, once after the last slot change of a frame. */
    virtual void Refresh() PURE_VIRTUAL(UMythicContainerMenuWidget::Refresh, );

    /** What each key does now. */
    virtual FText GetAcceptLabel() const PURE_VIRTUAL(UMythicContainerMenuWidget::GetAcceptLabel, return FText::GetEmpty(););
    virtual FText GetInteractLabel() const PURE_VIRTUAL(UMythicContainerMenuWidget::GetInteractLabel, return FText::GetEmpty(););
    virtual bool CanAccept() const { return GetSelectedRow() != nullptr; }
    virtual bool CanInteract() const { return true; }
    virtual void Accept() PURE_VIRTUAL(UMythicContainerMenuWidget::Accept, );
    virtual void Interact() PURE_VIRTUAL(UMythicContainerMenuWidget::Interact, );

    /** Names the two lists. Call once, before the window first opens. */
    void SetLists(UListView &Goods, UListView &Bag);

    /** Fills a list. The player keeps their place when the selected row leaves. */
    template <typename RowType>
    void ShowRows(UListView &List, UTextBlock &Empty, const TArray<RowType> &Rows) {
        const int32 Selected = List.GetIndexForItem(List.GetSelectedItem());
        List.SetListItems(Rows);
        KeepPlace(List, Empty, Selected);
    }

    /** Selects a row if none is, once both lists are filled. */
    void ShowSelection();

    bool IsInBag() const { return CurrentList == BagSide; }
    UObject *GetSelectedRow() const { return CurrentList ? CurrentList->GetSelectedItem() : nullptr; }

    UMythicContainerInventory *GetContainer() const { return Container.Get(); }
    AMythicPlayerController *GetPatron() const { return Patron.Get(); }

private:
    void Watch(UMythicInventoryComponent *Inventory);
    void KeepPlace(UListView &List, UTextBlock &Empty, int32 Selected);
    void HandleItemSelected(UObject *Item, UListView *List);
    void ShowActions();
    FUIActionBindingHandle BindKey(const UInputAction *Action, void (ThisClass::*Press)());
    void RefreshNow();

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    UPROPERTY(Transient)
    TObjectPtr<UListView> GoodsSide;

    UPROPERTY(Transient)
    TObjectPtr<UListView> BagSide;

    /** The side the player is on. It stays when that side empties, so a repeated press never acts on the other side. */
    UPROPERTY(Transient)
    TObjectPtr<UListView> CurrentList;

    FUIActionBindingHandle AcceptBinding;
    FUIActionBindingHandle InteractBinding;
    TWeakObjectPtr<UMythicContainerInventory> Container;
    TWeakObjectPtr<AMythicPlayerController> Patron;
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> WatchedInventories;
    FTimerHandle PendingRefresh;
    uint8 VisitNumber = 0;
};
