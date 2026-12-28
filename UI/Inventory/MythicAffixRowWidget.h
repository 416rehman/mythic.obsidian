// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CommonUserWidget.h"
#include "MythicAffixRowWidget.generated.h"

class UImage;
class UMythicIllustration;
class UCommonTextBlock;
class UMythicItemInstance;
struct FMythicItemFact;

/** A pinned identity is shared by the single-item view and each side of a comparison. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicItemIdentity : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const UMythicItemInstance *Item, const FText &Location, bool bAlignPair = false);

    void FitText(float Width);

    /** Shared by actual items and the unrolled product named in a recipe. */
    static FText Category(const class UItemDefinition &Definition);
    static FLinearColor TitleInk(const UItemDefinition &Definition);

    /** The slot may be marked or unmarked while the player is still inspecting this card. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Inventory")
    void SetJunkMark(bool bMarked);

protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> Portrait;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> LocationLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ItemTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Tier;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ItemLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> RarityWash;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> JunkMark;

private:
    TWeakObjectPtr<const UMythicItemInstance> Painted;
};

/** One reading of a fact. A measure, a named attribute and an effect have distinct designer layouts. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicItemValue : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const FMythicItemFact &Fact, bool bEquipped, bool bCompare, const FSlateBrush *GemArt, bool bStackRanges);
    bool NeedsOwnLine(float AvailableWidth) const;
    void SeparateLabel();

protected:
    virtual void NativeOnInitialized() override;
    FSlateColor RollInk;
    FSlateColor MeasureInk;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ForEquipment;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> UnderRoll;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> MeasureLine;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Property;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Measure;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> StoneGlyph;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Unit;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MeasureChange;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> CompactLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> FactName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Attribute;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Roll;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> RollRange;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> InlineChange;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Change;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Narrative;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class URichTextBlock> PowerWords;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Modifier;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Perfect;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> RollDirection;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> MeasureDirection;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Strike;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PowerField;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PowerName;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UCommonTextBlock> PowerSource;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> MarkSize;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> PowerMark;

    /** Painting used when a triggered effect has no illustration of its own. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Item Details")
    FSlateBrush DefaultPowerMark;
};

/** Condition, quantity and value belong to the foot of the item. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicItemCondition : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const UMythicItemInstance *Item, TOptional<int32> Quote);

protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Wear;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Remaining;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UProgressBar> Integrity;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGoldAmount> Value;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Stack;
};
