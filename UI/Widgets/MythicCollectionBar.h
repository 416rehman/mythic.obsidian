// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/MythicActivatableWidget.h"
#include "GameplayTagContainer.h"
#include "MythicCollectionBar.generated.h"

class UCommonActionWidget;
class UCommonButtonBase;
class UMythicTextEntry;
class UInputAction;
class UListView;
class UInventoryTabVM;
class UTexture2D;
class UTextBlock;

/** A choice can belong to several groups. */
USTRUCT(BlueprintType)
struct FMythicCollectionGroup {
    GENERATED_BODY()

    /** Short, localised name on the group selector. Empty groups stay out of the rotation. */
    UPROPERTY(EditAnywhere)
    FText Name;

    /** Painted mark for this group on the same tabs as the bag. */
    UPROPERTY(EditAnywhere)
    TObjectPtr<UTexture2D> Icon;

    /** Item types, processes or classifications to include, with their descendants. */
    UPROPERTY(EditAnywhere)
    FGameplayTagContainer Includes;
};

/** The owner keeps the original model. Filtering never copies an offer or changes its address. */
struct MYTHIC_API FMythicCollectionChoice {
    TWeakObjectPtr<UObject> Item;
    FString Search;
    FGameplayTagContainer Tags;

    FMythicCollectionChoice(UObject *Source, const FText &Name);
    void Include(const FText &Text);
};

struct MYTHIC_API FMythicCollectionFilter {
    TArray<FString> Words;
    int32 Group = INDEX_NONE;

    void SetQuery(const FString &Query);
    bool InGroup(const FMythicCollectionChoice &Choice, TConstArrayView<FMythicCollectionGroup> Groups) const;
    bool MatchesText(const FString &Text) const;
    bool IsActive() const;
    bool CanHideShelfControls(int32 Count, int32 Columns, bool bGroups, bool bEditing) const;
    static int32 PageEdge(int32 First, int32 Count, int32 PageSize, int32 Direction);
    static int32 PageTarget(int32 Selected, int32 Count, int32 PageSize, int32 Direction);
};

struct MYTHIC_API FMythicCollectionPage {
    int32 First = 0;
    int32 Last = 0;
    int32 Matches = 0;
    int32 Total = 0;

    FMythicCollectionPage(int32 Offset, int32 Capacity, int32 Found, int32 Available);
    bool operator==(const FMythicCollectionPage &) const = default;
    FText Caption() const;
    bool HasIndex(int32 Index) const;
};

