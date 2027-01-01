// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "FieldNotificationId.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "MythicPlayerStatusWidget.generated.h"

class UImage;
class UMaterialInstanceDynamic;
class UMythicPlayerStatusViewModel;
class UMythicRuneHudCellWidget;
class UMythicControlGlyph;
class UMythicCombatUtilityComponent;

/** The damage RPC and the replicated resource sample may arrive in either order. */
struct FMythicWardBreak {
    void Announce() { bPending = true; }
    void Observe(float Fraction) {
        if (bPending && Fraction <= 0.f) {
            bBroken = true;
            bPending = false;
        }
        if (Fraction > 0.f) bBroken = false;
    }
    bool IsBroken() const { return bBroken; }

private:
    bool bPending = false;
    bool bBroken = false;
};

USTRUCT()
struct FMythicVitalBar {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UImage> Image;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> Material;

    float Target = 1.0f;
    float Chip = 1.0f;
    int32 PresentedValue = INDEX_NONE;
    int32 PresentedMaximum = INDEX_NONE;
    bool bWarning = false;

    /** The fraction can stay fixed while gear changes both numbers. */
    bool UpdateReading(float Current, float Maximum = 0.f, bool bWarn = false);

    float HitFlash = 0.0f;
    float HealGlow = 0.0f;

    /** Bend the feather or part the shield without displacing the liquid level. */
    float Strain = 0.f;
    bool StepStrain(bool bSpent, float DeltaSeconds, bool bInstant);
};

