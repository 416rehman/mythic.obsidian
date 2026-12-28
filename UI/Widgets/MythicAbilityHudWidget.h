#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "MassAbilityCooldown.h"
#include "Stats/MythicStat.h"
#include "MythicAbilityHudWidget.generated.h"

class UImage;
class UHorizontalBox;
class UMythicControlsComponent;
class UMythicControlGlyph;
class UCommonTextBlock;
class UMaterialInstanceDynamic;
class UMythicSkillComponent;
class UMythicSkillDefinition;
class UMythicCombatComponent;
struct FStreamableHandle;

USTRUCT()
struct FMythicAbilityHudCell {
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UImage> Icon;
    UPROPERTY() TObjectPtr<UImage> Sweep;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SweepMaterial;
    UPROPERTY() TObjectPtr<UCommonTextBlock> Countdown;
    UPROPERTY() TObjectPtr<UWidget> Root;
    UPROPERTY() TObjectPtr<UImage> Plate;
    UPROPERTY() TObjectPtr<UMythicSkillDefinition> Definition;
    FSoftObjectPath IconPath;
    TSharedPtr<FStreamableHandle> IconLoad;
    FMassAbilityCooldown Cooldown;
    int32 ShownSeconds=INDEX_NONE;
    uint32 IconRevision=0;
};

/** Owner-only ability readouts. Displays current input mappings and never consumes gameplay input. */
UCLASS(BlueprintType,Blueprintable)
class MYTHIC_API UMythicAbilityHudWidget : public UUserWidget {
    GENERATED_BODY()
public:
    UMythicAbilityHudWidget(const FObjectInitializer& Initializer);
    UFUNCTION(BlueprintCallable,Category="Mythic|HUD") bool BindToLocalPlayer();
protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> AbilityRow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> CameraAdjustmentHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> ZoomOut;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> ZoomIn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicControlGlyph> FinishCamera;

    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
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
    uint64 CostDeadlineHandle = 0;
    double CostDeadline = 0.;
    void RefreshIcon(int32 Index,const FSoftObjectPath& Path);
    void HandleTagChanged(FGameplayTag,int32);
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);
    UPROPERTY(Transient) TArray<FMythicAbilityHudCell> Cells;
    UPROPERTY(Transient) FSlateBrush SlotPlate;
    UPROPERTY(Transient) FSlateBrush LockedPlate;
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
