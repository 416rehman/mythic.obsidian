#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "World/Harvesting/MythicHarvestFocusComponent.h"

#include "MythicHarvestPromptWidget.generated.h"

class UImage;
class UCommonActionWidget;
class UTextBlock;

/**
 * World-anchored one-line answer to "can I harvest this". The focus component has already resolved tool-slot
 * occupancy, so this widget only renders the decision it was handed and never inspects inventory itself.
 */
UCLASS(Abstract)
class MYTHIC_API UMythicHarvestPromptWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Show the resolved action. Lost focus retires the picture without keeping a usable action. */
    UFUNCTION(BlueprintCallable, Category = "Harvest|Prompt")
    void SetFocusPresentation(const FMythicHarvestFocusPresentation &InFocus);

    void Retire(FSimpleDelegate WhenHidden = {});
    bool TryPlayUnavailableFeedback();
    void ResetUnavailableFeedback();

protected:
    virtual void NativeDestruct() override;

    /** Required label carrying the component-formatted line, e.g. "Requires Axe" or "Chop Oak". */
    UPROPERTY(BlueprintReadOnly, Category = "Harvest|Prompt", meta = (BindWidget))
    TObjectPtr<UTextBlock> PromptLabel;

    /** Live primary input for a reachable action, including automatic tool equip. */
    UPROPERTY(BlueprintReadOnly, Category = "Harvest|Prompt", meta = (BindWidget))
    TObjectPtr<UCommonActionWidget> PrimaryGlyph;

    /** A missing or broken tool takes the place of the action glyph. */
    UPROPERTY(BlueprintReadOnly, Category = "Harvest|Prompt", meta = (BindWidgetOptional))
    TObjectPtr<UImage> ToolIcon;

    /** Fires after the native fields are applied so Blueprint may restyle per availability without re-deriving it. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Harvest|Prompt")
    void OnFocusPresentationChanged(const FMythicHarvestFocusPresentation &Focus);

private:
    void UpdateUnavailableFeedback(const struct FMythicRefusalFrame &Frame);

    TOptional<FVector2D> RestingTranslation;
    bool bShowingUnavailable = false;
};
