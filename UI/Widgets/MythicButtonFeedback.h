// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/Widgets/MythicClothImage.h"
#include "UI/MythicUIKit.h"
#include "MythicButtonFeedback.generated.h"

class UCommonButtonBase;
class UCommonTextBlock;

/** Place behind a CommonUI button's content. Its material tracks focus, hover, selection and activation separately. */
UCLASS()
class MYTHIC_API UMythicButtonFeedback : public UMythicClothImage {
    GENERATED_BODY()

public:
    /** Use Silent when a transaction or layer owns this button's response. */
    UPROPERTY(EditAnywhere, Category = "Button")
    EMythicInterfaceSound ActivationSound = EMythicInterfaceSound::Accept;

    /** Keep the mark on the selected tab. Hover and focus still change the label's weight and play its cue. */
    UPROPERTY(EditAnywhere, Category = "Button")
    bool bSelectionOnly = false;

    virtual void SynchronizeProperties() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    /** Name of a separate focus image when selection and focus can differ. */
    UPROPERTY(EditAnywhere, Category = "Button")
    FName FocusMark;

    /** Optional CommonTextBlock to brighten with the hovered text style on keyboard and controller focus. */
    UPROPERTY(EditAnywhere, Category = "Button")
    FName ChoiceLabel;

    /** Optional companion print in this button. Its ink responds to the same focus, hover and press as the type. */
    UPROPERTY(EditAnywhere, Category = "Button")
    FName ChoicePicture;

    /** Reapply the visible state when a designer replaces the button style or its availability changes. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Button")
    void RefreshFeedback();

    /** A loading overlay routes physical pointer events before CommonUI can move the cursor. */
    void SetRoutedHover(TOptional<bool> Inside);

private:
    friend class UMythicUIManagerSubsystem;

    void FocusChanged(bool bInFocus);
    void HoverChanged(bool bInHover);
    void PressureChanged(bool bInPress);
    bool AdvancePress(float Step);
    void ApplyPress();
    void SelectionChanged(bool bSelected);
    void Activated();

    TWeakObjectPtr<UCommonButtonBase> OwnerButton;
    TWeakObjectPtr<UWidget> Mark;
    TWeakObjectPtr<UCommonTextBlock> Label;
    TWeakObjectPtr<UMythicClothImage> Picture;
    bool bFocused = false;
    bool bPointerOver = false;
    bool bRouted = false;
    bool bDown = false;
    bool bPressTarget = false;
    float Pressure = 0.f;
    TOptional<FSlateColor> RestingInk;
};
