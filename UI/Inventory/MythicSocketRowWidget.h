// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h"
#include "GameplayTagContainer.h"
#include "Styling/SlateBrush.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicSocketRowWidget.generated.h"

struct FMythicInventorySourceLocator;
class UMythicBoundActionButton;
class UMythicItemInstance;
class UMythicRuneSocketWidget;
class UGridPanel;
class UCommonTextBlock;

/** A single illustration per family. Matching also covers grades below the parent tag. */
USTRUCT(BlueprintType)
struct FMythicGemMark {
    GENERATED_BODY()

    /** Gem gameplay tag whose authored mark and colour this row presents. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Sockets", meta = (Categories = "Itemization.Gem"))
    FGameplayTag GemType;

    /** Gem illustration, including its UV region in a shared sheet. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Sockets")
    FSlateBrush Portrait;

    /** Player-facing tint applied to this gem type's socket mark. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Sockets")
    FLinearColor Colour = FLinearColor::White;
};

/** Pooled wells for a pair of items. Only the player's selected item accepts changes. */
UCLASS(Blueprintable)
class MYTHIC_API UMythicSocketRowWidget : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(UMythicItemInstance *Item, bool bCanEdit);
    const FSlateBrush *BonusMark(int32 Index) const;
    UWidget *FirstAction() const;
    UMythicRuneSocketWidget *FocusedWell() const;
    void StartSelection();
    UMythicBoundActionButton *GetSocketButton() const { return SocketButton; }
    void ConfirmFocused();
    void Indicate(int32 Index, UMythicItemInstance *Filter = nullptr);
    void RestoreSocketFocus(int32 Index);
    DECLARE_DELEGATE_TwoParams(FSelectWell, int32, const FMythicInventorySourceLocator *);
    FSelectWell OnChoose;
    DECLARE_DELEGATE_OneParam(FRecoverWell, int32);
    FRecoverWell OnRecover;
    FSimpleDelegate OnLastSocketFilled;

protected:
    virtual void NativeDestruct() override;
    virtual bool NativeOnDragOver(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual void NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) override;
    virtual bool NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) override;

    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    UPROPERTY(Transient)
    FUserWidgetPool SettingPool{*this};

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UGridPanel> GemPositions;

    /** Break long runs into an additional row without reducing the controller hit area. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Sockets", meta = (ClampMin = "1"))
    int32 WellsPerRow = 4;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicBoundActionButton> SocketButton;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> FittingName;

    /** A focusable setting with separate art for the empty bezel, stone and focus. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Sockets")
    TSubclassOf<UMythicRuneSocketWidget> WellClass;

    /** A colour-locked empty well shows the mark it wants, ghosted, so the restriction reads before the click. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Sockets", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RestrictedMarkOpacity = 0.35f;

    /** Data-driven colour-to-mark presentation map used by filled and restricted socket wells. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Sockets")
    TArray<FMythicGemMark> GemMarks;

private:
    int32 FindDropTarget(const FDragDropEvent &Event) const;
    void ClearDropTarget();
    UFUNCTION()
    void ChooseWell(int32 Index);

    UFUNCTION()
    void FocusWell(int32 Index, bool bOn);

    void ShowFitting(int32 Index);

    const FMythicGemMark *FindMark(const FGameplayTag &GemType) const;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicRuneSocketWidget>> Wells;

    int32 Target = INDEX_NONE;
    int32 HoveredWell = INDEX_NONE;
    int32 RecoveryIndex = INDEX_NONE;
    TWeakObjectPtr<UMythicItemInstance> StoneFilter;
    TWeakObjectPtr<UMythicItemInstance> HostItem;

    bool bInteractive = false;
};
