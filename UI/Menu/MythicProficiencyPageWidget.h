// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Blueprint/UserWidgetPool.h"
#include "CommonButtonBase.h"
#include "MVVMViewModelBase.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "UI/MythicActivatableWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicProficiencyPageWidget.generated.h"

class UCanvasPanel;
class UCommonTextBlock;
class UCommonTextStyle;
class UImage;
class UMythicBarWidget;
class UMythicClothImage;
class UMythicStatComponent;
class USizeBox;
struct FStreamableHandle;

/** Pick a small movement already suggested by the drawing. */
UENUM()
enum class EMythicPenDetail : uint8 {
    None, Birds, Smoke, Water, Leaves, Sparks
};

USTRUCT()
struct FMythicLandmark {
    GENERATED_BODY()

    /** Left, top, width and height on the sheet of illustrations, in fractions from zero to one. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing")
    FVector4 Region = FVector4(0, 0, 0, 0);

    /** Drawing width and height in page units above the seal. Leave room for the next seal. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing", meta = (ClampMin = "0"))
    FVector2D Size = FVector2D::ZeroVector;

    /** Element to animate within this drawing. Select None to keep the line work still. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing")
    EMythicPenDetail Detail = EMythicPenDetail::None;

    /** Centre of the detail as fractions of the illustration. X runs right and Y down. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing", meta = (EditCondition = "Detail != EMythicPenDetail::None"))
    FVector2D Origin = FVector2D::ZeroVector;

    /** Optional turning part on the same sheet. Use the same fractions as Region. Zero width leaves it out. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing")
    FVector4 Wheel = FVector4(0, 0, 0, 0);

    /** Centre and span of the turning part within this drawing. X runs right and Y down. */
    UPROPERTY(EditDefaultsOnly, Category = "Drawing")
    FVector4 Axle = FVector4(0, 0, 0, 0);
};

USTRUCT()
struct FMythicTradeDrawing {
    GENERATED_BODY()

    /** Line work on white. The page streams only the drawing the reader has chosen. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TSoftObjectPtr<UTexture2D> Painting;

    /** Put the compass in the top left corner. Leave it out if an illustration needs that space. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    bool bCompass = true;

    /** Tie the sprig under the pin for a harvest. Other trades use the bare thread. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    bool bHarvest = false;

    /** Follow the unpainted road from start to finish. X increases right, Y down, both from zero to one. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TArray<FVector2D> Bends;

    /** One pen drawing for each seal, in the order earned. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TArray<FMythicLandmark> Landmarks;

    FVector2D PointAt(float Distance) const;
};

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
class MYTHIC_API UMythicMilestoneLine : public UCommonButtonBase {
    GENERATED_BODY()

public:
    FSimpleDelegate OnPointerMove;
    void Present(const FProficiencyMilestonePreview &Preview, int32 Current);
    void ShowInspection(bool bReading, bool bFocused);
    void Place(const FMythicLandmark &Drawing, TSoftObjectPtr<UTexture2D> TradeIcon);
    void ClearIllustration(FName PaintingParameter);
    void Illustrate(UTexture2D &Painting, FName PaintingParameter, const FMythicLandmark &Drawing);

protected:
    virtual FReply NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnPressed() override;
    virtual void NativeOnReleased() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> Plate;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> LabelSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Title;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Impression;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Illustration;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> WorkingPart;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Detail;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Seal;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Annotation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Threshold;

    /** Vector input for the part of the source sheet shown in a drawing. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName RegionParameter;
    /** Vector input that places the turning part over its drawing. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName AxleParameter;

    /** Position, kind and width to height ratio for the small movement on a drawing. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName DetailParameter;
    /** Tint for the tool impressed into a dry seal. Use dark ink against pale wax. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor DryTool;
    /** Tint for the tool impressed into a newly earned seal. Use light ink against red wax. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor GiltTool;
    /** Figure on a warm paper ground ahead of the player. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor FutureInk;
    /** Figure on the darker impression of an earned seal. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor EarnedInk;
    /** Scalar that fills the impression when the player reaches its level. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName EarnedParameter;

private:
    bool bLooking = false;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicProficiencyPageWidget : public UMythicReadingPage {
    GENERATED_BODY()

public:
    float ReaderCentre() const;

protected:
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual bool TryHandleNestedBackAction() override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Library;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> BodySpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Trades;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Empty;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Leaves;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Tack;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> LeafShade;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Paper;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Lettering;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Landscape;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Road;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCanvasPanel> Stops;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Pennant;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Emblem;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Trade;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Description;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> CurrentLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Experience;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBarWidget> ProgressBar;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NextGain;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NextLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Gain;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Reading;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> RewardIcon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MilestoneName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MilestoneLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Benefits;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicBoundActionButton> InspectButton;

    /** One illustrated road per trade. The keys match the progression definitions. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper", meta = (Categories = "Proficiency"))
    TMap<FGameplayTag, FMythicTradeDrawing> Drawings;
    /** Mark positions and label sizes for a new trade without artwork. Leave the painting empty. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FMythicTradeDrawing Unillustrated;
    /** Scalar that reserves the upper left margin for a picture on a crowded sheet. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName ReservedParameter;
    /** Name of the pin material input for the harvest sprig. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName HarvestParameter;
    /** Ink for the tool in the reward. Learned abilities keep their own colours. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FLinearColor ToolInk;
    /** CommonUI seal placed at each milestone in the chosen trade. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") TSubclassOf<UMythicMilestoneLine> MilestoneClass;
    /** Name of the texture input that receives the current landscape on the wash material. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName PaintingParameter;
    /** Vector inputs of the path material in road order, one per bend. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") TArray<FName> BendParameters;
    /** Road fraction when the brush starts moving, from zero to one. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName PreviousParameter;
    /** Road fraction at the end of the stroke, from zero to one. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName DistanceParameter;

    /** Groups in display order. A new track outside the groups remains available at the end. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TArray<FMythicProficiencyFamily> Families;

private:
    void ReadRoster();
    void SelectTrade(UObject *Object);
    void OpenTrade();
    const FMythicTradeDrawing &CurrentDrawing() const;
    void ChangePainting();
    void PaintLandscape();
    void ShowProgress(const FProficiencySummary &Progress, bool bNewTrade);
    void PlaceSeals(const FProficiencySummary &Progress, bool bNewTrade);
    void OfferInspection(bool bAvailable);
    void Inspect();
    int32 NearestMark(EUINavigation Direction) const;
    void EnterRoad(int32 Index);
    void PointAt(int32 Index);
    void LeaveMark(int32 Index);
    void ReadMark(int32 Index);
    void ShowReward();
    void ShowDistance(const FProficiencyMilestonePreview &Preview);
    UFUNCTION()
    UWidget *FollowPath(EUINavigation Direction);
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);
    TWeakObjectPtr<UProficiencyComponent> Progression;
    TWeakObjectPtr<UMythicStatComponent> Stats;
    TMap<FMythicStat, TWeakObjectPtr<UMythicProficiencyVM>> ByExperience;
    FGameplayTag SelectedTrade;
    FGameplayTag DisplayedTrade;
    UPROPERTY(Transient) FUserWidgetPool SealPool{*this};
    TSharedPtr<FStreamableHandle> PaintingLoad;
    int32 ChosenMark = INDEX_NONE;
    int32 ReadingMark = INDEX_NONE;
    float Travelled = 0.f;
    bool bInspecting = false;
};
