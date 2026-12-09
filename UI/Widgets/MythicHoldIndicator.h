#pragma once

#include "CoreMinimal.h"

struct FSlateFontInfo;
class UCommonActionWidget;
class UImage;
class UOverlay;
class UProgressBar;
class UTextBlock;
class UWidget;
class UWidgetTree;

/** Adds a hold label and a filling background around a CommonUI action. */
class FMythicHoldIndicator {
public:
    /** Wraps the glyph and label in their authored order before Slate builds. */
    void Attach(UWidgetTree &Tree, UCommonActionWidget &Glyph, UTextBlock &Label,
                bool bSupportsFailure = false);
    void SetRequiresHold(bool bRequired);
    void SetProgress(float Percent, float FillDurationSeconds = 0.0f);
    void SetVisible(bool bVisible);
    void SetRestingBackgroundVisible(bool bVisible);
    void SetLabelFont(const FSlateFontInfo &Font);
    void SetFailureText(const FText &Reason);
    void SetFailurePresentation(float TextOpacity, float Rise, float FlashOpacity, float Nudge = 0.0f);

private:
    void RefreshBackground();
    void RefreshVisibility();

    TWeakObjectPtr<UOverlay> Body;
    TWeakObjectPtr<UWidget> Content;
    TWeakObjectPtr<UTextBlock> Caption;
    TWeakObjectPtr<UProgressBar> ProgressBar;
    TWeakObjectPtr<UImage> FailureFlash;
    TWeakObjectPtr<UTextBlock> FailureText;
    bool bRequiresHold = false;
    bool bRestingBackgroundVisible = true;
};
