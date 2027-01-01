#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "UI/Menu/MythicRunePickerCellWidget.h"
#include "UI/MythicActivatableWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicRunePickerWidget.generated.h"

class UButton;
class UCommonTextBlock;
class UInputAction;
class UMythicLoadoutPage;
class UMythicRuneDefinition;
class UMythicRuneSocketWidget;
class UMythicSectionHeader;
class UPanelWidget;
class URichTextBlock;
class UTexture2D;
class UListView;
class UMythicCollectionBar;
class UWidgetAnimation;

/** Each rune keeps its identity as the list recycles cells. */
UCLASS()
class MYTHIC_API UMythicRuneListItem : public UObject {
    GENERATED_BODY()
public:
    UPROPERTY() TObjectPtr<UMythicRuneDefinition> Rune;
    int32 Index = INDEX_NONE;
    int32 WornSlot = INDEX_NONE;
    EMythicRuneWorn Worn = EMythicRuneWorn::None;
    bool bUnlocked = false;
};

/**
 * The rune library, opened against one socket.
 *
 * One panel: the four sockets across the top so the target can be re-chosen without closing, a grid of every
 * rune with its category carried by the glow, and a detail card that answers hover and pad focus alike. A
 * locked rune stays reachable, because a library the player cannot see the shape of is one they cannot plan
 * against; only the verb is withheld. Every write is a server request and every redraw comes from the
 * replicated answer.
 */
UCLASS()
class MYTHIC_API UMythicRunePickerWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Spacer_L;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> FieldSpace;

    /** Keep a destination socket while the player browses the collection. */
    void OpenForSlot(int32 SlotIndex, UMythicLoadoutPage *InPage);

    /** Plays CloseAnim, leaves the layer and hands focus back to the socket the page opened from. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Runes")
    void Close();

    /** Re-targets the picker at another open socket without closing. */
    void SelectSocket(int32 SlotIndex);

    /** Equip, move or unequip by the cell's worn state; a locked cell shakes and shows its deed. */
    void ActivateCell(int32 CellIndex);

    /** Empties the selected socket. */
    void UnequipCurrent();

    /** Draws this component instead of the owning player's. Tests and spectating have no owning player. */
    void SetRuneSource(UMythicRuneComponent *Runes);

    /** Only worn or visible runes request their paintings. */
    UTexture2D *FindPreloadedIcon(const UMythicRuneDefinition *Rune);

    bool IsOnLayer() const { return bOnLayer; }

    int32 GetSelectedSlot() const { return SelectedSlot; }

    int32 GetCellCount() const { return CellState.Num(); }
    int32 OpeningCell() const;
    void PresentCell(UMythicRunePickerCellWidget &Cell, UObject *Choice);

    UMythicRunePickerCellWidget *GetCellWidget(int32 CellIndex) const;

    UMythicRuneSocketWidget *GetStripSocket(int32 SlotIndex) const;

    /** The rune a pooled cell currently points at. */
    const UMythicRuneDefinition *GetCellRune(int32 CellIndex) const;

    bool IsCellUnlocked(int32 CellIndex) const;

    EMythicRuneWorn GetCellWorn(int32 CellIndex) const;