/** Shared controls above the shop, bench and both loadout collections. The list owns its selection. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicCollectionBar : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** A page with its own Clear command can take focus on an empty search. */
    void Connect(UListView &List, UCommonButtonBase *PageClear = nullptr, bool bShop = false);
    bool IsShortShelf() const { return bShortShelf; }
    void Present(TArray<FMythicCollectionChoice> Choices);
    void BindOrder(UWidget &Controls, UCommonActionWidget &Previous, UCommonActionWidget &Next, TDelegate<void(int32)> Step);
    void Reset();
    bool IsFiltered() const { return Filter.IsActive(); }
    FText ClearCaption() const;
    bool HandleBack();
    bool HandleAccept();
    bool PreviewShortcut(const FKeyEvent &Event);
    bool HasControlsFocus() const;
    bool PresentControlAction(FUIActionBindingHandle Accept) const;
    UWidget *FocusedControl(const FWidgetPath *GettingFocus = nullptr) const;
    UWidget *EmptyTarget() const;
    bool IsSearching() const;
    FText SearchText() const;
    void RestoreSearch(const FText &Query);
    UObject *PreviousChoice() const;
    void Reveal(UObject *Item);
    static bool IsInView(const UListView &List, UObject *Item);
    void UpdatePageHints();
    bool SelectionOffPage() const;
    const TArray<UObject *> &Matches() const { return Results; }
    /** Replaces flat text search for results with several independent entries. Called even for an empty query. */
    TDelegate<bool(UObject *, TConstArrayView<FString>)> MatchEntry;
    FSimpleDelegate OnFilterChanged;
    FSimpleDelegate OnControlsFocusChanged;
    TDelegate<UListView *()> PageSource;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnRemovedFromFocusPath(const FFocusEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicTextEntry> SearchField;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UHorizontalBox> HeadingRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> CategoryLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PageTotals;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TabRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USizeBox> TabRoom;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PreviousGlyphDock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NextGlyphDock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> GroupTabs;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> BeforeGroup;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> AfterGroup;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> SearchGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ClearSize;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> ClearButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> TabPreview;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> GroupName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ResetLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ClearLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ResultCount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextGlyph;

    /** Give the category name and count a row above the tabs on narrow shelves. Leave off to keep more room for results. */
    UPROPERTY(EditAnywhere, Category = "Collection")
    bool bSeparateHeading = false;

    /** Ordered groups for this collection. A player always starts with all choices. */
    UPROPERTY(EditAnywhere, Category = "Collection", meta = (TitleProperty = "Name"))
    TArray<FMythicCollectionGroup> Groups;

    /** Mark for the tab that shows all groups together. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection")
    TObjectPtr<UTexture2D> AllIcon;

    /** Step between groups, with the current device's keys on either end of the tabs. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection|Input")
    TObjectPtr<UInputAction> PreviousGroup;

    /** Step to the next populated tab, wrapping back to all choices. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection|Input")
    TObjectPtr<UInputAction> NextGroup;

    /** Reach the search field from a distant row without clearing the selection. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection|Input")
    TObjectPtr<UInputAction> FindChoice;

    /** Go back one page using the current number of visible choices. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection|Input")
    TObjectPtr<UInputAction> PreviousPage;

    /** Advance by the visible page size of the grid or the current work strip. */
    UPROPERTY(EditDefaultsOnly, Category = "Collection|Input")
    TObjectPtr<UInputAction> NextPage;

private:
    UFUNCTION() void QueryChanged(const FText &Value);
    UFUNCTION() void QueryCommitted(const FText &Value, ETextCommit::Type Commit);
    void SelectGroup(UObject *Tab);
    void StepGroup(int32 Direction);
    void FocusSearch();
    bool IsBrowsing() const;
    bool HasGroupTabs() const { return Rotation.Num() > 1; }
    void UpdateTabs();
    void SyncGroupTabs();
    bool CanStep() const {
        return HasGroupTabs() || (Source.Num() > 1 && OrderControls.IsValid() && OrderControls->IsVisible() && OrderStep.IsBound());
    }
    void FitResults();
    void ShowCount(int32 Offset, int32 Capacity);
    void ClearSearch();
    void ReturnToChoices();
    void SubmitSearch();
    void SetUpNavigation();
    void Update(bool bNotify, bool bContinuingQuery = false);
    void Page(int32 Direction);

    void ControlsChanged();
    void LightControls();
    FUIActionBindingHandle Listen(const UInputAction *Action, UCommonActionWidget &Glyph, FSimpleDelegate Callback);
    UPROPERTY(Transient) TArray<TObjectPtr<UInventoryTabVM>> Tabs;
    FUIActionBindingHandle BackGroup;
    FUIActionBindingHandle ForwardGroup;
    TWeakObjectPtr<UWidget> OrderControls;
    TDelegate<void(int32)> OrderStep;
    TWeakObjectPtr<UListView> Grid;
    TWeakObjectPtr<UCommonButtonBase> ClearOnPage;
    TMap<int32, TWeakObjectPtr<UObject>> ChoiceByGroup;
    TWeakObjectPtr<UObject> LastMatch;
    TWeakObjectPtr<UObject> PendingReveal;
    bool bPointingAtClear = false;
    bool bSubmitting = false;
    TArray<FMythicCollectionChoice> Source;
    TArray<int32> Rotation;
    float GroupSpan = 0.f;
    TArray<UObject *> Results;
    FMythicCollectionFilter Filter;
    bool bUpdating = false;
    TOptional<FMythicCollectionPage> DisplayedPage;
    float CountScale = 0.f;
    bool bShowingPages = false;
    bool bShopShelf = false;
    bool bShortShelf = false;
};
