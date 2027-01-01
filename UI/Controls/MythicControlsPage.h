#pragma once

#include "CoreMinimal.h"
#include "CommonButtonBase.h"
#include "Blueprint/UserWidgetPool.h"
#include "UI/MythicActivatableWidget.h"
#include "Input/MythicControlsSettings.h"
#include "MythicControlsPage.generated.h"

class UMythicControlsComponent;
class UMythicJourneyButton;
class UMythicControlGlyph;
class UImage;
class UMythicIllustration;
class UMythicControlUserSettings;
class UCommonTextBlock;
class UVerticalBox;
class UScrollBox;
class FMythicModalInputProcessor;

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicCaptureStateChanged,bool);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicControlFocusHelp,const FText&,const FText&);

UCLASS(Abstract, meta=(DisableNativeTick))
class MYTHIC_API UMythicBindingKey : public UCommonButtonBase {
    GENERATED_BODY()
public:
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> KeyMark;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> Turn;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> FixedMark;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicIllustration> ViaGear;
};

UCLASS(Abstract, meta=(DisableNativeTick))
class MYTHIC_API UMythicBindingRow : public UUserWidget {
    GENERATED_BODY()
public:
    EMythicControl Control = EMythicControl::Count;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicIllustration> ActionPrint;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> ActionName;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> GroupName;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicBindingKey> Keyboard;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicBindingKey> Gamepad;
    UMythicBindingKey *Cell(bool bPad) const { return bPad ? Gamepad.Get() : Keyboard.Get(); }
    void SetHeading(const FText &Name);
    void SetAction(const FMythicControlBinding &Binding, const FSlateBrush *Art);
};

/** Embedded under the existing Settings Controls category; never a new shell page. */
UCLASS(Abstract, meta=(DisableNativeTick))
class MYTHIC_API UMythicControlsPage : public UMythicActivatableWidget {
    GENERATED_BODY()
public:
    UMythicControlsPage(const FObjectInitializer& Initializer);
    void InitializeControls(UMythicControlsComponent* Owner);
    bool IsCapturing() const { return CaptureControl!=EMythicControl::Count; }
    void CancelCapture();
    void RefreshCancelHint();
    bool CanRestoreKey() const;
    bool CanClearKey() const;
    void RestoreKey();
    void AskToClear();
    UWidget* GetBindingFocus() const { return NativeGetDesiredFocusTarget(); }
    UVerticalBox *GetSettingsColumn() const { return OtherSettings; }
    UScrollBox *GetReadingScroll() const { return ReadingScroll; }
    void AppendBindingTargets(TArray<UWidget *> &Targets) const;
    void SetRailFocus(UWidget* Rail,UWidget* FollowingSetting=nullptr);
    const TArray<FText> &GetBindingSections() const { return BindingSections; }
    UWidget *FindBindingSection(const FText &Section) const;
    void ShowDeviceLegend(bool bReadingBindings);
    FText CurrentBindingSection() const;
    FSimpleDelegate OnSaveNoteChanged;
    const FText &GetSaveNote() const { return SaveStatus; }
    FMythicControlFocusHelp OnFocusHelp;
    FMythicCaptureStateChanged OnCaptureStateChanged;
    virtual bool TryHandleNestedBackAction() override;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override;
    virtual FReply NativeOnFocusReceived(const FGeometry &Geometry, const FFocusEvent &Event) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry&,const FKeyEvent&) override;
    virtual FReply NativeOnKeyUp(const FGeometry&,const FKeyEvent&) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry&,const FPointerEvent&) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry&,const FPointerEvent&) override;

