#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Stats/MythicStat.h"
#include "MythicAbilityHudWidget.generated.h"

enum class EMythicSkillRefusal : uint8;
class UCommonTextBlock;
class UHorizontalBox;
class USizeBox;
class UMythicControlsComponent;
class UMythicControlGlyph;
class UMythicQuickUseHudCell;
class UMythicSkillComponent;
class UMythicCombatComponent;

/** Owner-only ability readouts. Displays current input mappings and never consumes gameplay input. */
UCLASS(BlueprintType,Blueprintable)
class MYTHIC_API UMythicAbilityHudWidget : public UUserWidget {
    GENERATED_BODY()
public:
    UMythicAbilityHudWidget(const FObjectInitializer& Initializer);
    UFUNCTION(BlueprintCallable,Category="Mythic|HUD") bool BindToLocalPlayer();
protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> PreparedSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> RefusalLine;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> RefusalText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> AbilityRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicQuickUseHudCell> Remedy;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> CameraAdjustmentHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> ZoomOut;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> ZoomIn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> FinishCamera;

    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicCombatHudTest;
#endif
    void BuildCells();
    void Unbind();
    void RetryBinding();
    void BindController(APlayerController* Controller);
    void HandleOwnerChanged();
    void HandleCameraAdjustmentChanged(bool bOpen);
    UFUNCTION() void QueueRefresh();
    UFUNCTION() void HandlePawnChanged(APawn* OldPawn,APawn* NewPawn);
    void Refresh();
    void AdvanceCooldowns();
    void HandleVitalCostChange();
    void HandlePress(int32 Index, const class UMythicSkillDefinition *Skill, EMythicSkillRefusal Reason);
    void ClearRefusal();
    FTimerHandle RefusalTimer;
    int32 RefusedSlot = INDEX_NONE;
    uint32 RefusedBinding = 0;
    EMythicSkillRefusal Refusal{};
    uint64 CostDeadlineHandle = 0;
    double CostDeadline = 0.;
    void HandleTagChanged(FGameplayTag,int32);
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicQuickUseHudCell>> Cells;
    TWeakObjectPtr<UMythicSkillComponent> Skills;
    TWeakObjectPtr<UMythicCombatComponent> ASC;
    TWeakObjectPtr<APlayerController> BoundController;
    FDelegateHandle TagsChanged,ProjectionChanged;
    FDelegateHandle OwnerChanged;
    FDelegateHandle CameraAdjustmentChanged;
    TWeakObjectPtr<UMythicControlsComponent> BoundControls;
    FTimerHandle BindRetry,RefreshTimer,CooldownTimer;
    int32 BindAttempts=0;
    bool bConstructed=false;
    bool bRefreshQueued=false;
};
