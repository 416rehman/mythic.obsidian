// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Input/CommonBoundActionButton.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "MythicBoundActionButton.generated.h"

class UCommonActionWidget;
class UInputAction;
class UMythicContainerMenuWidget;
enum class EMythicControl : uint8;

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicBoundActionButton : public UCommonBoundActionButton {
    GENERATED_BODY()

public:
    UMythicBoundActionButton(const FObjectInitializer &ObjectInitializer);

    virtual void SetRepresentedAction(FUIActionBindingHandle InBindingHandle) override;

    /** Returns whether represented CommonUI hold mappings authoritatively drive this button's hold behavior. */
    bool IsRepresentedHoldLinked() const {
        return bLinkRequiresHoldToBindingHold;
    }

    /**
     * Overrides the represented action's display name without changing the binding or its device glyph.
     * Use this for contextual verbs such as Back becoming Cancel Changes while a transaction is dirty.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Input")
    void SetLabelOverride(const FText &InLabel);

    /** Keeps the key in place when a reversible action changes its label. Empty releases the space. */
    void FitAlternateLabel(const FText &Alternate);

    /** Returns the button to the localized display name supplied by its represented action. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Input")
    void ClearLabelOverride();

    /**
     * Prompt-only entries are decorative action-bar legends and cannot take focus. Interactive entries
     * are real buttons that support mouse, keyboard and gamepad focus while retaining the same shortcut.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Input")
    void SetActionBarPromptOnly(bool bInPromptOnly);
    void SetPrimaryVerb(bool bPrimary);
    void SetRoutedHover(TOptional<bool> Inside);

    /** Shows the current device glyph for an Enhanced Input action without creating a second UI binding. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Input")
    void SetGlyphEnhancedAction(const UInputAction *InAction);

    /** Displays a gameplay binding owned by the player controls. */
    void SetGlyphGameplayControl(EMythicControl Control);
    void SetGameplayRequiresHold(bool bInRequiresHold);
    void SetGameplayHoldProgress(float Progress, float FillDurationSeconds);

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeDestruct() override;
    virtual void UpdateInputActionWidget() override;
    virtual void UpdateHoldData(ECommonInputType CurrentInputType) override;
    virtual void NativeOnActionProgress(float HeldPercent) override;
    virtual void NativeOnActionComplete() override;
    virtual void NativeOnPressed() override;
    virtual void NativeOnClicked() override;
    virtual void NativeOnReleased() override;
    virtual void NativeOnCurrentTextStyleChanged() override;
    virtual bool NativeOnHoldProgressRollback(float DeltaTime) override;

    /** Optional: a button that only wants a label simply leaves this out. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonActionWidget> Glyph;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<class UMythicButtonFeedback> ChoiceLight;

    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UMythicGoldAmount> ActionCost;

    /** True for compact global prompts; false for buttons placed inside a screen's interactive footer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mythic|Input")
    bool bActionBarPromptOnly = true;

    /** The local action that performs the main task when a page supplies its own bindings. */
    UPROPERTY(EditAnywhere, Category = "Mythic|Input")
    bool bPrimaryVerb = false;

    /** Typeface for the page's primary action and CommonUI confirm binding. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Input")
    TSubclassOf<class UCommonTextStyle> PrimaryStyle;

    /** Typeface for secondary actions and back. Keep verbs close to the size of their keys. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Input")
    TSubclassOf<class UCommonTextStyle> SecondaryStyle;

private:
    void RefreshInteractionMode();
    void RefreshGlyph();
    void RefreshHoldIndicator();
    void RefreshBarLabel();
    void RefreshLegend();
    void RefreshVerbStyle();
    void StopWatchingBar();
    FDelegateHandle BarChanged;
    bool bWaitingForReceipt = false;

    FUIActionBindingHandle MythicBindingHandle;
    const UMythicContainerMenuWidget *GetCounter() const;
    uint32 PressedRevision = 0;
    FMythicHoldIndicator HoldIndicator;

    UPROPERTY(Transient)
    TObjectPtr<const UInputAction> GlyphAction;

    FText LabelOverride;
    bool bHasLabelOverride = false;
    TOptional<bool> GameplayRequiresHold;
};
