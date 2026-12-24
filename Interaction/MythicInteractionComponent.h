
#pragma once

#include "CoreMinimal.h"
#include "CommonPlayerController.h"
#include "MythicInteractionPromptWidget.h"
#include "Blueprint/UserWidgetPool.h"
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
    /** Extent is how far the thing at Place spreads around it, in centimeters. */
    static bool IsWithinInteractionRange(const APawn &Pawn, const FVector &Place, float Extent = 0.f);
    static FVector ResolveActorPromptAnchor(const AActor &Actor, const USceneComponent &Attachment);

    bool StartFocusedInteract();
    float GetFocusedInteractHoldDuration() const;
    bool AdvanceFocusedInteract(float HeldSeconds);
    void TriggerFocusedInteractTap();
    void TriggerFocusedInteractHold();
    void CancelFocusedInteract();
    AActor *GetActorPromptCandidate(FVector &OutWorldAnchor) const;
    void SetWorldInteractionPromptSelection(bool bAllowActor, AActor *ContextTarget);
    AActor *GetDisplayedInteractable() const;

protected:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicControlsInteractionTestAccess;
#endif
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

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

    UPROPERTY(Transient)
    FUserWidgetPool PromptPool;

    UPROPERTY(Transient)
    TObjectPtr<UMythicInteractionPromptWidget> InteractionPromptWidget;

    UPROPERTY(Transient)
    TObjectPtr<UWidgetComponent> ActiveInteractionWidgetComponent;

public:
    /** Screen prompt for interactables without context actions. The nameplate owns context actions. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    TSubclassOf<UMythicInteractionPromptWidget> InteractionPromptWidgetClass;

    /** Starts or stops the bounded interaction scan and clears current local focus when paused. */
    UFUNCTION(BlueprintCallable)
    void PauseInteractions(bool bPause);
    void InitializeInteraction(AActor *NewFocusedActor);
    void EndInteraction(AActor *OldFocusedActor);

    void EndStaleInteraction();

    UFUNCTION(BlueprintCallable, Client, Reliable)
    void OnFocusedActorChanged(AActor *NewFocusedActor, AActor *OldFocusedActor);
    void OnFocusedActorChanged_Implementation(AActor *NewFocusedActor, AActor *OldFocusedActor);

    /** Maximum interaction distance in centimeters. Raise this positive radius to offer actions and allow server requests farther away. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    float InteractionRange = 200.f;

    /** Optional pawn-facing cone, expressed as the cosine of its half angle. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float InteractionConeMinDot = -1.0f;

    /** Positive delay in seconds between focus scans. A shorter delay updates prompts sooner at a higher CPU cost. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interaction")
    float InteractionScanRate = 0.1f;

private:
    struct FFocusedInteraction {
        TWeakObjectPtr<AActor> Actor;
        FMythicInteractionAction PrimaryAction;
        FMythicInteractionAction SecondaryAction;
    };

    UFUNCTION()
    void HandlePawnChanged(APawn *OldPawn, APawn *NewPawn);
    void SetPromptOwner(APawn *Pawn);
    AActor *GetFocusedInteractable() const;
    void PublishContextInteractionCandidate(AActor *Actor);
    void SetActivePromptActor(AActor *Actor);
    void UpdateActorPrompt(AActor &Actor, const FMythicInteractionData *Data);
    void RefreshActorPromptVisibility(AActor *Actor);
    void ExecuteFocusedInteract(bool bHeld);

    FFocusedInteraction FocusedInteraction;
    TWeakObjectPtr<AActor> ContextInteractionCandidate;
    TWeakObjectPtr<AActor> ActivePromptActor;
    bool bAllowActorPrompt = true;
    bool bActorActionOffered = false;
};
