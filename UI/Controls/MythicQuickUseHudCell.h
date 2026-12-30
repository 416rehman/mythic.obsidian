#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Input/MythicControlsSettings.h"
#include "Input/MythicQuickUseComponent.h"
#include "MassAbilityCooldown.h"
#include "MythicQuickUseHudCell.generated.h"

class UImage;
class UCommonTextBlock;
class UMythicControlGlyph;
class UMythicIllustration;
class UMythicSkillDefinition;
class USizeBox;

/** One authored action well. Only the remedy listens to inventory changes. */
UCLASS(meta=(DisableNativeTick))
class MYTHIC_API UMythicQuickUseHudCell : public UUserWidget {
    GENERATED_BODY()
public:
    void InitializePurpose(EMythicControl Control);
    void ShowSkill(UMythicSkillDefinition *Skill, bool bAvailable, bool bActive, bool bNeedsCost = false);
    bool Respond(const UMythicSkillDefinition *Skill, bool bAccepted);
    void SetCountdown(int32 Seconds, float Progress);
    static FText StockLabel(int32 Quantity);
    FMassAbilityCooldown Cooldown;

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

private:
    void Refresh();
    void ClearDefinition();
    void ResolveSelectedDefinition();

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> Well;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicIllustration> Illustration;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Stock;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> ControlHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Sweep;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Countdown;
    UPROPERTY(Transient, meta = (BindWidgetAnim)) TObjectPtr<class UWidgetAnimation> Refuse;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Activation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> CostMark;

    /** Scalar on the cooldown sweep, from zero at cast to one when the action is ready. */
    UPROPERTY(EditDefaultsOnly, Category = "Cooldown") FName ProgressParameter;

    TWeakObjectPtr<UMythicQuickUseComponent> QuickUse;
    TWeakObjectPtr<UMythicSkillDefinition> ShownSkill;
    FMythicQuickUseKey ShownKey;
    TSharedPtr<struct FStreamableHandle> DefinitionLoad;
    FDelegateHandle EntriesChanged;
    bool bHealing = false;
    int32 ShownSeconds = INDEX_NONE;
};
