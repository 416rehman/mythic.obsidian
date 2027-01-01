#pragma once
#include "CoreMinimal.h"
#include "CommonRotator.h"
#include "Blueprint/UserWidgetPool.h"
#include "UI/MythicActivatableWidget.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearancePreview.h"
#include "MythicAppearanceWidget.generated.h"

class UMythicAppearanceComponent;
class UMythicTextEntry;
class UMythicSettingRowBase;
class UMythicBoundActionButton;
class UCommonActionWidget;
class UInputAction;
class UMythicClothImage;
class UMythicJourneyButton;
class UMythicCharacterPageWidget;
class UCommonTextBlock;
class UImage;
class UVerticalBox;
class UPanelWidget;
class UScrollBox;
class USizeBox;
class UCommonActivatableWidgetContainerBase;
class FMythicModalInputProcessor;

DECLARE_DELEGATE_OneParam(FMythicFirstAppearance, bool /*bAccepted*/);

/** One control for an adjustable feature of the figure. */
USTRUCT(BlueprintType)
struct FMythicPortraitField {
    GENERATED_BODY()

    /** Name of a float in Mythic Body Shape. Use each feature once across the sections. */
    UPROPERTY(EditAnywhere) FName Feature;
    /** Localised name shown beside the slider and read on focus. */
    UPROPERTY(EditAnywhere) FText Label;
};

USTRUCT(BlueprintType)
struct FMythicPortraitSection {
    GENERATED_BODY()

    /** Name in the selector above the controls, such as Eyes. */
    UPROPERTY(EditAnywhere) FText Label;
    /** Move in to frame the face while this group is open. */
    UPROPERTY(EditAnywhere) bool bCloseUp = false;
    /** Controls in reading order. Keep related features together in a short section. */
    UPROPERTY(EditAnywhere, meta=(TitleProperty="Label")) TArray<FMythicPortraitField> Fields;
};