protected:
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UFUNCTION()
    void HandleRunesChanged();

    UFUNCTION()
    void HandleRuneStateChanged();

    UFUNCTION()
    void HandleRuneRefused(int32 SlotIndex, EMythicRuneRefusal Reason);

    UFUNCTION()
    void HandleCellPressed(int32 CellIndex);

    UFUNCTION()
    void HandleCellFocusChanged(int32 CellIndex, bool bOn);

    UFUNCTION()
    void HandleStripPressed(int32 SlotIndex);

    UFUNCTION()
    void HandleStripFocusChanged(int32 SlotIndex, bool bOn);

    UFUNCTION()
    void HandleDismissClicked();

    UFUNCTION()
    void HandlePrimaryAction();

    UFUNCTION()
    void HandleActionsAction();

    UFUNCTION()
    void HandleOpenAnimFinished();

    UFUNCTION()
    void HandleCloseAnimFinished();

    /** WBP_RuneSocket, for the strip across the top. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    TSubclassOf<UMythicRuneSocketWidget> SocketClass;

    /** Sockets drawn in the strip. Matches the rune component's MaxSlots. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (ClampMin = "1", ClampMax = "8"))
    int32 StripSocketCount = 4;

    /** The focused rune offers Equip, Move, Swap or Unequip. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes|Input")
    TSoftObjectPtr<UInputAction> PrimaryAction;

    /** Clear the selected slot without losing the preview. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes|Input")
    TSoftObjectPtr<UInputAction> ActionsAction;

    /** The layer the picker is pushed onto. Activating a widget nothing parented puts it nowhere. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (Categories = "UI.Layer"))
    FGameplayTag PickerLayerTag;

    /** How far a locked cell is faded. Chains and a dimmed icon carry the rest; the cell stays reachable. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (ClampMin = "0.1", ClampMax = "1.0"))
    float LockedCellOpacity = 0.55f;

    /** Emblem on the title plate. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    TSoftObjectPtr<UTexture2D> TitleEmblem =
        TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Game/Mythic/UI/Icons/Emblem/T_Emblem_Sockets.T_Emblem_Sockets")));

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UWidget> Card;

    /** The NoDraw button behind the card; a click on the scrim closes. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UButton> Dismiss;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicSectionHeader> TitleHeader;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicCollectionBar> CollectionBar;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NoChoices;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DetailCard;

    /** Where the strip sockets go. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> SocketStrip;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> RuneList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneSocketWidget> DetailSocket;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> DetailName;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> DetailCategory;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<URichTextBlock> DetailDescription;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> DetailHint;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> OpenAnim;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> CloseAnim;

private:
    UPROPERTY(Transient) FUserWidgetPool SocketPool{*this};

    friend struct FMythicCollectionStudy;
    void BuildLibrary();
    void PrepareCells();
    void BuildStrip();
    void FilterCells();
    int32 CellFor(const UObject *Choice) const;
    UObject *ChoiceFor(int32 Index) const;
    void SelectRune(UObject *Choice);

    void RefreshAll();
    void RefreshStrip();
    /** Only changing the target socket can reorder runes under the pointer. */
    void SortCells();
    void RefreshCells();
    void RefreshHeaders();
    struct FChoice {
        int32 Cell;
        int32 Slot;
    };

    FChoice CurrentChoice() const;
    void RefreshDetail();
    void RefreshPrompts();

    void ShowDetailForRune(const UMythicRuneDefinition *Rune, bool bUnlocked);
    void ShowDetailForSocket(int32 SlotIndex);
    void SetSocketHeaderTrailing(const FText &Trailing);
    void ShowSealedNotice(int32 SlotIndex);
    void NoticeStrip(int32 SlotIndex, bool bOn);
    void RefuseLocally(int32 CellIndex, EMythicRuneRefusal Reason, int32 OtherSlot);

    void ShowOnLayer();
    void HideFromLayer();
    void FinishClose();
    void ReturnFocusToPage();

    void BindRunes();
    void UnbindRunes();
    UMythicRuneComponent *FindRuneComponent() const;

    /** Category rank from the page's authored order, then worn-here, unlocked, locked, then name. */
    int32 CategoryRank(const UMythicRuneDefinition *Rune) const;
    EMythicRuneRefusal CheckChoice(const UMythicRuneListItem &Choice) const;
    FText SocketCountText(const UMythicRuneComponent *Runes) const;

    UPROPERTY()
    TArray<TObjectPtr<UMythicRuneDefinition>> Library;

    UPROPERTY() TMap<FSoftObjectPath, TObjectPtr<UTexture2D>> IconCache;
    TSet<FSoftObjectPath> PendingIcons;

    UPROPERTY()
    TArray<TObjectPtr<UMythicRuneSocketWidget>> StripSockets;

    UPROPERTY(Transient) TArray<TObjectPtr<UMythicRuneListItem>> CellState;

    bool bStripDrawn = false;

    TWeakObjectPtr<UMythicLoadoutPage> Page;
    TWeakObjectPtr<UMythicRuneComponent> BoundRunes;
    TWeakObjectPtr<UMythicRuneComponent> RuneSource;

    FInputActionBindingHandle PrimaryBinding;
    FInputActionBindingHandle ActionsBinding;

    /** Registers or drops the dedicated unequip binding, which is how its action-bar prompt appears or hides. */
    void SetActionsBindingActive(bool bActive);

    int32 SelectedSlot = INDEX_NONE;
    int32 FocusedCell = INDEX_NONE;
    int32 FocusedStrip = INDEX_NONE;

    bool bOnLayer = false;
    bool bClosing = false;
};
