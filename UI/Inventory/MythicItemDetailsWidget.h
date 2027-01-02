// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/ViewModels/MythicItemComparisonTypes.h"
#include "UI/MythicActivatableWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicItemDetailsWidget.generated.h"

class UMythicItemValue;
class UCommonTextBlock;
class UMythicItemIdentity;
class UMythicItemCondition;
class UMythicSocketRowWidget;
class UMythicBoundActionButton;
class UMythicItemInstance;
class UMythicItemizationDataRegistrySubsystem;
class UGridPanel;
class UScrollBox;
class USizeBox;
struct FMythicItemFact;

/** Presentation state for the affix portion of an item-details card. */
UENUM(BlueprintType)
enum class EMythicAffixSectionState : uint8 {
    Empty,
    Loading,
    Ready,
    Error
};

/**
 * Readiness-safe native base for WBP_ItemDetails' affix section.
 *
 * It consumes immutable item snapshots through UItemTooltipVM's canonical projection seam, and never performs a
 * synchronous semantic or presentation asset load while rebuilding the panel.
 */
UCLASS(Abstract, Blueprintable)
class MYTHIC_API UMythicItemDetailsWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /**
     * Presents one candidate inside this persistent ItemDetails card and optionally projects inline comparison
     * against the exact occupied target described by ComparisonContext. Both sides are built from one committed
     * semantic revision; stale identities or empty targets retain ordinary candidate presentation without deltas.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Item Details")
    void PresentItemStatSections(
        UMythicItemInstance *CandidateItem,
        const FMythicItemDetailsComparisonContext &ComparisonContext);

    /** Clears the represented item, pooled rows, and all transient comparison presentation. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Item Details")
    void ClearPresentedItem();

    /** A container can inspect stock using the same presentation without offering socket edits. */
    void SetInspectionSource(const FText &InSource, int32 Quote = 0, FText Stock = {}) {
        InspectionSource = InSource;
        InspectionPrice = Quote;
        InspectionStock = MoveTemp(Stock);
    }
    bool ShowsOffer(const FGuid &Item, int32 Price) const {
        return InspectionSource.IsSet() && Price > 0 && InspectionPrice == Price && RequestedCandidateGuid == Item;
    }
    bool IsComparing() const { return bRequestedComparisonActive; }
    UWidget *FirstSocket() const;
    UMythicBoundActionButton *GetSocketButton() const;
    void StartSocketSelection();
    void ChooseSocket();
    bool ContainsPointer(const FVector2D &ScreenPoint) const;
    bool OnSocketPath(const FGeometry &From, const FVector2D &Point) const;
    UMythicSocketRowWidget *GetSocketRow() const { return SocketRow; }
    FSimpleDelegate OnReadingChanged;
    FSimpleDelegate OnLastSocketFilled;

    /**
     * Moves the existing ItemDetails scroll surface by SlateUnits without changing inventory focus. Returns false
     * for an unavailable optional scroll surface or a non-finite/no-op delta.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Item Details")
    bool ScrollDetailsBy(float SlateUnits);

    /**
     * Compatibility entry point for existing ItemDetails Blueprint graphs; forwards to ordinary no-comparison
     * presentation and never constructs a comparison view model.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Item Details",
              meta = (DisplayName = "Refresh Item Stat Sections"))
    void RefreshAffixSection(UMythicItemInstance *Item);

    /** Current readiness and rendering state of the affix section. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category = "Mythic|Item Details")
    EMythicAffixSectionState AffixSectionState = EMythicAffixSectionState::Empty;

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual int32 NativePaint(const FPaintArgs &Args, const FGeometry &Geometry, const FSlateRect &CullingRect,
        FSlateWindowElementList &Elements, int32 Layer, const FWidgetStyle &Style, bool bParentEnabled) const override;

    UPROPERTY(Transient)
    FUserWidgetPool ReadingPool{*this};

    /** Each item ends after its own sockets, lore and cost. */
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UGridPanel> PropertyRows;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UGridPanel> GemRows;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UGridPanel> EquippedPropertyRows;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UGridPanel> EquippedGemRows;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> EquippedConditionCell;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> EquippedColumn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> WornEffects;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicItemCondition> SelectedCondition;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicItemCondition> EquippedCondition;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicSocketRowWidget> WornSocketRow;
    /** The slot view model drives the inspected item's junk mark. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Inventory", meta = (BindWidget))
    TObjectPtr<UMythicItemIdentity> SelectedIdentity;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicItemIdentity> EquippedIdentity;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicSocketRowWidget> SocketRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ReadStatus;
    /** Desired width per column in design units. The menu limits the whole reading area on smaller displays. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Item Details", meta = (ClampMin = "1.0"))
    float ColumnWidth;

    /** Minimum column width in design units for multiple sockets or an inlaid stone. Increase it to keep
     * stone bonuses on one line at the cost of slightly smaller type when two readings share the screen. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Item Details", meta = (ClampMin = "1.0"))
    float InlaidColumnWidth;

    /** Indentation of the secondary weapon values below the DPS figure, in design units. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Item Details", meta = (ClampMin = "0.0"))
    float CoreInset = 24.f;

    /** Vertical gap between groups in design units. Increase it to separate the same groups on both cards. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Item Details", meta = (ClampMin = "0.0"))
    float SectionGap = 16.f;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> FitPlate;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> TooltipLimit;
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> Reveal;

    /** Optional existing scroll surface used by mouse wheel and gamepad right-stick forwarding. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Item Details", meta = (BindWidgetOptional))
    TObjectPtr<UScrollBox> DetailsScrollBox;

    /** The same value widget reads either item, including its own modifiers and powers. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Item Details|Affixes",
              meta = (AllowAbstract = "false"))
    TSubclassOf<UMythicItemValue> ItemValueClass;

    /** Lets the Blueprint own loading, empty, ready, and error visuals without owning readiness control flow. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Item Details|Affixes",
              meta = (DisplayName = "On Affix Section State Changed"))
    void OnAffixSectionStateChanged(EMythicAffixSectionState NewState, const FText &Message);

    /** Lets Blueprint styling react to the typed comparison context without owning comparison or target state. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Item Details|Comparison",
              meta = (DisplayName = "On Comparison Context Updated"))
    void OnComparisonContextUpdated(
        const FMythicItemDetailsComparisonContext &ComparisonContext);

private:
    void BindItemizationRegistry(UMythicItemizationDataRegistrySubsystem *Registry);
    void UnbindItemizationRegistry();
    void HandleSemanticDataChanged(uint64 SemanticRevision);
    void RefreshReadingPreferences();
    void OnViewportResized(class FViewport *Viewport, uint32);
    float MeasureColumn() const;
    void BeginSemanticReadyPresentation();
    void RebuildItemStatSections(
        UMythicItemInstance *CandidateItem,
        UMythicItemInstance *BaselineItem,
        UMythicItemizationDataRegistrySubsystem *Registry,
        uint32 RequestSerial,
        uint64 SemanticRevision);
    bool IsPresentationRequestCurrent(
        const UMythicItemInstance *CandidateItem,
        const UMythicItemInstance *BaselineItem,
        uint32 RequestSerial) const;
    FMythicItemDetailsComparisonContext MakeCurrentComparisonContext() const;
    void UpdateComparisonContextPresentation();
    void SetAffixSectionState(EMythicAffixSectionState NewState, const FText &Message = FText::GetEmpty());
    UMythicItemValue *AcquireAffixRow(int32 PoolIndex);
    void ClearAffixPanels();
    void AlignSharedValues(TConstArrayView<FMythicItemFact> Facts);
    struct FSharedValue {
        int32 Index = INDEX_NONE;
        float Shift = 0.f;
        float HeaderDifference = 0.f;
        bool bPending = false;
    };
    mutable FSharedValue FirstPair;
    void AlignAfterWrap(uint32 Serial) const;
    void CancelPendingAffixRefresh();

    UPROPERTY(Transient)
    TWeakObjectPtr<UMythicItemInstance> RequestedCandidateItem;

    UPROPERTY(Transient)
    TWeakObjectPtr<UMythicItemInstance> RequestedBaselineItem;
    TWeakObjectPtr<UMythicItemInstance> RequestedHost;

    FGuid RequestedCandidateGuid;
    FGuid RequestedBaselineGuid;
    FText RequestedTargetLabel;
    int32 RequestedTargetSlotIndex = INDEX_NONE;
    bool bRequestedComparisonActive = false;
    bool bRequestedTargetEmpty = true;
    bool bRequestedCanCycleTarget = false;

    TOptional<FText> InspectionSource;
    int32 InspectionPrice = 0;
    FText InspectionStock;
    float ReadingWidth = 0.f;

    /** High-water affix-row pool; rows are detached, cleared, and reused rather than destroyed per selection. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicItemValue>> AffixRowPool;

    int32 ActiveAffixRowCount = 0;

    /** Registry observed while an item is open, so editor publications cannot leave projected rows stale. */
    TWeakObjectPtr<UMythicItemizationDataRegistrySubsystem> BoundItemizationRegistry;

    FDelegateHandle SemanticDataChangedHandle;

    /** Consumer-side cancellation token for the registry's coalesced, one-shot readiness callbacks. */
    uint32 AffixRefreshSerial = 0;
};
