#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "CommonInputTypeEnum.h"
#include "Input/MythicControlsSettings.h"
#include "Input/MythicQuickUseComponent.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicGameplayWheel.generated.h"

class UMythicControlsComponent;
class UMythicControlGlyph;
class UVerticalBox;
class UCommonActivatableWidgetContainerBase;
struct FMythicWheelOpenToken;
class UImage;
class UCommonTextBlock;
class UCanvasPanel;
class USizeBox;
class UHorizontalBox;
class UMythicClothImage;
class UMythicIllustration;
class FViewport;
class FMythicModalInputProcessor;

USTRUCT(BlueprintType)
struct FMythicRoadChoice {
    GENERATED_BODY()

    /** Choose which action fires on release. Call mount, Change view and HUD details are available. */
    UPROPERTY(EditAnywhere, Category="Wheel") EMythicControl Control = EMythicControl::Count;

    /** Road and Controls share this mark. The action supplies its caption. */
    UPROPERTY(EditAnywhere, Category="Wheel") FSlateBrush Symbol;
};

UCLASS(meta=(DisableNativeTick))
class MYTHIC_API UMythicWheelChoice : public UUserWidget {
    GENERATED_BODY()

public:
    void Clear();
    void ShowMark(const FSlateBrush &Mark);
    void ShowHour(int32 Value);
    void ShowEntry(const FMythicQuickUseEntry &Entry);
    void SetStock(int32 Quantity);
    void SetSelected(bool bSelected);
    void SetPinned(bool bPinned);

private:
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicClothImage> Stamp;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicIllustration> Icon;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> Count;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> Hour;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> Pin;

    /** Opacity of an unavailable choice. Zero hides it, one shows it as strongly as a ready choice. */
    UPROPERTY(EditDefaultsOnly, Category="Wheel", meta=(ClampMin="0", ClampMax="1"))
    float SpentOpacity = .4f;
};

UCLASS(meta=(DisableNativeTick))
class MYTHIC_API UMythicGameplayWheel : public UMythicActivatableWidget {
    GENERATED_BODY()
public:
    UMythicGameplayWheel(const FObjectInitializer& Initializer);
    void OpenFor(UMythicControlsComponent* Owner, const FMythicWheelOpenToken& Token);
    void CommitHighlighted();
    void CloseWithoutCommit();
    bool HandlePageKey(FKey Key);
    static const FSlateBrush *RoadMark(EMythicControl Control, FKey *Direction = nullptr);

protected:
    virtual TOptional<FUIInputConfig> GetDesiredInputConfig() const override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry&,const FKeyEvent&) override;
    virtual FReply NativeOnKeyUp(const FGeometry&,const FKeyEvent&) override;
    virtual FReply NativeOnAnalogValueChanged(const FGeometry&,const FAnalogInputEvent&) override;
    bool HandlePointer(const FPointerEvent &Event);
    virtual FReply NativeOnMouseWheel(const FGeometry&,const FPointerEvent&) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry&,const FPointerEvent&) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry&,const FPointerEvent&) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicGameplayWheelDirectionTestAccess;
#endif
    bool BindChoices();
    FMythicWheelPageKeys PageKeys(bool bGamepad) const;
    bool CanUseKey(FKey Key) const;
    void RefreshHints(ECommonInputType Device);
    void Step(int32 Delta);
    bool HasChoice(int32 Index) const;
    bool CanChoose(int32 Index) const;
    bool IsRestPage() const;
    FText WakeTime(int32 Hour) const;
    FVector2D FilterStick() const;
    bool WantsStick(FVector2D Direction);
    FText CaptionFor(int32 Index, bool bReady) const;
    void ResetPreview();
    void QueueLayout();
    void RefreshLayout();
    void HandleViewportResize(FViewport*,uint32);
    void ReleaseObservers();
    bool StartModalInput();
    TSharedPtr<FMythicModalInputProcessor> ModalProcessor;
    void RefreshCounts();
    void RefreshPage();
    void Highlight(int32 Index);
    void RefreshItemPreview(bool bReady);
    void RefreshPreviewEffect();
    void SelectDirection(FVector2D Direction,bool bStick);
    void ChangePage(int32 Delta);
    void DeviceChanged(ECommonInputType Type);
    int32 ItemIndex(int32 Sector) const;
    int32 HealingPages() const;
    int32 SleepHour(int32 Sector) const;
    int32 PageCount() const;
    bool OwnsUser(int32 UserIndex) const;
    FReply RouteKey(FKey Key,EInputEvent Event,bool bRepeat=false);

    TWeakObjectPtr<UMythicControlsComponent> Controls;
    TWeakObjectPtr<UMythicQuickUseComponent> QuickUse;
    EMythicControl Opener = EMythicControl::Heal;
    TArray<FMythicQuickUseEntry> Entries;
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicWheelChoice>> Cells;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCanvasPanel> SafeContent;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UVerticalBox> Face;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<USizeBox> WheelSize;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCanvasPanel> WheelCanvas;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicClothImage> Hand;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> Detail;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<USizeBox> ItemPreview;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicIllustration> PreviewIcon;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> PreviewName;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> PreviewCount;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<class URichTextBlock> PreviewEffect;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> PreviewDescription;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UHorizontalBox> PageRow;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> PageLabel;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> PreviousPage;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> NextPage;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> OpenerGlyph;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> Verb;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> CancelGlyph;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UHorizontalBox> Offer;

    /** Cardinal directions on the Road wheel. North 0, east 2, west 6. South cancels. */
    UPROPERTY(EditDefaultsOnly, Category="Wheel") TMap<int32, FMythicRoadChoice> Road;

    /** The sunrise that marks getting up immediately on the sleep page. */
    UPROPERTY(EditDefaultsOnly, Category="Wheel") FSlateBrush Dawn;

    FKey OpeningKey;
    FMythicEntityPresentationInstance AimSubject;
    TOptional<FVector> Aim;
    int32 LastSignal = INDEX_NONE;
    bool bWheelRight = true;
    bool bCentreCursor = false;
    bool bAcceptPointer = false;
    void PlaceCursor();
    float AuthoredDiameter = 0;
    float PreviewWidth = 0;
    float PreviewHeight = 0;
    FVector2D ChoiceSize = FVector2D::ZeroVector;
    FDelegateHandle InventoryChanged;
    FDelegateHandle DeviceHandle;
    FDelegateHandle ViewportHandle;
    FTimerHandle LayoutTimer;
    FVector2D WheelCenter = FVector2D::ZeroVector;
    float PointerNeutralRadius = 0;
    FVector2D Stick = FVector2D::ZeroVector;
    FVector2D PageDirection = FVector2D::ZeroVector;
    FVector2D LastSelectionDirection = FVector2D::ZeroVector;
    int32 FirstWakeHour = INDEX_NONE;
    bool bGetUp = false;
    int32 Page = 0;
    int32 Selected = INDEX_NONE;
    bool bAwaitFreshDirection = true;
    bool bOpen = false;
    bool bCommitted = false;
    bool bOnLayer = false;
    uint64 OpenSerial=0;
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> AttachedLayer;
};
