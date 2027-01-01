// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonActivatableWidget.h"
#include "Engine/TimerHandle.h"
#include "Containers/Ticker.h"
#include "GameUIManagerSubsystem.h"
#include "GameplayTagContainer.h"
#include "Components/SlateWrapperTypes.h"

#include "MythicUIManagerSubsystem.generated.h"

/** A blocked press can move the mark briefly, or cross-fade a reason into its place. */
struct FMythicRefusalFrame {
    float Text = 0.f;
    float Pulse = 0.f;
    float Nudge = 0.f;
    float Rise = 0.f;
    bool bFinished = true;

    static FMythicRefusalFrame At(float Elapsed, bool bExplain);
};

DECLARE_DELEGATE_OneParam(FMythicRefusalResponse, const FMythicRefusalFrame &);

class UMythicButtonFeedback;
class UPrimaryGameLayout;
class UCommonActivatableWidgetContainerBase;
class FSubsystemCollectionBase;
class UObject;

UCLASS()
class UMythicUIManagerSubsystem : public UGameUIManagerSubsystem {
    GENERATED_BODY()

public:
    UMythicUIManagerSubsystem();

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    virtual void NotifyPlayerAdded(UCommonLocalPlayer *NewLocalPlayer) override;
    virtual void NotifyPlayerRemoved(UCommonLocalPlayer *OldLocalPlayer) override;
    virtual void NotifyPlayerDestroyed(UCommonLocalPlayer *Player) override;

    /** Reverses from the current opacity. Leaving content is inert immediately. A new target cancels the old completion. */
    static void Transition(UWidget *Widget, ESlateVisibility Target, FSimpleDelegate Settled = {},
                           float ShownOpacity = 1.f, float RevealDelay = 0.f);

    /** Only buttons moving between rest and full pressure join the running transition clock. */
    static void AnimatePress(UMythicButtonFeedback &Feedback);

    static bool BeginRefusal(UWidget &Owner, bool bExplain, FMythicRefusalResponse Update);
    static void CancelRefusal(UWidget &Owner);

    /** Defers focus work until the next interface frame, including when the world is paused. */
    static void NextFrame(FSimpleDelegate Task);

    /** Drop a pending transition when reusing a pooled renderer with its own placement opacity. */
    static void CancelTransition(UWidget *Widget);

    // Should pushing to modal layer modify the visibility of all other layers?
    UPROPERTY(EditDefaultsOnly, Category = "Mythic UI Manager")
    bool bModalLayerAffectsOtherLayers = false;

    // If this layer has any children, the other layers visibility will be modified.
    UPROPERTY(EditDefaultsOnly, Category = "Mythic UI Manager", meta = (EditCondition = "bModalLayerAffectsOtherLayers"))
    FGameplayTag ModalLayer;

    // Layers to disable when the modal layer is pushed. Only show in BP if above is set to true.
    UPROPERTY(EditDefaultsOnly, Category = "Mythic UI Manager", meta = (EditCondition = "bModalLayerAffectsOtherLayers"))
    FGameplayTagContainer OtherLayers;

    // The visibility property to set all the other layers to when a modal layer is pushed. Only show in BP if above is set to true.
    UPROPERTY(EditDefaultsOnly, Category = "Mythic UI Manager", meta = (EditCondition = "bModalLayerAffectsOtherLayers"))
    ESlateVisibility OtherLayersVisibility = ESlateVisibility::HitTestInvisible;

    // Will set the visibility of Otherlayers to OtherLayersVisibility when ModalLayer has any active widgets.
    UFUNCTION(BlueprintCallable, Category = "Mythic UI Manager")
    void SetModalAffectsOtherLayers(bool bInModalAffectsOtherLayers, FGameplayTag InModalLayer, FGameplayTagContainer InOtherLayers,
                                    ESlateVisibility InOtherLayersVisibility);

    // Add a widget instance to the given layer. This will only work if the layer is registered with the primary layout.
    // Will call the Activate method on the widget instance.
    // To remove the widget, call RemoveWidgetInstanceFromLayer.
    UFUNCTION(BlueprintCallable, Category = "Mythic UI Manager")
    void AddWidgetInstanceToLayer(FGameplayTag LayerName, const APlayerController *Controller, UCommonActivatableWidget *Widget);

    /** Exact-local-player native attachment. Output is set before activation callbacks for scoped cleanup. */
    bool TryAddWidgetInstanceToPlayerLayer(FGameplayTag LayerName, const APlayerController* Controller,
        UCommonActivatableWidget* Widget,TWeakObjectPtr<UCommonActivatableWidgetContainerBase>& AttachedLayer);

    // Remove a widget instance from the given layer. This will only work if the layer is registered with the primary layout.
    // Will call the Deactivate method on the widget instance.
    UFUNCTION(BlueprintCallable, Category = "Mythic UI Manager")
    void RemoveWidgetInstanceFromLayer(FGameplayTag LayerName, const APlayerController *Controller, UCommonActivatableWidget *Widget);

private:
    // Gear can open immediately after travel, before a cold shader finishes loading.
    UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> PortraitMaterial;
    UPROPERTY(Transient) TObjectPtr<class UMythicStatSummaryLibrary> StatSummaries;

#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicFieldIndicatorsTest;
    friend class FMythicFadeTest;
#endif

    struct FTransition {
        float Start = 0.f;
        float End = 0.f;
        float Elapsed = 0.f;
        float Duration = 0.f;
        float StepLimit = 0.f;
        uint64 StartFrame = GFrameCounter;

        void Time(float FullDuration, float Delay, bool bReduced);
        void Advance(float DeltaSeconds);
        ESlateVisibility Target = ESlateVisibility::Collapsed;
        FSimpleDelegate Settled;
    };

    struct FRefusal {
        FMythicRefusalResponse Update;
        bool bExplain;
        float Elapsed = 0.f;
        float NextSample = 0.f;
    };

    TMap<TWeakObjectPtr<UWidget>, FRefusal> Refusals;
    void AdvanceRefusals(float DeltaSeconds);
    void StartTransitions();
    bool AdvanceTransitions(float DeltaSeconds);
    bool StepTransitions(float DeltaSeconds, uint64 Frame);
    TArray<TWeakObjectPtr<UMythicButtonFeedback>, TInlineAllocator<4>> Presses;
    TMap<TWeakObjectPtr<UWidget>, FTransition> Transitions;
    FTSTicker::FDelegateHandle TransitionTick;

    struct FPlayerModalWatch {
        TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Modal;
        TArray<TWeakObjectPtr<UCommonActivatableWidgetContainerBase>> Layers;
        TMap<TWeakObjectPtr<UWidget>, ESlateVisibility> PreviousVisibility;
        FTimerHandle Retry;
        int32 Attempts = 0;
    };

    void OnControllerChanged(UCommonLocalPlayer *Player, APlayerController *Controller);
    void BindModalLayerWatch(TWeakObjectPtr<UCommonLocalPlayer> Player);
    void ClearModalLayerWatch(UCommonLocalPlayer *Player);
    void ApplyModalLayerEffect(UCommonActivatableWidget *Displayed, TWeakObjectPtr<UCommonLocalPlayer> Player);
    static void RestoreVisibility(FPlayerModalWatch &Watch);

    TMap<TWeakObjectPtr<UCommonLocalPlayer>, FPlayerModalWatch> ModalWatches;
};
