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

    /** Draws whatever describes the selected row. */
    virtual void ShowDetails() {}

    /** Names the lists, the one to start in first. Call once, before the window first opens. */
    void SetLists(std::initializer_list<UListView *> InLists);

    /** Fills a list. The player keeps their place when the selected row leaves. */
    template <typename RowType>
    void ShowRows(UListView &List, UTextBlock &Empty, const TArray<RowType> &Rows) {
        const int32 Selected = List.GetIndexForItem(List.GetSelectedItem());
        List.SetListItems(Rows);
        KeepPlace(List, Empty, Selected);
    }

    /** Selects a row if none is, once every list is filled. */
    void ShowSelection();

    /** Redraws once, after the last change of this frame. */
    void RefreshSoon();

    /** True while the player is in this list. */
    bool IsIn(const UListView &List) const { return CurrentList == &List; }
    UObject *GetSelectedRow() const { return CurrentList ? CurrentList->GetSelectedItem() : nullptr; }

    UMythicContainerInventory *GetContainer() const { return Container.Get(); }
    AMythicPlayerController *GetPatron() const { return Patron.Get(); }

    /** Gives an action a key while the window is open. */
    template <typename WindowType>
    FUIActionBindingHandle BindKey(const UInputAction *Action, void (WindowType::*Press)()) {
        return BindKey(Action, FSimpleDelegate::CreateUObject(static_cast<WindowType *>(this), Press));
    }

private:
    void Watch(UMythicInventoryComponent *Inventory);
    void KeepPlace(UListView &List, UTextBlock &Empty, int32 Selected);
    void HandleItemSelected(UObject *Item, UListView *List);
    void ShowActions();
    FUIActionBindingHandle BindKey(const UInputAction *Action, FSimpleDelegate Press);
    void RefreshNow();

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UListView>> Lists;

    /** The list the player is in. It stays when that list empties, so a repeated press never acts on another one. */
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
