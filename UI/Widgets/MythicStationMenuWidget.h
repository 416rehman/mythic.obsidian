#pragma once

#include "CoreMinimal.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "UI/Widgets/MythicTransferMenuWidget.h"
#include "MythicStationMenuWidget.generated.h"

class UConversionRecipe;
class UDynamicEntryBox;
class UImage;
class UMythicBarWidget;
class UMythicItemInstance;
class UMythicStationInventory;
class UTexture2D;
struct FMythicCraftingJob;

/** What one row of a crafting window shows. */
USTRUCT()
struct FMythicStationRow {
    GENERATED_BODY()

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> Icon;

    FText Name;
    FLinearColor NameColor = FLinearColor::White;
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
    /** What keeps the player from making it, besides materials. */
    FText Lock;

    /** Set for finished goods. */
    UPROPERTY(Transient)
    TObjectPtr<UItemSlotVM> Stack;

    /** Set for an order. */
    int32 Order = 0;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStationRowWidget : public UUserWidget, public IUserObjectListEntry {
    GENERATED_BODY()

public:
    void Show(const FMythicStationRow &Row);

protected:
    virtual void NativeOnListItemObjectSet(UObject *ListItemObject) override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UImage> Img_Icon;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Name;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Detail;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UMythicBarWidget> Bar_Progress;
};

/** Makes things at a crafting station: what can be made, what it takes, the player's orders and their finished goods. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStationMenuWidget : public UMythicTransferMenuWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void Refresh() override;
    virtual void ShowDetails() override;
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

    /** The recipe the player looked at last. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_RecipeName;

    /** What one piece of it is and how long that takes. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_RecipeFacts;

    /** What one piece takes. These rows are only read, so no key can land on them. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UDynamicEntryBox> IngredientBox;

    /** Why the player cannot make it now. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Lacking;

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
    const UMythicStationInventory &GetStation() const;
    const UMythicStationLine *GetSelectedLine() const;

    /** Lists what the station offers, with what the player can make now first. */
    void ListRecipes();
    void CountPieces(UMythicStationLine &Line, TConstArrayView<UMythicItemInstance *> Pack) const;
    void ListOrders();
    void ListTray();
    void ShowOrder(UMythicStationLine &Line, const FMythicCraftingJob &Job, bool bFirst) const;
    void ShowProgress();
    bool HasRoomFor(const UMythicStationLine &Line) const;
    void HandleItemClicked(UObject *Item);

    /** Where the player goes from a recipe: the orders, or the finished goods when nothing is being made. */
    UFUNCTION()
    UWidget *FindListBesideRecipes(EUINavigation Direction);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Recipes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Orders;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicStationLine>> Tray;

    /** The recipe whose details show. It stays while the player is in another list. */
    UPROPERTY(Transient)
    TObjectPtr<const UMythicStationLine> Shown;

    /** Runs only while a piece is being worked on. */
    FTimerHandle ProgressTimer;
};
