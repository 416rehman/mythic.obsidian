
#pragma once

#include "CoreMinimal.h"
#include "CommonPlayerController.h"
#include "MythicInteractionPromptWidget.h"
#include "Components/ActorComponent.h"
#include "MythicInteractionComponent.generated.h"

class USceneComponent;
class UWidgetComponent;
class APawn;

struct FMythicInteractCandidate {
    bool bInRange = false;
    float Dot = -1.0f;
    float Distance = 0.0f;
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicInteractionComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicInteractionComponent();

    static int32 SelectFocusedInteractable(TConstArrayView<FMythicInteractCandidate> Candidates, float MinDot = -1.0f);
    static bool IsWithinInteractionRange(const APawn &Pawn, const AActor &Actor);
    static FVector ResolveLegacyPromptAnchor(const AActor &Actor, const USceneComponent &Attachment);

    bool StartFocusedInteract();
    float GetFocusedInteractHoldDuration() const;
    bool AdvanceFocusedInteract(float HeldSeconds);
    void TriggerFocusedInteractTap();
    void TriggerFocusedInteractHold();
    void CancelFocusedInteract();
    AActor *GetLegacyInteractionPromptCandidate(FVector &OutWorldAnchor) const;
    void SetWorldInteractionPromptSelection(bool bAllowLegacy, AActor *ContextTarget);
    AActor *GetDisplayedLegacyInteractable() const;

protected:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicControlsInteractionTestAccess;
#endif
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /** Runs one bounded legacy-interaction nomination pass; presentable entities publish into LocalPlayer attention. */
    UFUNCTION(BlueprintCallable)
    void ScanForInteractableActors();

    UPROPERTY()
    AActor *CurrentFocusedActor = nullptr;

    UPROPERTY()
    bool IsCurrentActorReadyForInteraction = false;

    UPROPERTY()
    FTimerHandle InteractionScanTimerHandle;

    UPROPERTY()
    ACommonPlayerController *OwningController;

    UPROPERTY()
    UMythicInteractionPromptWidget *InteractionPromptWidget;

    /** Legacy prompt component owned by this LocalPlayer interaction instance; never found or destroyed by actor tag. */
    UPROPERTY(Transient)
    TObjectPtr<UWidgetComponent> ActiveInteractionWidgetComponent;

public:
    /** Legacy prompt class used only for non-presentable interactables; contextual entities render through the HUD. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    TSubclassOf<UMythicInteractionPromptWidget> InteractionPromptWidgetClass;

    /** Starts or stops the bounded interaction scan and clears current local focus when paused. */
    UFUNCTION(BlueprintCallable)
    void PauseInteractions(bool bPause);
    void InitializeInteraction(AActor *NewFocusedActor);
    void EndInteraction(AActor *OldFocusedActor);

    void EndStaleInteraction();

    /** Publishes a local focus transition, tears down the old prompt, and initializes the new interaction surface. */
    UFUNCTION(BlueprintCallable, Client, Reliable)
    void OnFocusedActorChanged(AActor *NewFocusedActor, AActor *OldFocusedActor);
    void OnFocusedActorChanged_Implementation(AActor *NewFocusedActor, AActor *OldFocusedActor);

    /** Maximum legacy interaction nomination radius in centimeters. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    float InteractionRange = 200.f;

    /** Optional pawn-facing cone, expressed as the cosine of its half angle. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float InteractionConeMinDot = -1.0f;

    /** Seconds between bounded legacy-interaction nomination passes. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    float InteractionScanRate = 0.1f;

private:
    struct FFocusedInteraction {
        TWeakObjectPtr<AActor> Actor;
        FMythicInteractionAction PrimaryAction;
        FMythicInteractionAction SecondaryAction;
    };

    AActor *GetFocusedLegacyActor() const;
    void PublishContextInteractionCandidate(AActor *Actor);
    void SetActivePromptActor(AActor *Actor);
    void UpdateLegacyInteractionPrompt(AActor &Actor, const FMythicInteractionData *Data);
    void RefreshLegacyPromptVisibility(AActor *Actor);
    void ExecuteFocusedInteract(bool bHeld);

    FFocusedInteraction FocusedInteraction;
    TWeakObjectPtr<AActor> ContextInteractionCandidate;
    TWeakObjectPtr<AActor> ActivePromptActor;
    bool bAllowLegacyPrompt = true;
    bool bLegacyActionOffered = false;
};
