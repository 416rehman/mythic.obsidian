
#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "MythicSettingRowBase.generated.h"

class UCommonTextBlock;
class UButton;
class UEditableTextBox;
class UImage;
class UStackBox;
class UMythicSettingsScreenBase;
class UMythicSettingAccess;

/** Temporary values can move a live model without staging a preference. */
DECLARE_DELEGATE_TwoParams(FMythicNumberSample, float /*Value*/, bool /*bCommit*/);

/** One focus target for a setting. Its Widget Blueprint owns the layout, art and pointer controls. */
UCLASS(Abstract, Blueprintable)
class MYTHIC_API UMythicSettingRowBase : public UCommonUserWidget {
    GENERATED_BODY()

public:
    /** Re-reads the live value and tells the Blueprint to redraw. Used after Restore Defaults. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void Redraw();

    void SetLocalSlider(const FMythicSettingDefinition& Field, float Value, float Original, FMythicNumberSample Changed);
    FSimpleDelegate OnLocalFocus;
    TDelegate<bool()> CanFollowPointer;

    /** Cancel the current numeric edit while preserving the other staged settings. */
    bool CancelNumberEdit();
    UWidget *FocusedNumber() const;

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void ApplyFocusVisuals(bool bFocused);

    void FollowPointer(const FPointerEvent &Event);

    UFUNCTION()
    void HandleStepDown();

    UFUNCTION()
    void HandleStepUp();

    UFUNCTION()
    void HandleSwitchClicked();

    UFUNCTION()
    void RefreshControl();

    UFUNCTION()
    void HandleValueTyped(const FText &Text, ETextCommit::Type CommitType);

    bool bHovered = false;

    /** A compact row can apply a local preference as soon as its input is committed. */
    FSimpleDelegate OnAdjustment;
    FSimpleDelegate OnOptionsChanged;
    void Nudge(int32 Delta, int32 Repeats = 0);

    /** Leave room for the live view by placing the control below the label. */
    void StackForPreview();
#if WITH_EDITOR
    void PreviewSetting(const FMythicSettingDefinition &Field, bool bFocused);
#endif

    /** Offer search and direct selection when repeated steps would be slow. */
    UPROPERTY(EditDefaultsOnly, Category = "Setting")
    TSubclassOf<class UMythicValuePicker> PickerClass;

    /** Minimum number of choices that open the searchable list. Raise it to step through more choices in place. */
    UPROPERTY(EditDefaultsOnly, Category = "Setting", meta = (ClampMin = "3"))
    int32 ListThreshold = 8;