private:
    friend class FMythicControlsPresentationTest;
    void Build();
    void Refresh();
    void RefreshFooterNavigation();
    void PublishFocusHelp(UCommonButtonBase* Button);
    TWeakObjectPtr<UWidget> FollowingSetting;
    bool UsingGamepad() const;
    void BeginCapture(EMythicControl Control,bool bGamepad);
    bool StartCaptureInput();
    void StopCaptureInput();
    void UpdateCancelGesture();
    void ResetCancelGesture();
    void CancelCaptureInternal(bool bRestoreFocus);
    FReply CapturePointerEvent(const FPointerEvent& Event,EInputEvent InputEvent);
    TSharedPtr<FMythicModalInputProcessor> CaptureProcessor;
    TSet<FKey> PassthroughCaptureMouse;
    void CaptureKey(FKey Key);
    void ConfirmCapture();
    EMythicControl SelectedControl() const;
    bool bKeySelected = false;
    void ResetAll();
    void BindSaveState();
    void RefreshSaveState();
    void HandleSaveState(bool bSaving,bool bSuccess);
    void RetrySave();
    void ClearSavedNote();
    FReply CaptureEvent(FKey Key,EInputEvent Event,bool bRepeat=false);
    bool OwnsUser(int32 Index) const;
    void UpdateReview();
    void ShowReview(bool bReview);
    void ReturnToKey();
    UMythicBindingKey *FindRowButton(EMythicControl Control, bool bGamepad) const;
    TWeakObjectPtr<UMythicControlsComponent> Controls;
    FDelegateHandle Changed;
    TWeakObjectPtr<UMythicControlUserSettings> ControlUserSettings;
    FDelegateHandle SaveStateChanged;
    bool bObservedSaveSuccess=false;
    /** Shared row for each group heading and its actions. The two device marks stay in the same columns. */
    UPROPERTY(EditDefaultsOnly, Category="Controls")
    TSubclassOf<UMythicBindingRow> RowClass;

    /** Choose one mark per binding. An ability slot keeps this mark when its contents change. */
    UPROPERTY(EditDefaultsOnly, Category="Controls")
    TMap<EMythicControl, FSlateBrush> ActionPrints;

    /** Seconds (0.2 to 2) to cancel controller recording with Back. Increase this for a slower ring
     * and more time to release Back and use it as a binding instead. */
    UPROPERTY(EditDefaultsOnly, Category = "Controls", meta = (ClampMin = "0.2", ClampMax = "2.0", Units = "s"))
    float CancelSeconds = 0.46f;

    TWeakObjectPtr<UMythicBindingKey> LastKey;
    TWeakObjectPtr<UCommonButtonBase> LastCommand;
    FText SaveStatus;
    UPROPERTY(Transient) FUserWidgetPool RowPool{*this};
    TArray<FText> BindingSections;
    TArray<TWeakObjectPtr<UMythicBindingRow>> Headings;
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicBindingRow>> Rows;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<class UHorizontalBox> DeviceLegend;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UScrollBox> ReadingScroll;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UVerticalBox> OtherSettings;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UVerticalBox> BindingList;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UScrollBox> ReviewScroll;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> PadDevice;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> KeysDevice;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> ReviewTitle;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> CurrentKey;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicControlGlyph> ProposedKey;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UImage> Waiting;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UCommonTextBlock> Status;

    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicJourneyButton> Retry;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicJourneyButton> Confirm;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicJourneyButton> Cancel;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicJourneyButton> Reset;
    FKey Original;
    FKey PendingBack;
    double BackPressedAt = 0.0;
    // The player can use either device to edit either column.
    bool bSelectedWithGamepad = false;
    bool bLastPad = false;
    FText ReviewIssue;
    EMythicControl CaptureControl=EMythicControl::Count;
    EMythicControl Conflict=EMythicControl::Count;
    FKey Candidate;
    TSet<FKey> IgnoreUntilRelease;
    // Every consumed down retains its repeat/up until review can safely accept a fresh press.
    TSet<FKey> CaptureConsumedDowns;
    bool IsCaptureReviewReady() const { return !bCancelCaptureQueued && Candidate.IsValid() && bCandidateReleased && CaptureConsumedDowns.IsEmpty(); }
    bool bCaptureGamepad=false;
    bool bCandidateReleased=false;
    bool bCancelCaptureQueued=false;
};
