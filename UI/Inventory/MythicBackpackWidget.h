// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/DragDropOperation.h"
#include "FieldNotificationId.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicBackpackWidget.generated.h"

class UCommonActionWidget;
class UMythicBoundActionButton;
class UCommonTextBlock;
class UTextBlock;
class USizeBox;
class UInputAction;
class UImage;
class UTexture2D;
class UPanelWidget;
class UItemSlotVM;
class UMythicItemInstance;
class UMythicIllustration;
class UInventoryTabVM;
class UInventoryVM;
class UListView;
class UTileView;

/** The local player's inventory travels between screens with its existing MVVM sources and selection. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicBackpackWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** Refresh the same inventory and equipment positions for every visit. */
    void Present();
    void RefreshPack();
    UTileView *GetPackGrid() const { return BagGrid; }
    const auto &GetSlotViews() const { return SlotViews; }
    UTileView *GetTools() const { return Tools; }
    UTileView *GetArmour() const { return WornGrid; }
    UTileView *GetAccessories() const { return Accessories; }
    UListView *GetCategories() const { return Compartments; }
    UInventoryVM *GetInventory() const;
    UFUNCTION()
    UWidget *ReturnToPockets(EUINavigation Direction);
    UWidget *FocusPocket(EUINavigation Direction, bool bPreferGoods);
    enum class ECounterStep : uint8 { Default, Handled, Stock, Categories };
    ECounterStep NavigateAtCounter(UListView &List, EUINavigation Direction);
    static int32 NextOccupied(int32 Here, int32 Count, int32 Columns, EUINavigation Direction, TFunctionRef<bool(int32)> HasItem);
    bool HasCategoryFocus() const;
    FText CategoryAction(bool bAtCounter = false) const;
    void OpenCategory(bool bAtCounter = false);
    void CycleCategory(int32 Step);
    void BrowseGems(UMythicItemInstance *Host, FGameplayTag Restriction);
    void ReturnFromGems();
    bool IsChoosingStone() const { return bFitting; }
    void DragAcrossCategory(UObject *Category);
    /** The cursor has its own DPI scaler. Keep the brush proportions even during a press or resize. */
    static FVector2D CarrySize(const FGeometry &Icon, FVector2D Natural, float Dpi);
    UWidget *Carry(const UMythicIllustration &Source, const UMythicItemInstance &Item);
    void RevealItem(const FGuid &ItemId);
    void AllowSorting(bool bAllowed);
    void MountGear(UWidget *Header, UWidget *Side, UWidget *Base);
    void AllowKitInput(bool bAllow);
    float WearerCentre() const;

    DECLARE_DELEGATE_TwoParams(FMoveItem, const FMythicInventorySourceLocator &, int32);
    FMoveItem OnMove;
    DECLARE_DELEGATE_OneParam(FActivateItem, UItemSlotVM *);
    FActivateItem OnActivateItem;
    DECLARE_DELEGATE_RetVal_TwoParams(bool, FCheckMove, const FMythicInventorySourceLocator &, int32);
    FCheckMove OnCheckMove;
    void HighlightEquipment(TConstArrayView<int32> Positions);

    // Quantity selection borrows the same two actions for large steps.
    DECLARE_DELEGATE_OneParam(FStepCategory, int32);
    FStepCategory OnStepCategory;
    FSimpleDelegate OnChooseCategory;
    FSimpleDelegate OnCategoryFocusChanged;
    FSimpleDelegate OnPocketReplaced;
    UTileView *GetWeapon() const { return Weapon; }
    UTileView *GetPouches() const { return Pouches; }

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> BookSize;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> PocketSize;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> ProfileMount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> RunesMount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> AbilitiesMount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> MoreAbove;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> MoreBelow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousCategoryGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextCategoryGlyph;
    /** Moves left through carried categories. Its active key appears left of the tabs in Gear and at a counter. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack|Input") TObjectPtr<UInputAction> PreviousCategory;
    /** Moves right through carried categories. Its active key appears right of the tabs in Gear and at a counter. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack|Input") TObjectPtr<UInputAction> NextCategory;
    /** Single action shared by Gear, vendors and storage. The displayed glyph follows remaps. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack|Input") TObjectPtr<UInputAction> SortCategory;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> SortButton;

    /** Most rows visible at once, at least one. Higher values lengthen the bag. Additional rows scroll. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack", meta = (ClampMin = "1"))
    int32 VisibleRowsLimit = 7;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> BodyPage;
    UPROPERTY(BlueprintReadOnly, Category = "Backpack", meta = (BindWidget)) TObjectPtr<UTileView> WornGrid;
    UPROPERTY(BlueprintReadOnly, Category = "Backpack", meta = (BindWidget)) TObjectPtr<UListView> Compartments;
    UPROPERTY(BlueprintReadOnly, Category = "Backpack", meta = (BindWidget)) TObjectPtr<UTileView> BagGrid;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PackCount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGoldAmount> Wallet;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PackFooter;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> TabPreview;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ActiveCategory;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> EmptyGems;

    /** Illustration for the filter that shows socketable items in the pack. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack") TObjectPtr<UTexture2D> GemsIcon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTileView> Accessories;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTileView> Tools;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTileView> Weapon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTileView> Pouches;

    /** Player profile group shown head to foot beside the character. One equipment group, in authored order. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack", meta = (Categories = "Inventory.Group.Equipment"))
    FGameplayTag ArmourGroup;

    /** Player profile group for jewellery and artefacts opposite the armour. One group, in authored order. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack", meta = (Categories = "Inventory.Group.Equipment"))
    FGameplayTag AccessoryGroup;

    /** Player profile group below the armour. Changing this changes the displayed weapon positions only. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack", meta = (Categories = "Inventory.Group.Equipment"))
    FGameplayTag WeaponGroup;

    /** Player profile group below the accessories. Changing this moves the quick positions without granting effects. */
    UPROPERTY(EditDefaultsOnly, Category = "Backpack", meta = (Categories = "Inventory.Group.Equipment"))
    FGameplayTag PouchGroup;

    /** Optional short fade of the contents after a category change. The controls never move. */
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> Browse;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> CarriedItem;
    FUIActionBindingHandle PreviousBinding;
    FUIActionBindingHandle NextBinding;
    FUIActionBindingHandle SortBinding;
    bool bSortAllowed = true;
    void SortContents();
    void UpdateSortButton();
    FGuid SortedItem;
    UFUNCTION()
    void OnPackReceipt(const FMythicInventoryActionReceipt &Receipt);
    float GearWidth = 0.f;
    float PageTrim = 0.0f;
    float GridTrim = 0.0f;
    int32 LastPageOffset = 0;
    bool bAbove = false;
    bool bBelow = false;

    int32 PocketColumns() const;
    void ResizePockets(int32 Capacity);
    void UpdateOverflow(float Offset, float Remaining);
    void StepCategory(int32 Direction);
    void SelectCategory(UObject *Item);
    void ChooseTab(UInventoryTabVM *Tab, bool bPlayFeedback);
    void UnbindInventory();

    void OnInventoryChanged(UObject *, UE::FieldNotification::FFieldId Field);
    void RefreshTotals();
    TWeakObjectPtr<UInventoryVM> BoundInventory;
    TWeakObjectPtr<UInventoryTabVM> DisplayedTab;
    TMap<TWeakObjectPtr<UInventoryTabVM>, TWeakObjectPtr<UObject>> PocketByTab;
    int32 PreviousPocketIndex() const;
    TPair<UTileView *, int32> FirstEquipment() const;
    UPROPERTY(Transient) TObjectPtr<UInventoryTabVM> Gems;
    UPROPERTY(Transient) TArray<TObjectPtr<UInventoryTabVM>> Categories;
    TWeakObjectPtr<UInventoryTabVM> PreviousTab;
    float PreviousOffset = 0.f;
    FGameplayTag StoneRestriction;
    TWeakObjectPtr<UMythicItemInstance> FittingHost;
    bool bFitting = false;
    bool bGemsDirty = false;
    void GatherGemSlots();
    void RefreshGemSlots();
    UFUNCTION()
    void OnSlotUpdated(int32 Position);
    bool bRefreshInProgress = false;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UTileView>> SlotViews;
};