    /** Accept on the row: flips a toggle, advances a select, fires an action. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void ActivateRow();

    /** Hands this row the setting it represents. Calls OnDefinitionSet so the Blueprint can redraw. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetDefinition(const FMythicSettingDefinition &InDefinition, UMythicSettingsScreenBase *InScreen,
                       UMythicSettingAccess *InDraft);

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    const FMythicSettingDefinition &GetDefinition() const { return Definition; }

    /** The row's label. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    FText GetLabel() const { return Definition.Label; }

    /** The value as the player should read it, already formatted. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    FText GetValueText() const;

    /** 0..1 across the authored range, for a slider's fill. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    float GetNormalisedValue() const;

    /** Labels of every option this machine can actually use, in order. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TArray<FText> GetOptionLabels() const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetOptionIndex() const;

    /** False when a requirement is unmet: the row shows its value but refuses input. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool IsAvailable() const;

    /** True when the value differs from its authored default, so the row can mark itself. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool IsChangedFromDefault() const;

    /** Steps a Select by Delta, clamped. Left and right on a stick land here. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void StepOption(int32 Delta);

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetOptionIndex(int32 Index);

    /** Commits a slider position, 0..1 across the authored range. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetNormalisedValue(float Normalised);

    /** Returns just this row to its authored default. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void ResetToDefault();

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnDefinitionSet();

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnValueChanged();

    /** Draw the focus state. The Blueprint owns what focus looks like; this class only reports it. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnFocusChanged(bool bFocused);

    /** A row the player cannot act on: an action fired, or a keybind waiting for a key. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnActionTriggered();

protected:
#if WITH_EDITORONLY_DATA
    /** Example from the live catalogue for a row opened on its own in the Designer. */
    UPROPERTY(EditDefaultsOnly, Category = "Designer")
    TObjectPtr<UMythicSettingsCatalog> PreviewCatalog;
#endif
#if WITH_EDITOR
    virtual void NativePreConstruct() override;
#endif
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent &Event) override;
    virtual FReply NativeOnFocusReceived(const FGeometry &Geo, const FFocusEvent &Event) override;
    virtual void NativeOnFocusLost(const FFocusEvent &Event) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual FReply NativeOnKeyDown(const FGeometry &Geo, const FKeyEvent &Event) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry &Geo, const FPointerEvent &Event) override;
    virtual void NativeOnMouseEnter(const FGeometry &Geo, const FPointerEvent &Event) override;
    virtual void NativeOnMouseLeave(const FPointerEvent &Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry &Geo, const FPointerEvent &Event) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry &Geo, const FPointerEvent &Event) override;

    /**
     * The Blueprint owns the tree, the art and the animation; these are only where the values land.
     * All optional, so a row kind that has no value cell or no switch simply leaves it unbound.
     */
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UStackBox> FieldLayout;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<class UUniformGridPanel> PaletteGuide;

    friend class FMythicPalettePreviewTest;
    friend class FMythicAppearanceLayoutTest;

    /** Widget for one sample in the colour preview. It shows a combat symbol or an item slot above its name. */
    UPROPERTY(EditDefaultsOnly, Category = "Signals")
    TSubclassOf<class UMythicSignalSample> SignalExampleClass;

    UPROPERTY(Transient) FUserWidgetPool SamplePool{*this};
    int32 LastPalette = INDEX_NONE;

    void ReleaseSamples();

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Text_Label;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> FieldMark;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Text_Value;

    /** A small stud stays in its margin until the player applies or undoes this edit. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Pending;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_FocusBar;

    /** Each arrow has its own press, hover and limit state. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Left;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Right;

    /** The choice face responds independently of its directional buttons. */
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> OptionFace;

    /** Live position of the switch or slider fill. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Track;

    /** The size of the handle sets the exact physical travel of the slider. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Knob;

    /**
     * Hit areas, one per thing a player can actually press.
     *
     * The row itself only SELECTS. Pressing anywhere on a row to change its value means you cannot rest a
     * cursor on a setting to read what it does without altering it, and it leaves the two chevrons as
     * decoration rather than the controls they look like.
     */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UButton> Btn_Left;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UButton> Btn_Right;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UButton> Btn_Switch;

    /** The name between the two arrows accepts the same action as the controller. */
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> Btn_Value;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> ReadOnlyMark;

    /** TrackBox includes the comfortable grab area above and below the line. */
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class USizeBox> TrackBox;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> BeforeKnob;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> AfterKnob;

    FUIActionBindingHandle Accept;
    TOptional<uint32> DragPointer;
    int32 RepeatedSteps = 0;
    void ReleaseAccept();
    void PositionKnob(float Alpha, bool bEnabled);
    void PreviewNormalised(float Alpha);
    TOptional<float> TrackAlphaAt(const FPointerEvent &Event) const;

    /** Reads as plain text until clicked, then accepts a typed number. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UEditableTextBox> Edit_Value;

    bool bRowFocused = false;
    float FocusTime = -20.f;
    float ActivationTime = -20.f;
    void PaintControl(UImage *Mark, const UButton *Button, float Value, bool bEnabled) const;

    /** Opacity for unavailable steppers and sliders. The label and value stay legible. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FLinearColor UnavailableTint = FLinearColor(1.0f, 1.0f, 1.0f, 0.35f);

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Settings")
    FMythicSettingDefinition Definition;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Settings")
    TWeakObjectPtr<UMythicSettingsScreenBase> Screen;

    UPROPERTY(Transient)
    TObjectPtr<UMythicSettingAccess> Draft;

    struct FLocalNumber {
        float Value;
        float Original;
        FMythicNumberSample Sample;
    };
    TOptional<FLocalNumber> Local;
    float ReadNumber() const;
    void WriteNumber(float Value);
    void EndDrag();

    /** Tells the screen a staged change is waiting, and redraws this row. */
    void NotifyChanged();

    /** Pushes label, value and control state into whichever of the bound widgets exist. */
    void PushToWidgets();
};
