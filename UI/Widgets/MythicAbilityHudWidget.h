#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "MassAbilityCooldown.h"
#include "AttributeSet.h"
#include "MythicAbilityHudWidget.generated.h"

class UImage;
class UHorizontalBox;
class UMythicControlsComponent;
class UMythicInventoryComponent;
class UBorder;
class UCommonTextBlock;
class UMaterialInstanceDynamic;
class UMythicSkillComponent;
class UMythicSkillDefinition;
class UMythicAbilitySystemComponent;
struct FStreamableHandle;
struct FOnAttributeChangeData;

USTRUCT()
struct FMythicAbilityHudCell {
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UImage> Icon;
    UPROPERTY() TObjectPtr<UImage> Sweep;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SweepMaterial;
    UPROPERTY() TObjectPtr<UCommonTextBlock> Countdown;
    UPROPERTY() TObjectPtr<UCommonTextBlock> State;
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
    void HandleEquipmentChanged();
    void RefreshSecondary(bool bAcceptsInput);
    UFUNCTION() void QueueRefresh();
    UFUNCTION() void HandlePawnChanged(APawn* OldPawn,APawn* NewPawn);
    void Refresh();
    void AdvanceCooldowns();
    void HandleVitalCostChange();
    uint64 CostDeadlineHandle = 0;
    double CostDeadline = 0.;
    void RefreshIcon(int32 Index,const FSoftObjectPath& Path);
    void HandleTagChanged(FGameplayTag,int32);
    void HandleAttributeChanged(const FOnAttributeChangeData&);
    UPROPERTY(Transient) TArray<FMythicAbilityHudCell> Cells;
    UPROPERTY(Transient) FSlateBrush SlotPlate;
    UPROPERTY(Transient) FSlateBrush LockedPlate;
    TWeakObjectPtr<UMythicSkillComponent> Skills;
    TWeakObjectPtr<UMythicAbilitySystemComponent> ASC;
    TWeakObjectPtr<APlayerController> BoundController;
    FDelegateHandle TagsChanged,ProjectionChanged;
    FDelegateHandle OwnerChanged;
    FDelegateHandle CameraAdjustmentChanged;
    TWeakObjectPtr<UMythicControlsComponent> BoundControls;
    UPROPERTY(Transient) TObjectPtr<UHorizontalBox> CameraAdjustmentHint;
    UPROPERTY(Transient) TObjectPtr<UBorder> SecondaryHint;
    UPROPERTY(Transient) TObjectPtr<UCommonTextBlock> SecondaryLabel;
    TWeakObjectPtr<UMythicInventoryComponent> Equipment;
    FDelegateHandle EquipmentChanged;
    enum class ESecondary : uint8 { None, Heavy, Guard };
    ESecondary Secondary = ESecondary::None;
    bool bEquipmentChanged = false;
    TArray<TPair<FGameplayAttribute,FDelegateHandle>> AttributeListeners;
    FTimerHandle BindRetry,RefreshTimer,CooldownTimer;
    int32 BindAttempts=0;
    bool bConstructed=false;
    bool bRefreshQueued=false;
};