/** Crossing a tab while dragging opens its contents without losing the original stack. */
UCLASS(Abstract)
class MYTHIC_API UMythicPackTab : public UMythicListEntry {
    GENERATED_BODY()

public:
    static void BindCaption(UListView &Tabs, UWidget &Current, UTextBlock &Preview);

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> FocusMark;
    void RefreshCategoryActions(bool bFocused);

protected:
    virtual void NativeOnListItemObjectSet(UObject *Item) override;
    virtual void NativeOnEntryReleased() override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnRemovedFromFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual bool NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
};

/** Capture the physical item when the drag starts. UI recycling or replication can change the tile before release. */
UCLASS()
class MYTHIC_API UMythicSlotDrag : public UDragDropOperation {
    GENERATED_BODY()

public:
    UPROPERTY(Transient) FMythicInventorySourceLocator Source;
    UPROPERTY(Transient) TWeakObjectPtr<UMythicBackpackWidget> SourcePack;
    void DragCancelled_Implementation(const FPointerEvent &PointerEvent) override;
};

/** The open world behind Gear receives only intentional world releases. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicGroundDrop : public UCommonUserWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual void NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual bool NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DropHint;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicInventoryCell : public UMythicListEntry {
    GENERATED_BODY()

public:
    void ShowFit(TConstArrayView<int32> Positions);
    void RefreshQuantity();

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnDragEnter(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual void NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual void NativeOnEntryReleased() override;
    virtual FReply NativeOnPreviewMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) override;
    void NativeOnMouseCaptureLost(const FCaptureLostEvent &CaptureLostEvent) override;
    virtual void NativeOnDragDetected(const FGeometry &Geometry, const FPointerEvent &Event, UDragDropOperation *&Operation) override;
    virtual bool NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> IconImage;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> GhostIcon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> StackLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Pocket;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> FitMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> RejectMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> TargetLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> TierMarks;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> BrokenMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> JunkMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> EmptyFocus;

    /** Distance right and down from the pointer measured in icon widths and heights. Raise either from 0 to 1 to uncover more of a drop target. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory", meta = (ClampMin = "0", ClampMax = "1"))
    FVector2D DragClearance = FVector2D(.4, .3);

    /** Normal pack view. Lower from 1 to 0 to fade the junk icon and rarity wash without hiding the quantity or selection. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory", meta = (ClampMin = "0", ClampMax = "1"))
    float DiscardOpacity = .45f;

    /** High contrast pack view. Raise from 0 to 1 to keep more of the junk item and its tier colour visible. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory", meta = (ClampMin = "0", ClampMax = "1"))
    float DiscardContrastOpacity = .66f;

private:
    virtual void PaintSelection(bool bSelected) override;
    void RefreshMarks();
    void UnbindSlot();
    TWeakObjectPtr<UItemSlotVM> ItemSlot;
    FGuid PaintedItem;
    bool bOccupiedSlot = false;
    UPROPERTY(Transient) FMythicInventorySourceLocator PressedItem;
    bool PressMatches() const;
    bool bFits = false;
    bool bDragTarget = false;
    void PreviewTarget(bool bAccept, bool bReject);
};
