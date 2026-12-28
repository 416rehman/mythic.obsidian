// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/MythicActivatableWidget.h"
#include "GameplayTagContainer.h"
#include "MythicCollectionBar.generated.h"

class UCommonActionWidget;
class UCommonButtonBase;
class UEditableText;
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
    bool bAvailable = false;

    FMythicCollectionChoice(UObject *Source, const FText &Name, bool bReady);
    void Include(const FText &Text);
};

struct MYTHIC_API FMythicCollectionFilter {
    TArray<FString> Words;
    int32 Group = INDEX_NONE;
    bool bAvailableOnly = false;

    void SetQuery(const FString &Query);
    bool Accepts(const FMythicCollectionChoice &Choice, TConstArrayView<FMythicCollectionGroup> Groups) const;
    bool IsActive() const;
    bool OffersAvailability(TConstArrayView<FMythicCollectionChoice> Choices) const;
    static int32 PageTarget(int32 Selected, int32 Count, int32 PageSize, int32 Direction);
};

/** Shared controls above the shop, bench and both loadout collections. The list owns its selection. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicCollectionBar : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    void Connect(UListView &List);
    void Present(TArray<FMythicCollectionChoice> Choices);
    void Reset();
    bool IsFiltered() const { return Filter.IsActive(); }
    bool HandleBack();
    bool HandleAccept();
    bool PreviewShortcut(const FKeyEvent &Event);
    bool HasControlsFocus() const;
    bool PresentControlAction(FUIActionBindingHandle Accept) const;
    UWidget *FocusedControl() const;
    UWidget *EmptyTarget() const;
    bool IsSearching() const;
    UObject *PreviousChoice() const;
    void Reveal(UObject *Item);
    static bool IsInView(const UListView &List, UObject *Item);
    void UpdatePageHints();
    const TArray<UObject *> &Matches() const { return Results; }
    FSimpleDelegate OnFilterChanged;
    FSimpleDelegate OnControlsFocusChanged;
    TDelegate<UListView *()> PageSource;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &Event) override;
    virtual void NativeOnRemovedFromFocusPath(const FFocusEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UEditableText> Search;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TabRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USizeBox> TabRoom;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> SearchHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PreviousGlyphDock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NextGlyphDock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> GroupTabs;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> BeforeGroup;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> AfterGroup;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> SearchGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> AvailableMount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> AvailableButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> ClearButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> GroupName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ResetLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ReadyMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> AvailableLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ClearLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> AvailableLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> ResultCount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextGlyph;

    /** Ordered groups for this collection. A player always starts with all choices. */
    UPROPERTY(EditAnywhere, Category = "Collection", meta = (TitleProperty = "Name"))
    TArray<FMythicCollectionGroup> Groups;

    /** The subset players can use now, such as learned abilities or affordable goods. */
    UPROPERTY(EditAnywhere, Category = "Collection")
    FText AvailableText;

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
    void UpdateTabs();
    void FitResults();
    void ToggleAvailable();
    void ClearFilters();
    void ReturnToChoices();
    void SubmitSearch();
    void SetUpNavigation();
    void Update(bool bNotify, bool bContinuingQuery = false);
    void Page(int32 Direction);

    void ControlsChanged();
    void LightControls();
    void Listen(const UInputAction *Action, UCommonActionWidget &Glyph, FSimpleDelegate Callback);
    UPROPERTY(Transient) TArray<TObjectPtr<UInventoryTabVM>> Tabs;
    TArray<FUIActionBindingHandle> Bindings;
    TWeakObjectPtr<UListView> Grid;
    TWeakObjectPtr<UObject> LastMatch;
    TWeakObjectPtr<UObject> PendingReveal;
    TWeakObjectPtr<UCommonButtonBase> Pointed;
    bool bSubmitting = false;
    TArray<FMythicCollectionChoice> Source;
    TArray<int32> Rotation;
    TArray<UObject *> Results;
    FMythicCollectionFilter Filter;
    bool bUpdating = false;
    bool bShowingPages = false;
    bool bShowingAvailability = false;
};
