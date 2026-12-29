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
class UInputAction;
class UVerticalBox;
class UMythicBoundActionButton;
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
struct FMythicTradeDetail {
    GENERATED_BODY()

    /** Moving feature on the land. None omits the effect. */
    UPROPERTY(EditDefaultsOnly, Category = "Paint")
    EMythicPenDetail Kind = EMythicPenDetail::None;

    /** Position on the painting. X runs right and Y down, both from zero to one. */
    UPROPERTY(EditDefaultsOnly, Category = "Paint")
    FVector2D Centre = FVector2D::ZeroVector;

    /** Width and height of the effect in page units. Larger values spread it further over the land. */
    UPROPERTY(EditDefaultsOnly, Category = "Paint", meta = (ClampMin = "0"))
    FVector2D Size = FVector2D::ZeroVector;
};

USTRUCT()
struct FMythicTradeDrawing {
    GENERATED_BODY()

    /** Watercolour on white with no road, seals, labels or progress. Only the chosen land streams. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TSoftObjectPtr<UTexture2D> Painting;

    /** Left, top, width and height of this trade's study on the tool sheet, all from zero to one.
     * Leave the width at zero to use the definition's own tool on the reward note. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    FVector4 Tool = FVector4(0, 0, 0, 0);

    /** Pin a sprig in the upper margin for a harvest. Other trades use the bare thread. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    bool bHarvest = false;

    /** Optional course through the clearings. X runs right and Y down from zero to one.
     * The road fits every level between the first and last bend. Leave empty to borrow the common course. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TArray<FVector2D> Bends;

    /** Independent details on the map. Add or remove them without changing the course. */
    UPROPERTY(EditDefaultsOnly, Category = "Paint")
    TArray<FMythicTradeDetail> Accents;

    /** Turning hub on the painting in fractions from the top left. Width and height are fractions of the map.
     * Zero width leaves out the sails. */
    UPROPERTY(EditDefaultsOnly, Category = "Paint")
    FVector4 Hub = FVector4(0, 0, 0, 0);
};

struct MYTHIC_API FMythicTradeRoad {
    static FVector2D PointAt(TConstArrayView<FVector2D> Bends, float Distance);
    void Measure(TConstArrayView<FVector2D> Bends, FVector2D Extent);
    int32 Capacity(float Spacing) const;
    static float Spacing(const FProficiencySummary &Progress, float Stud, float Seal);
    float AtFraction(float Fraction) const;

private:
    TArray<float> Lengths;
};

struct MYTHIC_API FMythicProficiencyLeaf {
    int32 First = 1;
    int32 Count = 0;
    int32 Number = 0;
    int32 Total = 0;

    static FMythicProficiencyLeaf ForLevel(int32 Level, int32 MaxLevel, int32 Capacity);
    bool Contains(int32 Level) const { return Level >= First && Level - First < Count; }
    int32 Last() const { return First + Count - 1; }
    float Fraction(float Level) const;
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

