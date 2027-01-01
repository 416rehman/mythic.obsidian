#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicTransferMenuWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicStationMenuWidget.generated.h"

class UConversionRecipe;
class UDynamicEntryBox;
class UImage;
class UMythicBarWidget;
class UMythicIllustration;
class UMythicItemInstance;
class UMythicStationInventory;
class UTexture2D;
struct FMythicCraftingJob;

/** What one row of a crafting window shows. */
USTRUCT()
struct FMythicStationRow {
    GENERATED_BODY()

    UPROPERTY(Transient)
    TSoftObjectPtr<UTexture2D> Icon;
    FSoftObjectPath Portrait;

    int32 Slot = 0;
    int32 Tier = 0;
    FText Place;
    FText Batch;
    bool bLoneOrder = false;
    bool bAvailable = true;

    FText Name;
    FLinearColor NameColor = FLinearColor::White;
    /** Why the recipe cannot be made, besides ingredients or available space. */
    FText LockReason;
    FText Detail;
    FLinearColor DetailColor = FLinearColor::White;
    /** Share of the work done, or negative for a row without a bar. */
    float Progress = -1.f;
};

/** A row the player can select, and what it stands for. */
UCLASS()
class MYTHIC_API UMythicStationLine final : public UObject {
    GENERATED_BODY()

public:
    UPROPERTY(Transient)
    FMythicStationRow Row;

    /** Set for something that can be made. */
    UPROPERTY(Transient)
    TObjectPtr<const UConversionRecipe> Recipe;
    /** Pieces the player's materials cover. Zero as well when the player may not make it. */
    int32 Affordable = 0;

    /** Set for finished goods. */
    UPROPERTY(Transient)
    TObjectPtr<UItemSlotVM> Stack;

    /** Set for an order. */
    int32 Order = 0;
    /** Projected completion in world seconds, unavailable while the output tray is blocked. */
    double Due = -1.;
    int32 LastSecond = INDEX_NONE;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStationRowWidget : public UMythicListEntry {
    GENERATED_BODY()

public:
    void Show(const FMythicStationRow &Row);
    void ShowProgress(float Progress);
    void UseTilePortrait();

protected:
    virtual void NativeOnListItemObjectSet(UObject *ListItemObject) override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UMythicIllustration> Img_Icon;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Box_Icon;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UImage> Pocket;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UPanelWidget> TierMarks;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> Txt_Position;

    /** Opacity from 0 to 1 for the product painting when ingredients are missing. A higher value keeps it brighter. */
    UPROPERTY(EditDefaultsOnly, Category = "Crafting", meta = (ClampMin = "0", ClampMax = "1"))
    float UnavailableOpacity = .6f;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> LockMark;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> Txt_Name;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Detail;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicBarWidget> Bar_Progress;
};

/** One guaranteed effect of an unrolled product, using the same symbol as the finished item. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicProductBenefit : public UUserWidget {
    GENERATED_BODY()

public:
    void Present(const FText &Reading, FGameplayTag Stat);
    void Fit(float Width);

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> SignBox;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> Sign;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class URichTextBlock> Description;

    /** A tool's work per swing has no stat tag. Use its hammer instead of an unrelated stat. */
    UPROPERTY(EditDefaultsOnly, Category = "Crafting") FSlateBrush ToolMark;
};

/** Makes things at a crafting station: what can be made, what it takes, the player's orders and their finished goods. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStationMenuWidget : public UMythicTransferMenuWidget {
    GENERATED_BODY()

protected:
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void Refresh() override;
    virtual void ShowDetails() override;
    virtual UWidget *VisitPockets(EUINavigation Direction) override;
    virtual UListView *PackNeighbour() const override { return RecipeList; }
    virtual FText GetAcceptLabel() const override;
    virtual FText GetInteractLabel() const override;
    virtual bool CanAccept() const override;
    virtual bool CanInteract() const override;
    virtual void Accept() override;
    virtual void Interact() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_StationName;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> RecipeList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_RecipesEmpty;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> Pane_Orders;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> Pane_Tray;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> Pane_Recipe;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_RecipeName;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_RecipeFacts;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonTextBlock> Txt_ProductType;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UWrapBox> ProductTraits;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicRowWindow> ForecastWindow;

    /** One wrap unit per guaranteed benefit. Its styles distinguish a fixed value from a possible range. */
    UPROPERTY(EditDefaultsOnly, Category = "Crafting|Product")
    TSubclassOf<UMythicProductBenefit> BenefitClass;

    void FitForecast();

    /** What one piece takes. These rows are only read, so no key can land on them. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UDynamicEntryBox> IngredientBox;

    /** Why the player cannot make it now. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Lacking;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicRowWindow> OrderWindow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicStationRowWidget> InlineWork;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicStationRowWidget> ActiveWork;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Txt_OrdersHeader;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicStationRowWidget> Reading;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> OrderList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_OrdersEmpty;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UListView> TrayList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_TrayEmpty;

    /** Seconds between two redraws of the bar on the piece being made. Lower is smoother and costs a little more interface time. It never changes how long work takes. */
    UPROPERTY(EditDefaultsOnly, Category = "Crafting", meta = (ClampMin = "0.02", ClampMax = "1", ForceUnits = "s"))
    float ProgressInterval = 0.1f;

private:
    UPROPERTY(Transient) FUserWidgetPool ForecastPool{*this};

    const UMythicStationInventory &GetStation() const;
    friend struct FMythicCollectionStudy;
    UMythicStationLine *GetSelectedLine() const;

    /** Lists what the station offers, with what the player can make now first. */
    void ListRecipes();
    void BrowseRecipes();
    void CountPieces(UMythicStationLine &Line, TConstArrayView<UMythicItemInstance *> Pack) const;
    void ListOrders();
    UMythicStationRowWidget &WorkReading() const;
    void DescribeOutcome(const UConversionRecipe &Recipe);
    void ListTray();
    void ReadOrder(UMythicStationLine &Line, const FMythicCraftingJob &Job, UMythicStationRowWidget &View, double Now);
    void ShowProgress();
    bool HasRoomFor(const UMythicStationLine &Line) const;
    void HandleItemClicked(UObject *Item);

    static UWidget *ResumeLine(UListView &List, UMythicStationLine *Line);

    UFUNCTION()
    UWidget *VisitWork(EUINavigation Direction);

    UFUNCTION()
    UWidget *VisitTray(EUINavigation Direction);

    UFUNCTION()
    UWidget *ReturnToRecipe(EUINavigation Direction);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Recipes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Orders;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Tray;

    /** The recipe whose details show. It stays while the player is in another list. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicStationLine> Shown;

    /** The line moves with its order when earlier jobs finish. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicStationLine> LastOrder;

    UPROPERTY(Transient)
    TObjectPtr<UMythicStationLine> LastStack;

    /** Runs only while a piece is being worked on. */
    FTimerHandle ProgressTimer;
};
