// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetManagerTypes.h"
#include "GameplayTagContainer.h"
#include "Blueprint/WidgetNavigation.h"
#include "Components/ListViewBase.h"
#include "Containers/Ticker.h"
#include "Engine/TimerHandle.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "UI/MythicActivatableWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicCharacterPageWidget.generated.h"

struct FMythicSocketReceipt;
class UBorder;
class UCommonButtonBase;
class UCommonTextBlock;
class UHorizontalBox;
class UImage;
class UInputAction;
class UInventorySelectionVM;
class UInventoryTabVM;
class UInventoryVM;
class UItemSlotVM;
class UListView;
class UListViewBase;
class UMythicHUDLayout;
class UMythicBoundActionButton;
class UMythicInventoryComponent;
class UMythicInventoryInteractionCoordinator;
class UMythicItemDetailsWidget;
class UMythicAppearanceWidget;
class UOverlay;
class UPanelWidget;
class UTexture2D;
class UUserWidget;
class UWidget;
struct FAnalogInputEvent;
struct FGeometry;
struct FPointerEvent;

/** Local commands shared by clickable inventory controls and controller input. */
UENUM()
enum class EMythicInventoryUICommand : uint8 {
    QuantityDecrease,
    QuantityIncrease,
    QuantityDecreaseLarge,
    QuantityIncreaseLarge,
    ConfirmQuantity,
    Cancel,
};