    /** Ink for index entries on paper. Darker tones improve contrast with the light field. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") FLinearColor IndexInk;
    /** Lighter pigment for a selected row over the dark brush stroke. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") FLinearColor SelectedInk;
    /** Ink for the levels in the trade index. Reduce contrast slightly to give the tool and name priority. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") FLinearColor LevelInk;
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
    void Present(const FProficiencyMilestonePreview &Preview, TSoftObjectPtr<UTexture2D> Tool);
    void ShowInspection(bool bReading, bool bFocused);
    void ShowEarned(bool bEarned);
    void PlaceLabel(FVector2D Centre, FVector2D Extent, TArray<FBox2D> &Occupied, bool bIsolated);

protected:
    virtual void NativeConstruct() override;
    virtual FReply NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnPressed() override;
    virtual void NativeOnReleased() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> LabelSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Title;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Impression;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Seal;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Annotation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Threshold;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Numeral;

    /** Material switch for a title seal. Ordinary levels take the small stud. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName MilestoneParameter;
    /** Tint for the tool impressed into a dry seal. Use dark ink against pale wax. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor DryTool;
    /** Tint for the tool impressed into a newly earned seal. Use light ink against red wax. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor GiltTool;
    /** Figure on a warm paper ground ahead of the player. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor FutureInk;
    /** Figure on the darker impression of an earned seal. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FLinearColor EarnedInk;
    /** Smallest legible fraction of the title font on the road, from zero to one.
     * Raise to favour a numeral on the seal and the full title on the note for longer names. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink", meta = (ClampMin = "0", ClampMax = "1")) float MinimumScale = 0.f;
    /** Scalar that fills the impression when the player reaches its level. */
    UPROPERTY(EditDefaultsOnly, Category = "Ink") FName EarnedParameter;

private:
    void Speak();
    FText Reading;
    bool bEarned = false;
    bool bLooking = false;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicGrantLine : public UUserWidget {
    GENERATED_BODY()

public:
    void Present(const FProficiencyGrantPreview &Grant);
    TSoftObjectPtr<UTexture2D> SymbolFor(const FProficiencyGrantPreview &Grant) const;

protected:
    /** Small ink drawings for rewards without item or skill art. A class inherits its nearest parent's mark. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper")
    TMap<TSubclassOf<URewardBase>, TSoftObjectPtr<UTexture2D>> Symbols;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Picture;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Wording;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicProficiencyPageWidget : public UMythicReadingPage {
    GENERATED_BODY()

protected:
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual bool TryHandleNestedBackAction() override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Trades;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Empty;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Leaves;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Tack;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> LeafShade;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Paper;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Lettering;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Headline;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ArtFit;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> MapSize;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Field;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Landscape;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> WorkingPart;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCanvasPanel> Accents;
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
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> ToolStudy;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UVerticalBox> Grants;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> LeafControls;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> PreviousLeaf;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> NextLeaf;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Folio;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MilestoneName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> MilestoneLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Benefits;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> InspectButton;

    /** Optional art keyed by trade. A new pursuit already works without an entry. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper", meta = (Categories = "Proficiency"))
    TMap<FGameplayTag, FMythicTradeDrawing> Drawings;
    /** Landscape and road shared by pursuits while their own paintings are being made. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FMythicTradeDrawing CommonLand;
    /** More turns through the same field for a long track. Fractions of the painting from left and top.
     * Leave room for one seal between successive passes. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") TArray<FVector2D> LongRoad;
    /** Preferred centre spacing in page units. Raise to make a target easier to acquire and turn leaves sooner. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper", meta = (ClampMin = "1")) float StepSpace = 0.f;
    /** Distance between centres when every level has a seal, in page units. Raise for extra room around numbers.
     * The road blends this with Step Space according to the share of levels with authored marks. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper", meta = (ClampMin = "1")) float SealSpace = 0.f;
    /** Bounds around the flag in map fractions, left and up from the shaft. Increase to keep names clear of a longer flag. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FVector2D FlagRoom = FVector2D::ZeroVector;
    /** Artwork for the small motions at individual points in a painting. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") TObjectPtr<UMaterialInterface> DetailBrush;
    /** Vector input for the position and type of a local movement. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName DetailParameter;
    /** Vector input for the pivot and size of the sails. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName AxleParameter;
    /** Vector input for the tool on the illustrated note. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName RegionParameter;
    /** Scalar input giving the number of active knots in the course. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName BendCountParameter;
    /** Local previous action. It turns a leaf without moving the chapter bar. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TObjectPtr<UInputAction> PreviousPage;
    /** Local next action. It turns a leaf without moving the chapter bar. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TObjectPtr<UInputAction> NextPage;
    /** Widget for one grant on the note. Choose a row with space for an optional picture and a wrapping description. */
    UPROPERTY(EditDefaultsOnly, Category = "Proficiency") TSubclassOf<UMythicGrantLine> GrantClass;
    /** Name of the pin material input for the harvest sprig. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName HarvestParameter;
    /** Ink for the tool in the reward. Learned abilities keep their own colours. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FLinearColor ToolInk;
    /** CommonUI seal placed at each milestone in the chosen trade. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") TSubclassOf<UMythicMilestoneLine> MilestoneClass;
    /** Name of the texture input that receives the current landscape on the wash material. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName PaintingParameter;
    /** Texture input for the last landscape. The fresh wash replaces it as it travels across the page. */
    UPROPERTY(EditDefaultsOnly, Category = "Paper") FName PreviousPaintingParameter;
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
    void RememberReading();
    void SelectTrade(UObject *Object);
    void OpenTrade();
    const FMythicTradeDrawing &CurrentDrawing() const;
    void ChangePainting();
    void PaintLandscape();
    void ShowProgress(const FProficiencySummary &Progress, bool bNewTrade);
    void TraceRoad(const FProficiencySummary &Progress);
    void TurnLeaf(int32 Direction);
    void OpenLeaf();
    void GoToLevel(int32 Level, bool bManual);
    void PlaceSeals(const FProficiencySummary &Progress);
    void WriteLabels(const FProficiencySummary &Progress);
    void MoveFlag(const FProficiencySummary &Progress, bool bFresh);
    void RefreshControls();
    TConstArrayView<FVector2D> CurrentBends() const;
    void OfferInspection(bool bAvailable);
    void Inspect();
    int32 NearestMark(EUINavigation Direction) const;
    void EnterRoad(int32 Index);
    void PointAt(int32 Index);
    void LeaveMark(int32 Index);
    void ReadMark(int32 Index);
    void StirLandscape(int32 Index);
    void ShowReward();
    void ShowDistance(FProficiencyMilestonePreview &Preview);
    UFUNCTION()
    UWidget *FollowPath(EUINavigation Direction);
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);
    TWeakObjectPtr<UProficiencyComponent> Progression;
    TWeakObjectPtr<UMythicStatComponent> Stats;
    TMap<FMythicStat, TWeakObjectPtr<UMythicProficiencyVM>> ByExperience;
    FGameplayTag SelectedTrade;
    FGameplayTag DisplayedTrade;
    int32 DisplayedLevel = 0;
    UPROPERTY(Transient) FUserWidgetPool SealPool{*this};
    TSharedPtr<FStreamableHandle> PaintingLoad;
    TWeakObjectPtr<UMythicClothImage> MovingDetail;
    UPROPERTY(Transient) FUserWidgetPool GrantPool{*this};
    UPROPERTY(Transient) TArray<FProficiencyMilestonePreview> Steps;
    FMythicTradeRoad Course;
    FMythicProficiencyLeaf Leaf;
    int32 Capacity = 0;
    int32 ChosenLevel = 0;
    int32 PendingLevel = 0;
    int32 ReadingMark = INDEX_NONE;
    float Travelled = 0.f;
    bool bLong = false;
    bool bInspecting = false;
    bool bKeepPlace = false;
};
