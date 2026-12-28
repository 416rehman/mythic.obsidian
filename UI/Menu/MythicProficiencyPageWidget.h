// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "MVVMViewModelBase.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "UI/MythicActivatableWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicProficiencyPageWidget.generated.h"

class UCommonTextBlock;
class UCommonTextStyle;
class UImage;
class UMythicBarWidget;
class UMythicStatComponent;
class UDynamicEntryBox;

USTRUCT()
struct FMythicProficiencyFamily {
    GENERATED_BODY()

    /** Heading above the first available track in this group. */
    UPROPERTY(EditDefaultsOnly, Category = "Family")
    FText Label;

    /** These trade tags set the order of rows under this heading. */
    UPROPERTY(EditDefaultsOnly, Category = "Family", meta = (Categories = "Proficiency"))
    TArray<FGameplayTag> Tracks;
};

UCLASS(BlueprintType)
class MYTHIC_API UMythicProficiencyVM : public UMVVMViewModelBase {
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintReadOnly, FieldNotify, Category = "Proficiency")
    FProficiencySummary Progress;

    FText Heading;
    int32 RosterIndex = INDEX_NONE;
    void Refresh(const UProficiencyComponent &Owner);
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicProficiencyEntry : public UMythicListEntry {
    GENERATED_BODY()

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    virtual void NativeOnItemSelectionChanged(bool bSelected) override;
    virtual void NativeOnEntryReleased() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> GroupName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> TrackName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Rank;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Tool;

    /** Typeface for the selected trade. Keep its baseline aligned with neighbouring names. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TSubclassOf<UCommonTextStyle> SelectedFace;
    /** Text style for the unselected trades in the left column. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TSubclassOf<UCommonTextStyle> NormalFace;

private:
    void UpdateRank(UObject *Source, UE::FieldNotification::FFieldId Field);
    void Highlight(bool bSelected);
    TWeakObjectPtr<UMythicProficiencyVM> Model;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicMilestoneLine : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Present(const FProficiencyMilestonePreview &Preview, int32 Current, int32 Next);

protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Reached;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Ahead;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Threshold;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MilestoneName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Benefits;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicProficiencyPageWidget : public UMythicReadingPage {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Trades;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Empty;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Emblem;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Trade;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Description;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> CurrentLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Experience;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBarWidget> ProgressBar;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NextGain;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NextLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Gain;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UDynamicEntryBox> MilestoneRows;

    /** Groups in display order. A new track outside the groups remains available at the end. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TArray<FMythicProficiencyFamily> Families;

private:
    void ReadRoster();
    void SelectTrade(UObject *Object);
    void OpenTrade();
    void ShowProgress(const FProficiencySummary &Progress);
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);
    TWeakObjectPtr<UProficiencyComponent> Progression;
    TWeakObjectPtr<UMythicStatComponent> Stats;
    TMap<FMythicStat, TWeakObjectPtr<UMythicProficiencyVM>> ByExperience;
    FGameplayTag SelectedTrade;
    FGameplayTag DisplayedTrade;
};
