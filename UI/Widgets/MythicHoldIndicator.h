#pragma once

#include "CoreMinimal.h"

struct FSlateFontInfo;
class UCommonActionWidget;
class UOverlay;
class UTextBlock;
class UWidget;
class UWidgetTree;

/** CommonUI owns the bound key. The same rim shows a tap, a timed press or continuous guard. */
struct FMythicActionRim {
    static void Attach(UCommonActionWidget &Glyph);
    static void BindNavigation(UCommonActionWidget &Choose, UCommonActionWidget &Back);
    static void SetGesture(UCommonActionWidget &Glyph, bool bSustained);
    static void Fill(UCommonActionWidget &Glyph, const UWidget &Source, float Progress, float Seconds);
};

/** The rim stays in place while the same button changes from starting an action to cancelling it. */
struct FMythicHoldWord {
    void Show(UTextBlock &Widget, const FText &Verb, bool bCanCancel);

private:
    FText LastVerb;
    bool bCancelling = false;
};

/** Keeps the active verb, binding, progress and rejection on the same action. */
class FMythicHoldIndicator {
public:
    /** Wraps the glyph and label in their authored order before Slate builds. */
    void Attach(UWidgetTree &Tree, UCommonActionWidget &Glyph, UTextBlock &Label,
                bool bSupportsFailure = false);
    FMythicHoldWord Word;
    void SetRequiresHold(bool bRequired);
    void SetProgress(float Percent, float FillDurationSeconds = 0.0f);
    void SetVisible(bool bVisible);
    void SetPromptPadding(bool bVisible);
    void SetLabelFont(const FSlateFontInfo &Font);
    void SetFailureText(const FText &Reason);
    void SetFailurePresentation(float TextOpacity, float Rise, float FlashOpacity, float Nudge = 0.0f);

private:
    TWeakObjectPtr<UOverlay> Body;
    TWeakObjectPtr<UWidget> Content;
    TWeakObjectPtr<UCommonActionWidget> Symbol;
    TWeakObjectPtr<UTextBlock> Verb;
    TWeakObjectPtr<UTextBlock> FailureText;
    bool bRequiresHold = false;
};