UCLASS()
class MYTHIC_API UMythicCharacterPageWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** Closes the character page's active inventory modal; browsing declines so the menu shell handles Back. */
    virtual bool TryHandleNestedBackAction() override;

    /** An empty pack can use the space normally reserved for item details. */
    float PreparePortrait();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void DeactivateMappingContext() override;
    virtual void NativeDestruct() override;

    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    UPROPERTY(Transient)
    FUserWidgetPool CharacterPool{*this};
    virtual UWidget *NativeGetDesiredFocusTarget() const override;
    virtual FReply NativeOnAnalogValueChanged(
        const FGeometry &InGeometry,
        const FAnalogInputEvent &InAnalogEvent) override;
    virtual FReply NativeOnPreviewMouseButtonDown(
        const FGeometry &InGeometry,
        const FPointerEvent &InMouseEvent) override;
    virtual FReply NativeOnMouseMove(const FGeometry &InGeometry, const FPointerEvent &InMouseEvent) override;
    virtual void NativeOnMouseLeave(const FPointerEvent &InMouseEvent) override;
    void HandleOwnerFocusChanging(const FFocusEvent &Event, const FWeakWidgetPath &PreviousPath,
        const TSharedPtr<SWidget> &PreviousWidget, const FWidgetPath &NewPath,
        const TSharedPtr<SWidget> &NewWidget);
    FDelegateHandle DetailsFocusHandle;

    /** Performs the contextual primary verb for the selected slot (equip, unequip, use, or inspect). */
    UFUNCTION()
    void HandlePrimaryInventoryAction();

    UFUNCTION()
    void HandleToggleInventoryJunk();

    UFUNCTION()
    void HandleMoveInventoryAction();

    UFUNCTION()
    void HandleSocketInventoryAction();

    UFUNCTION()
    void HandleDropInventoryAction();

    /** Compare against each occupied position without changing the equip destination. */
    UFUNCTION()
    void HandleCompare();

    /** Receives the authoritative result for a correlated player-inventory request. */
    UFUNCTION()
    void HandleInventoryActionReceipt(const FMythicInventoryActionReceipt &Receipt);

    /** Presents already-localized coordinator feedback without creating page-local transport state. */
    UFUNCTION()
    void HandleInventoryInteractionFeedback(const FText &Message, bool bIsError);

    /** Refreshes mutation affordances while navigation and item details remain interactive. */
    UFUNCTION()
    void HandleInventoryPendingChanged(
        bool bPending,
        const FMythicInventoryActionSubmission &Submission);

    /** Coalesces replicated slot changes so selection is restored after the view model refreshes. */
    UFUNCTION()
    void HandleInventorySlotUpdated(int32 SlotIndex);

    /** Where the borrowed inventory sits while this tab is up. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> InventoryHost;

    /** Contextual confirm action: Enter/A. Mouse activates the same rail button directly. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventoryPrimaryInputAction;

    /** Marks or unmarks junk in the bag, or removes a focused rune. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventoryActionsInputAction;

    /** Picks up the current item and lets the player choose a destination slot. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventoryMoveInputAction;

    /** Input action that moves focus to the first socket on the selected item's card. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventorySocketInputAction;

    /** Opens the quantity and confirmation prompt for dropping a carried item. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventoryDropInputAction;

    /** Opens the paired comparison or advances to the next worn item. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Inventory|Input")
    TSoftObjectPtr<UInputAction> InventoryCompareInputAction;

    /** Host that receives the persistent item-details widget for the selected physical item. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> DetailsHost;

    /** WBP_ItemDetails. One typed instance for the page's lifetime; never created per selection or comparison. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Character")
    TSubclassOf<UMythicItemDetailsWidget> ItemDetailsClass;

    /** Fitting room opened from the mirror beside the character name. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Character")
    TSubclassOf<UMythicAppearanceWidget> AppearanceClass;

private:

    enum class EInventoryPageState : uint8 {
        Browsing,
        MoveTarget,
        Quantity,
        ChoosingGem,
        ChoosingWell,
    };

    /** Stable authored identity for a repeated equipment slot, independent of its current absolute array index. */
    struct FEquipmentTargetKey {
        FGameplayTag GroupTag;
        FPrimaryAssetId SlotDefinitionId;
        int32 EntryIndex = INDEX_NONE;
        int32 RepetitionOrdinal = 0;

        bool operator==(const FEquipmentTargetKey &Other) const {
            return GroupTag == Other.GroupTag
                && SlotDefinitionId == Other.SlotDefinitionId
                && EntryIndex == Other.EntryIndex
                && RepetitionOrdinal == Other.RepetitionOrdinal;
        }
    };

    struct FEquipmentTarget {
        FEquipmentTargetKey Key;
        int32 SlotIndex = INDEX_NONE;
        int32 GroupDisplayOrder = 0;
        FText DisplayName;
        bool bExpectEmpty = true;
        FGuid OccupantGuid;
        int32 OccupantQuantity = 0;
    };

    UPROPERTY() TObjectPtr<UMythicAppearanceWidget> AppearanceEditor;
    void OpenAppearance();
    UMythicHUDLayout *FindHUDLayout() const;

    void BorrowInventory();

    void ConnectInventoryFooter(UWidget *Bag);
    void RestoreInventoryFooterNavigation();
    TMap<TWeakObjectPtr<UWidget>, FWidgetNavigationData> BorrowedFooterDownRules;

#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicInventoryFooterNavigationTest;
    friend class FMythicInventoryDetailsSourceTest;