/** Mouse and touch can pick a dye directly. Controller focus stays on the row. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicDyeSample : public UCommonButtonBase {
    GENERATED_BODY()

public:
    void Show(const FMythicAppearancePalette *Palette, bool bOriginal);

private:
    /** Name of the material input that receives the true linear colour from a palette. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FName SwatchParameter;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Dye;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Original;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> SelectedMark;
    virtual void NativeOnSelected(bool bBroadcast) override;
    virtual void NativeOnDeselected(bool bBroadcast) override;
};

/** One focus stop for an entire row of colours or a choice of body and hair. */
UCLASS(Abstract)
class MYTHIC_API UMythicAppearanceChoice : public UCommonRotator {
    GENERATED_BODY()

public:
    void Populate(const FText& Caption, const UItemDefinition* Garment, TArray<FText> Names,
                  const TArray<const FMythicAppearancePalette*>& Colors, bool bFirstIsOriginal);
    void Display(int32 Index, bool bChanged);

private:
    virtual void NativeOnInitialized() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    void Pick(int32 Index);
    UPROPERTY(Transient) FUserWidgetPool ColorPool{*this};
    /** Repeated sample below the name. Its click chooses that exact colour. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TSubclassOf<UMythicDyeSample> SampleClass;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UButton> Earlier;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UButton> Later;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> Samples;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Swatches;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> EquipmentTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> GarmentName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicIllustration> GarmentIcon;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Field;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Changed;
};

/** The preview renders a local draft until the server accepts it. */
UCLASS(Abstract)
class MYTHIC_API UMythicAppearanceWidget : public UMythicActivatableWidget {
    GENERATED_BODY()
public:
    UMythicAppearanceWidget(const FObjectInitializer& Initializer);
    void Open(UMythicCharacterPageWidget* Page,UWidget* ReturnFocus);
    void BeginCreation(FMythicFirstAppearance OnDecision);
    void CreationFailed(const FText& Error);
    FString ChosenName() const;
    const FMythicAppearanceRecipe& ChosenAppearance() const { return Draft; }
    UFUNCTION(BlueprintCallable) void Close();
    void ForceClose();
    bool IsOnLayer() const { return bOnLayer; }
protected:
    virtual void NativePreConstruct() override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override;
    virtual void NativeTick(const FGeometry& Geometry,float Delta) override;
    virtual FReply NativeOnAnalogValueChanged(const FGeometry& Geometry,const FAnalogInputEvent& Event) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry& Geometry,const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry& Geometry,const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry& Geometry,const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseWheel(const FGeometry& Geometry,const FPointerEvent& Event) override;
    virtual FReply NativeOnTouchStarted(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply NativeOnTouchMoved(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply NativeOnTouchEnded(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent& Event) override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent& Event) override;
private:
    friend class FMythicAppearanceLayoutTest;
    friend class FMythicLensTest;
    struct FChoiceRow {
        FText Label;
        TArray<FName> Values;
        TArray<FText> Names;
        TFunction<FName()> Read;
        TFunction<void(FName)> Write;
        FName BaselineValue;
        FName OriginalPalette;
        bool bPalette = false;
        bool bHairColor = false;
        TWeakObjectPtr<UMythicAppearanceChoice> Widget;
    };

    void BuildChoices();
    void AddChoice(FChoiceRow Row, const UItemDefinition* Garment = nullptr);
    void SelectChoice(int32 Index, int32 Row);
    void RememberChoice(int32 Row);
    void BindActions();
    void BindTools();
    void SetUpActions();
    void SetSection(int32 Index, bool bNavigation);
    void BuildFeatures();
    void FocusFeature(UMythicSettingRowBase* Control);
    void ChangeFeature(float Value, bool bCommit, FName Feature);
    void RestoreFeatures();
    bool IsShaping() const;
    bool IsCloseUp() const;
    bool IsEditingNumber() const;
    int32 Section = 0;
    void TryNewLook();
    void ChangeLight();
    void LightPortrait(bool bFade);
    enum class EPortrait { Closed, Loading, Ready, Failed };
    void RequestPortrait();
    void UpdatePortrait(EPortrait State);
    void StartPortrait(USkeletalMesh* Mesh);
    UFUNCTION() void NameEntered(const FText& Value, ETextCommit::Type Method);
    UFUNCTION() void NameChanged(const FText& Value);
    void ShowPortraitTools(bool bShow);
    void ShowToolHint();
    void ReleasePortrait();
    void RefreshChoices();
    void RefreshPreview();
    void ReadAccepted();
    bool IsDirty() const;
    bool IsConflict() const;
    void SetTab(bool bGear);
    void Apply(bool bCloseAfter=false);
    void RetrySave();
    FText NameProblem;
    void SetNotice(const FText& Text);
    void SetExitPrompt(bool bShow);
    void StopLocalWork();
    void ResetPreviewAxes();
    void StopPreviewInput();
    bool OverModel(const FPointerEvent& Event) const;
    FReply BeginTurn(const FPointerEvent& Event);
    FReply Turn(const FPointerEvent& Event);
    FReply EndTurn();
    void CancelTurn();
    TOptional<uint32> TurningPointer;
    TSharedPtr<FMythicModalInputProcessor> PreviewInput;
    TSet<FKey> AxesAwaitingNeutral;
    FDelegateHandle DeviceHandle,InputActivationHandle,DeviceConnectionHandle;
    UFUNCTION() void StateChanged();
    UFUNCTION() void Result(const FMythicAppearanceReceipt& Receipt);
    TWeakObjectPtr<UMythicAppearanceComponent> Appearance;
    TWeakObjectPtr<UMythicCharacterPageWidget> Page;
    TWeakObjectPtr<UWidget> ReturnFocus;
    TWeakObjectPtr<UWidget> LastFocus;
    int32 PersonalRow = 0;
    int32 GearRow = 0;
    bool bConfirming = false;
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> AttachedLayer;
    UPROPERTY(Transient) TObjectPtr<UMythicAppearanceCatalog> Catalog;
    UPROPERTY(Transient) TObjectPtr<UMythicAppearancePreview> Preview;
    UPROPERTY(Transient) FUserWidgetPool ChoicePool{*this};
    /** Reuse the same editable slider as settings. Each adjustment stays in the local character draft. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TSubclassOf<UMythicSettingRowBase> SliderClass;
    /** Sections after the basic style and colour choices. The order here is the order players see. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance", meta=(TitleProperty="Label"))
    TArray<FMythicPortraitSection> Sections;
    /** Body driver to use before there is a pawn. Choose the skeleton used by both preview idles. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TSoftObjectPtr<USkeletalMesh> StartingBody;
    /** Command used to finish a new character, including in the exit question. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FText CreateLabel;
    /** Framing and navigation for the living portrait. Use the bones on the visible head for each frame. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FMythicPortraitLens Lens;
    /** Lighting choices in display order. The first shows the unaltered material colours. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance", meta=(TitleProperty="Label"))
    TArray<FMythicPortraitLight> Lighting;
    /** Input on the preview material for the living model. Leave the space around the figure clear. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FName PortraitParameter;
    /** Scalar on the portrait material. Zero keeps the standing figure clear, one softens the outline at the shoulders. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FName CloseParameter;
    /** Portrait coordinates of the soles. RG is the left foot and BA the right. Each pair leaves the frame on zoom. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") FName FootprintParameter;
    /** One control for body style, hair or a garment's colour channel. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TSubclassOf<UMythicAppearanceChoice> ChoiceClass;
    /** Action shown to the left of Body. Use the previous tab action in the character menu. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TObjectPtr<UInputAction> PreviousTab;
    /** Action shown to the right of Equipment. Use the next tab action in the character menu. */
    UPROPERTY(EditDefaultsOnly, Category = "Appearance") TObjectPtr<UInputAction> NextTab;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicAppearanceChoice> RegionChoice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UVerticalBox> Features;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> RestoreSection;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Topics;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Introduction;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicTextEntry> NewName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> Randomise;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> LightChoice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> SaveTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousCue;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextCue;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> PreviewImage;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Notice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PreviewBusy;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PreviewStatus;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ToolHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UScrollBox> ChoiceScroll;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UVerticalBox> Choices;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> NoGear;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Options;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> ToolShelf;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ViewControls;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ExitPrompt;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> BodyTab;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> GearTab;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> ApplyButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> RetryButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> ReloadButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> CancelButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> SaveAndExit;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> Discard;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicBoundActionButton> KeepEditing;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> TurnLeft;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> TurnRight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> ZoomIn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> ZoomOut;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> ResetView;
    TMap<TWeakObjectPtr<UMythicJourneyButton>,FText> ToolLabels;
    FMythicFirstAppearance Creation;
    TArray<FUIActionBindingHandle> TabBindings;
    TSharedPtr<FStreamableHandle> LoadingBody;
    int32 LightIndex = 0;
    FMythicAppearanceOwnerState Baseline;
    FMythicAppearanceRecipe Draft;
    TArray<FMythicAppearanceEquippedItem> Equipment;
    TMap<FGuid,FMythicItemAppearanceData> DraftItems;
    TMap<FGuid,int32> SubmittedItemRevisions;
    TArray<FChoiceRow> Rows;
    FGuid Request;
    FTimerHandle ResponseDeadline;
    int32 AppliedRevision=INDEX_NONE;
    bool bOnLayer=false,bGearTab=false,bAwaiting=false,bCloseAfter=false,bUncertain=false,bCommitReconciled=false;
    bool bPreviewResolved = false;
    EPortrait PortraitState = EPortrait::Closed;
    float LastCloseWeight = -1.f;
    FLinearColor LastFootprints = FLinearColor::Transparent;
    float OrbitAxis=0,ZoomAxis=0,LeftZoom=0,RightZoom=0;
};
