// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonActivatableWidget.h"
#include "CommonUserWidget.h"
#include "FieldNotificationId.h"
#include "UI/ViewModels/MythicStatDisplay.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicStatSheetWidget.generated.h"

class UMythicStatSheetViewModel;
class UCommonTextBlock;
class UImage;
class UPanelWidget;

/** The same columns carry a stat and the effects it grants. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicStatReading : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const FMythicStatLine &Line, bool bReserveBonus);
    void PresentContribution(const FMythicStatContributionLine &Effect, bool bReserveBonus);

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Branch;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Caption;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Amount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Change;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Gauge;

    /** Face and size of a leading attribute such as Strength. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading") FSlateFontInfo PrimaryFace;

    /** Face and size of an ordinary stat label. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading") FSlateFontInfo LabelFace;

    /** Face and size of a total beside its label. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading") FSlateFontInfo AmountFace;

    /** Face and size for the smaller figures granted by an attribute. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading") FSlateFontInfo EffectFace;

    /** Space for a labelled capacity change, shared by all current / maximum rows. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading", meta = (ClampMin = "0"))
    float CapacityChangeWidth = 96.f;

    void SetColumns(const FText &Bonus, bool bReserveBonus, bool bCapacity = false);
    void SetGauge(float Fraction);
};

/** Reusable reading for one entry in the authored summary library. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicPrimaryMeasure : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const FMythicStatSummaryLine &Line);
    void SetAutoWrapText(bool bWrap);

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonTextBlock> Caption;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonTextBlock> Amount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicIllustration> Mark;
};

UCLASS()
class MYTHIC_API UMythicStatSheetWidget : public UCommonActivatableWidget {
    GENERATED_BODY()

public:
    /** Returns the live view model that owns the stat sheet's data and Ability System bindings. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Stats")
    UMythicStatSheetViewModel *GetStatSheetViewModel() const { return ViewModel; }

    void PresentSummary(UPanelWidget &Host);
    void OpenBreakdown();
    void CloseBreakdown() { bReading = false; }
    bool IsReading() const { return bReading; }
    bool ScrollBy(float Amount);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    UPROPERTY(Transient)
    FUserWidgetPool SheetPool{*this};
    virtual FReply NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void SetVisibility(ESlateVisibility InVisibility) override;

    /** Authored columns keep each stat group together. */
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> StatList;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> OtherStats;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UScrollBox> StatScroll;

    /** Emblems shown beside each group heading on the full character sheet. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Stats")
    TMap<FGameplayTag, FSlateBrush> CategoryMarks;

    /** The headline card rail, above the list. Absent from the Blueprint means no cards, never an error. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> SummaryCards;

    /** The widget used for each authored primary statistic in the upper part of the pack. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Stats")
    TSubclassOf<UMythicPrimaryMeasure> MeasureClass;

    /** Layout for totals, resource gauges and the effects below each primary stat. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Stats")
    TSubclassOf<UMythicStatReading> ReadingClass;

    /** Minimum room on the detail side in UI units for two columns. Raise to stack groups sooner. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Stats", meta = (ClampMin = "1"))
    float SplitWidth = 752.f;

    /** Heading and emblem used for every group on the open sheet. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Stats")
    TSubclassOf<class UMythicSectionHeader> SectionHeaderClass;

private:
    void BindIfVisible();
    void Unbind();
    void HandleFieldChanged(UObject *Object, UE::FieldNotification::FFieldId FieldId);
    void ScheduleRebuild();
    void OnViewportResized(class FViewport *Viewport, uint32);
    void RefreshColumns();
    bool CanSplit() const;
    UWidget *FirstReadingInView() const;
    void Rebuild();

    UMythicStatReading *GetOrCreateRow(int32 Index);
    class UMythicSectionHeader *GetOrCreateHeader(int32 Index);

    /** Re-parents pooled widgets only when the section shape changed - child order is the costliest invalidation. */
    void ReorderIfShapeChanged(const TArray<int32> &NewShape);
    void EnsureSummaryCards(int32 Count);
    void ApplySummaries();

    UPROPERTY()
    TObjectPtr<UMythicStatSheetViewModel> ViewModel;

    UPROPERTY()
    TArray<TObjectPtr<UMythicStatReading>> RowPool;

    UPROPERTY()
    TArray<TObjectPtr<class UMythicSectionHeader>> HeaderPool;

    UPROPERTY()
    TArray<TObjectPtr<UMythicPrimaryMeasure>> CardPool;

    /** Number of visible readings in each group, including contributions. */
    TArray<int32> Shape;
    bool bReading = false;
    bool bSplit = false;
    bool bBound = false;

    bool bRebuildScheduled = false;
};