#endif

    /** Makes the borrowed bag wrap to its column; the shared asset stays neutral for the equipment rows. */
    void ReturnInventory();

    bool IsFitting() const;
    bool IsGemTarget(const FMythicInventorySourceLocator &Source, int32 Destination) const;
    bool CanPlaceStone(const FMythicInventorySourceLocator &Source, int32 Destination) const;
    void DropStone(const FMythicInventorySourceLocator &Source, int32 Destination);
    void StartFitting(UItemSlotVM *Target, EInventoryPageState Mode);
    void ChooseWell(int32 Index, const FMythicInventorySourceLocator *Drag);
    void PickGem(UItemSlotVM *Entry);
    void PreviewStone(const FMythicInventorySourceLocator &Entry);
    void ConfirmGem();
    void PlaceStone(const FMythicInventorySourceLocator &Source, int32 Index);
    void GemResult(FGuid Request, const FMythicSocketReceipt &Receipt);
    void StoneRefused();
    void ShowGemActions();
    void FinishFitting(bool bReturn);

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicItemDetailsWidget> GemReading;
    UPROPERTY(Transient) FMythicInventorySourceLocator GemHost;
    UPROPERTY(Transient) FMythicInventorySourceLocator Stone;
    TWeakObjectPtr<class UMythicSocketComponent> Sender;
    FGuid GemRequest;
    int32 ChosenWell = INDEX_NONE;

    void BindSlotSelection();
    void UnbindSlotSelection();

    void BindBagViewModel(UInventoryVM *PreferredVM = nullptr);
    void CycleBagCategory(int32 Direction);
    void BrowseCategory();
    void SetKitFocus(bool bFocused);
    void KitChanged();
    void ShowKitActions();
    void SetPrompt(UMythicBoundActionButton *Button, bool bVisible, const FText &Label, bool bEnabled = true,
                   const FText &Alternate = FText());
    void ActivateItem(UItemSlotVM *SlotVM);
    bool bKitFocus = false;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicLoadoutPage> FieldKit;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> InventoryActionBar;
    void FocusInitialSlot();

    void BindInventoryInputs();
    void ReleaseInventoryInputs();
    void BindInventoryEvents();
    void ReleaseInventoryEvents();
    void ResetInventoryInteractionState();
    void RefreshInventoryActionBar();
    void RefreshDetailsForSelection();
    void ExecuteInventoryUICommand(EMythicInventoryUICommand Command);

    void OpenDropQuantityPanel();
    bool HasInventoryModal() const;
    void ShowInventoryModal();
    void HideInventoryModal();
    void AdjustDropQuantity(int32 Delta);
    void CloseInventoryModal(bool bRestoreSourceSelection = true);
    void SetFeedback(const FText &Message, bool bIsError = false);
    FTSTicker::FDelegateHandle FeedbackLifetime;

    UItemSlotVM *GetSelectedSlot() const;
    UItemSlotVM *GetBrowsingActionSlot() const;
    UItemSlotVM *SelectInventoryShortcutSlot();
    UMythicInventoryComponent *GetInventoryComponent() const;
    bool BuildSourceLocator(struct FMythicInventorySourceLocator &OutSource) const;
    bool BuildTargetLocator(int32 SlotIndex, struct FMythicInventoryTargetLocator &OutTarget) const;
    bool CanMoveSelectionToSlot(int32 TargetSlotIndex, FText *OutReason = nullptr) const;
    TArray<FEquipmentTarget> BuildEquipmentTargets(UItemSlotVM *SourceSlotOverride = nullptr) const;
    TArray<int32, TInlineAllocator<4>> ComparisonSlots(UItemSlotVM *Source) const;
    int32 FindUnequipDestination() const;
    void ResolveActiveEquipmentTarget();
    FEquipmentTargetKey BuildEquipmentTargetKey(int32 SlotIndex) const;
    bool IsMutationPending() const;
    UMythicInventoryInteractionCoordinator *GetInventoryInteractionCoordinator() const;
    FText GetSlotDisplayName(int32 SlotIndex) const;
    void BeginMoveTargetSelection();
    void ConfirmMoveTarget();
    void DropOnSlot(const FMythicInventorySourceLocator &Source, int32 TargetSlotIndex);
    bool CanDragTo(const FMythicInventorySourceLocator &Source, int32 Destination) const;
    void SubmitMoveToSlot(int32 TargetSlotIndex);
    void SubmitUse();
    void SubmitDrop(int32 Quantity);
    void SubmitSetJunk();
    void HandleSubmittedRequest(int64 RequestId);

    void SetSelectedSlot(UItemSlotVM *SlotVM, UListViewBase *SourceList);
    void ClearOtherListSelections(UListViewBase *Except);
    void ScheduleRestoreSelection(bool bRestoreFocus = false);
    void RestoreSelectionByGuid(bool bRestoreFocus = false);
    UListViewBase *FindListSelecting(UObject *Item) const;

    TWeakObjectPtr<UInventoryVM> BoundInventoryVM;

    FInputActionBindingHandle PrimaryBinding;
    FInputActionBindingHandle JunkBinding;
    FInputActionBindingHandle MoveBinding;
    FInputActionBindingHandle SocketBinding;
    FInputActionBindingHandle DropBinding;
    FInputActionBindingHandle CompareBinding;

    EInventoryPageState InventoryPageState = EInventoryPageState::Browsing;
    int32 QuantityValue = 1;
    int32 QuantityMaximum = 1;
    int32 ActiveTargetSlotIndex = INDEX_NONE;
    bool bSynchronizingSelection = false;
    bool bSelectionRestoreScheduled = false;
    bool bSelectionRestoreFocus = false;
    FGuid SelectedItemGuid;
    FGuid ActionSourceGuid;
    int32 LastSelectedSlotIndex = INDEX_NONE;
    bool bEmptySpread = false;
    void MakeRoomForFirstItem();
    int32 ActionSourceSlotIndex = INDEX_NONE;
    TWeakObjectPtr<UListViewBase> SelectedList;

    /** Last target choice per item family; stable authored keys survive slot-array reorder and replication refresh. */
    TMap<FGameplayTag, FEquipmentTargetKey> StickyEquipmentTargetKeys;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> InventoryFeedback;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UWidget> InventoryModalLayer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> InventoryModalTitle;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> InventoryModalBody;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> StackStepper;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> OneLess;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> OneMore;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> KeepStack;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> DropStack;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> DropButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> MoveButton;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UMythicBoundActionButton> PrimaryActionButton;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UMythicBoundActionButton> TargetActionButton;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> JunkButton;

    /** Action on an unmarked item. Both translations share the width of the longer one. */
    UPROPERTY(EditDefaultsOnly, Category = "Inventory|Actions")
    FText MarkJunkLabel;

    /** Action that removes the junk mark while keeping the item in the same pocket. */
    UPROPERTY(EditDefaultsOnly, Category = "Inventory|Actions")
    FText UnmarkJunkLabel;

    /** Selects the first slot that actually holds something, so the detail column opens with content. */
    void SelectFirstOccupiedSlot();

    static ITypedUMGListView<UObject *> *AsTypedList(class UListViewBase *List);

    void HandleSlotSelectionChanged(UObject *Item);

    void HandleSlotClicked(UObject *Item);

    void HandleSlotHoverChanged(UObject *Item, bool bIsHovered);

    UListViewBase *FindListContaining(UObject *Item) const;

    void BuildDetailsCard();

    void ShowDetailsFor(UObject *SlotVM);
    bool IsPointerOverDetails() const;
    void RefreshPointerDetails();
    void FollowPointer();
    bool OnSocketPath() const;
    bool DeferPointer(class UMythicLoadoutChoice *Choice);
    FTSTicker::FDelegateHandle PointerDwell;

    void ClearDetailsSource();

    TArray<TWeakObjectPtr<class UListViewBase>> BoundSlotLists;

    UPROPERTY(Transient)
    TObjectPtr<UMythicItemDetailsWidget> DetailsCard;

    UPROPERTY(Transient)
    TObjectPtr<UWidget> DetailsSurface;

    TWeakObjectPtr<UItemSlotVM> DisplayedDetailsSlot;
    TWeakObjectPtr<UItemSlotVM> UnderCursor;
    TWeakObjectPtr<UItemSlotVM> HoveredDetailsSlot;
    TWeakObjectPtr<UItemSlotVM> NavigatedDetailsSlot;
    bool bDetailsFromNavigation = false;

    FGuid HoveredItemGuid;

    FGuid PinnedDetailsGuid;

    UPROPERTY(Transient)
    TWeakObjectPtr<UWidget> BorrowedInventory;

    UPROPERTY(Transient)
    TWeakObjectPtr<UMythicHUDLayout> Lender;
};
