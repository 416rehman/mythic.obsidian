// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CommonUserWidget.h"
#include "UI/MythicSignalPalette.h"
#include "MythicSignalSample.generated.h"

class UCommonTextBlock;
class UImage;
class UItemDefinition;
class UMythicIllustration;
class UPanelWidget;
class UUniformGridPanel;
struct FUserWidgetPool;

/** A non-interactive mark shared by pickup receipts and the colour preview. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicSignalSample : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void ShowPickup(const UItemDefinition &Item);
    static void Present(FUserWidgetPool &Pool, UUniformGridPanel &Grid, TSubclassOf<UMythicSignalSample> Type,
                        int32 Choice, bool bIncludeGrades);

private:
    friend class FMythicPalettePreviewTest;
    void ShowSignal(EMythicSignalRole Role, const FMythicSignalPalette *Preview);
    void ShowRank(int32 Tier, const FMythicSignalPalette *Preview, const UItemDefinition *Pickup = nullptr);

    /** Item with a kit portrait to show at every grade. Receipts always use the actual pickup. */
    UPROPERTY(EditDefaultsOnly, Category = "Signals")
    TSoftObjectPtr<UItemDefinition> GradeExample;

    /** Artwork for each signal in the colour preview. Use the same silhouettes players will see in combat. */
    UPROPERTY(EditDefaultsOnly, Category = "Signals")
    TMap<EMythicSignalRole, FSlateBrush> Symbols;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Caption;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> Mark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Pocket;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> TierMarks;
};