UCLASS()
class MYTHIC_API UMythicPlayerStatusWidget : public UUserWidget {
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintPure, Category = "Mythic|HUD")
    UMythicPlayerStatusViewModel *GetStatusViewModel() const { return ViewModel; }

    UFUNCTION(BlueprintCallable, Category = "Mythic|HUD")
    bool BindToLocalPlayer();

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    void RefreshSalience();

    class UMythicHUDLayout *FindHUDLayout();

    /** Below this fraction a vital is worth interrupting for, not just glancing at. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float UrgentVitalFraction = 0.35f;

    /** Seconds to read a change in vitals before the view clears. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "0.0", Units = "s"))
    float RecoveryHoldSeconds = 2.f;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> HealthBar;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> StaminaBar;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> ShieldBar;

    /** Numbers printed over the bars. A bar alone tells you a ratio; a player wants the actual figure. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<class UCommonTextBlock> Txt_Health;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<class UCommonTextBlock> Txt_Stamina;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<class UCommonTextBlock> Txt_Shield;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UWidget> ShieldGroup;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor HealthStart = FLinearColor(.61f, .047f, .018f);

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor StaminaStart = FLinearColor(.91f, .39f, .051f);

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor ShieldStart = FLinearColor(.97f, .85f, .64f);

    /** Light over restored health. A brighter tint makes healing easier to distinguish from lost health. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Colours")
    FLinearColor Recovery = FLinearColor(.43f, .84f, .22f);

    /** First status badge. Additional badges inherit its Blueprint class and spacing. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneHudCellWidget> StatusCell;

    /**
     * One pooled cell per rune socket, authored in the Blueprint and re-texted here. A socket with nothing to show
     * collapses its cell; the row collapses when every socket is quiet.
     */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneHudCellWidget> RuneCell_0;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneHudCellWidget> RuneCell_1;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneHudCellWidget> RuneCell_2;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicRuneHudCellWidget> RuneCell_3;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UWidget> RuneRow;

    /** How fast the delayed-damage chip catches up, in bar fractions per second. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "0.05"))
    float ChipDrainPerSecond = 0.55f;

    /** Beat before the chip starts draining, so the player sees the hit land. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "0.0"))
    float ChipHoldSeconds = 0.12f;

    /** How fast the hit flash fades. A hit should read instantly and be gone before the next one. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Gauge", meta = (ClampMin = "0.1"))
    float HitFlashDecayPerSecond = 4.5f;

    /** How fast the heal glow fades. Slower than a hit — healing is a relief, not an alarm. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Gauge", meta = (ClampMin = "0.1"))
    float HealGlowDecayPerSecond = 5.56f;

    /** Ignore tiny regeneration increments when lighting the recovered portion. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD|Gauge", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HealGlowMinJump = 0.06f;

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|HUD")
    void OnHealthDamaged(float Delta, float NewPercent);

private:
    void HandleFieldChanged(UObject *Object, UE::FieldNotification::FFieldId FieldId);
    void RefreshAll();

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> VitalsStack;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> RescueRow;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> DownMark;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> DeathMark;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> LifeWord;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> RescueTime;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> RescueActions;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicControlGlyph> HelpButton;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> HelpReceipt;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> HelpWord;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicControlGlyph> GiveInButton;
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> GiveInWord;

    UFUNCTION()
    void RefreshHelp();
    void UpdateHelp(float Progress, bool bFirst);
    void ShowHelp();
    TWeakObjectPtr<UMythicCombatUtilityComponent> Signals;
    TWeakObjectPtr<class UMythicControlsComponent> RescueInput;
    FDelegateHandle GiveInHandle;
    FMythicHoldWord GiveInLabel;
    void ShowGiveInProgress(float Progress, float Duration);
    enum class EHelp { Available, Sent, InProgress };
    EHelp Help = EHelp::Available;

    UFUNCTION()
    void FollowPawn(APawn *OldBody, APawn *NewBody);
    void RefreshLife();
    void ShowLife();
    void ProjectRescue();
    TWeakObjectPtr<class UMythicLifeComponent> Life;
    double NextBeat = 0.;
    double LastBeat = 0.;
    int32 SecondsShown = INDEX_NONE;
    bool bFallen = false;
    bool bDowned = false;
    void RefreshBars();
    void RetryBind();

    UFUNCTION()
    void HandleHealthDamaged(float Delta, float NewPercent);

    void InitBar(FMythicVitalBar &Bar, UImage *Image);
    void RefreshVitalColours();
    void SetBarPercent(FMythicVitalBar &Bar, float Percent);

    bool bUpdatingProjection = false;
    void TickChip(float DeltaSeconds);
    void SetChipTicking(bool bEnabled);
    void UpdateProjectionTimer();
    bool bAnimatingBars = false;
    bool bLowHealth = false;
    bool bShowingWard = false;
    bool bReducedMotion = false;
    FMythicWardBreak Ward;
    FTimerHandle WardTimer;
    void AnnounceBreak();
    void ClearBreak();
    void RefreshWard();
    void UpdateReadouts();
    bool bShowStaminaNumber = false;
    bool bActiveRune = false;

    bool DecayStates(FMythicVitalBar &Bar, float DeltaSeconds);

    void RefreshStatusBadges();
    void PrepareStatusBadges();

    UPROPERTY(Transient)
    FUserWidgetPool StatusPool{*this};

    bool bStatusesShown = false;

    void RefreshRuneBadges();
    void TickRunes();
    void SetRuneTicking(bool bEnabled);
    UMythicRuneHudCellWidget *RuneCell(int32 SlotIndex) const;

    UPROPERTY()
    TObjectPtr<UMythicPlayerStatusViewModel> ViewModel;

    UPROPERTY()
    FMythicVitalBar Health;
    UPROPERTY()
    FMythicVitalBar Stamina;
    UPROPERTY()
    FMythicVitalBar Shield;

    FTimerHandle BindRetryTimer;
    FTimerHandle ChipTimer;
    FTimerHandle RuneTimer;
    FTimerHandle RecoveryTimer;
    float ChipHoldRemaining = 0.0f;
    int32 BindAttempts = 0;

    UPROPERTY(Transient)
    TWeakObjectPtr<class UMythicHUDLayout> HUDLayout;
};
