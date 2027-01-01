#pragma once

#include "CoreMinimal.h"
#include "Components/ListView.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicContainerMenuWidget.generated.h"

class AMythicPlayerController;
class UMythicSocketComponent;
struct FMythicSocketReceipt;
class UInputAction;
class UMythicContainerInventory;
class UMythicBackpackWidget;
class UMythicCollectionBar;
class UMythicHUDLayout;
class UPanelWidget;
class UMythicInventoryComponent;
class UMythicItemInstance;
class UMythicItemDetailsWidget;
class UTextBlock;

/** A window over the container a player has open and that player's bags. It leaves when the server closes the container.
 *  Mouse, keyboard and controller all act on the selected row, through the Accept and Interact keys. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicContainerMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** CommonUI carries the spoken label. The visible action shows the verb, coin and number side by side. */
    int32 GetActionPrice(FUIActionBindingHandle Binding, FText &Verb) const;
    bool IsWaitingForReceipt(FUIActionBindingHandle Binding) const;

protected:
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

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
    enum class EReceipt : uint8 { Pending, Paid, Refused };
    void ShowReceipt(const FText &Message, EReceipt Result, int32 Total);
    virtual UMythicItemInstance *SelectedItem() const;
    virtual FText InspectionSource() const;
    virtual int32 GetInspectionPrice() const { return 0; }
    virtual int32 GetStackPrice() const { return 0; }
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual FReply NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) override;
    void CloseInspection();
    bool IsInspecting() const { return QuotedFee > 0 || (!VendorShelf && InspectedItem.IsValid() && !IsInPack() && !IsEquipment()); }

    /** The mapped action that opens item details. Use the same Enhanced Input action as the pack's slot comparison. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inspect") TObjectPtr<UInputAction> InspectAction;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UMythicItemDetailsWidget> InspectCard;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> Inspection;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UPanelWidget> Counter;

    /** At a stall the shop and pack remain usable during inspection. */
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> VendorShelf;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> KeeperSpace;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> PairShade;

    /** The same player-owned pack is loaned to shops, chests and workstations. */
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> PackHost;
    bool IsInPack() const;
    bool IsEquipment() const;
    UFUNCTION()
    virtual UWidget *VisitPockets(EUINavigation Direction);
    virtual bool NeedsPack() const { return true; }
    virtual UListView *PackNeighbour() const { return Lists[0]; }
    void ShowActions();

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UMythicCollectionBar> CollectionBar;

    void ConnectCollection(UListView &List, UTextBlock &Empty);
    void ShowCollection(UListView &List, UTextBlock &Empty, bool bFilterChanged = false);
    bool CanConfirm() const;
    bool CanTrade() const;
    void ProtectReplacement();

    /** Names the lists, the one to start in first. Call once, before the window first opens. */
    void SetLists(std::initializer_list<UListView *> InLists);

    /** Fills a list. The player keeps their place when the selected row leaves. */
    template <typename RowType>
    void ShowRows(UListView &List, UTextBlock &Empty, const TArray<RowType> &Rows) {
        UObject *Selected = List.GetSelectedItem();
        const int32 Previous = List.GetIndexForItem(Selected);
        List.SetListItems(Rows);
        const int32 Kept = List.GetIndexForItem(Selected);
        KeepPlace(List, Empty, Kept == INDEX_NONE ? Previous : Kept);
        if (Previous != INDEX_NONE && Kept == INDEX_NONE && IsIn(List)) ProtectReplacement();
    }

    static void SelectListRow(UListView &List, int32 Index);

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
    void HandleRowHover(UObject *Item, bool bHovered, UListView *List);
    void AdvanceEmptySlot();
    TWeakObjectPtr<UObject> OccupiedPackRow;
    FText EmptyCollection;
    TWeakObjectPtr<UObject> Replacement;
    double AutomaticSelectionUntil = 0.;
    TWeakObjectPtr<UObject> HoveredRow;
    TWeakObjectPtr<UListView> HoveredList;
    void Inspect();
    void UpdateInspection();
    void FrameOffer(bool bPair);
    void InteractSelection();
    void UpdateCommands();
    void PriceAction(FUIActionBindingHandle Binding, const FText &Verb, int32 Price);
    void HideReceipt();
    bool bWaitingForReceipt = false;
    void RefreshReceiptState();
    FTimerHandle ReceiptTimer;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UCommonTextBlock> Txt_Receipt;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UMythicGoldAmount> PaidAmount;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> ReceiptLine;
    FUIActionBindingHandle PricedBinding;
    FText PricedVerb;
    int32 ActionPrice = 0;
    TArray<int32, TInlineAllocator<4>> OccupiedTargets;
    FGuid InspectedItem;
    FGuid DismissedPreview;
    FUIActionBindingHandle InspectBinding;

    void BorrowPack();
    bool HasCategoryFocus() const;
    void EnterCategory();
    void ReturnPack();

    UFUNCTION()
    UWidget *ReturnToCounter(EUINavigation Direction);

    TWeakObjectPtr<UListView> CounterList;
    TWeakObjectPtr<UObject> CounterItem;
    int32 CounterRow = 0;
    void AcceptSelection();
    FUIActionBindingHandle BindKey(const UInputAction *Action, FSimpleDelegate Press);
    void RefreshNow();
    void VisitChanged();
    void LeaveCounter();

    UFUNCTION()
    void HandleSlotUpdated(int32 UpdatedSlotIndex);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UListView>> Lists;

    /** The list the player is in. It stays when that list empties, so a repeated press never acts on another one. */
    UPROPERTY(Transient)
    TObjectPtr<UListView> CurrentList;

    TWeakObjectPtr<UMythicHUDLayout> Lender;
    TWeakObjectPtr<UMythicBackpackWidget> BorrowedBackpack;
    FUIActionBindingHandle AcceptBinding;
    FUIActionBindingHandle InteractBinding;

    int32 RecoveryQuote() const;
    void BeginRecovery(int32 Fee);
    void RecoverStone(int32 Index);
    void FinishRecovery(FGuid Operation, const FMythicSocketReceipt &Receipt);
    void LeaveRecovery();
    TWeakObjectPtr<UMythicSocketComponent> Workshop;
    TWeakObjectPtr<UMythicItemInstance> RecoveryItem;
    // Confirming recovery must not arm Sell on the same item. Back or choosing another item ends review.
    FGuid ReviewedHost;
    FGuid PendingRecovery;
    int32 QuotedFee = 0;
    TArray<FGuid, TInlineAllocator<4>> OfferedStones;
    bool bRestorePreview = false;
    TWeakObjectPtr<UMythicContainerInventory> Container;
    TWeakObjectPtr<AMythicPlayerController> Patron;
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> WatchedInventories;
    FTimerHandle PendingRefresh;
    uint8 VisitNumber = 0;
    FName LeavingCounter;
};
