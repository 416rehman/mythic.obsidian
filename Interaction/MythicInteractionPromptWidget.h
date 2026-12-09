
#pragma once

#include "CoreMinimal.h"
#include "IMythicInteractable.h"
#include "Components/VerticalBox.h"
#include "Containers/StaticArray.h"
#include "TimerManager.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicInteractionPromptWidget.generated.h"

class UCommonButtonBase;
class UCommonTextBlock;
class UHorizontalBox;
class UMythicBoundActionButton;

UCLASS()
class MYTHIC_API UMythicInteractionPromptWidget : public UMythicActivatableWidget {
    GENERATED_BODY()
public:
    // Vertical box for showing the interaction prompt
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    UVerticalBox *VerticalBox;

    UPROPERTY(EditAnywhere, Category = EntryLayout)
    TSubclassOf<UCommonButtonBase> ActionButtonClass;

    UFUNCTION()
    void Clear();

    void SetHoldProgress(bool bSecondary, float Progress);
    void NudgeUnavailableAction(bool bSecondary);

    void SetInteractionData(const FMythicInteractionData &InteractionData, AActor *InteractableActor);
    bool IsDisplaying(const AActor *Actor) const;
    void BeginReveal();

    // Called when InteractionData is updated
    UFUNCTION(BlueprintImplementableEvent)
    void OnInteractionDataUpdated(FMythicInteractionData InInteractionData, AActor *InInteractableActor);
    void OnInteractionDataUpdated_Implementation(FMythicInteractionData InInteractionData, AActor *InInteractableActor) {}

protected:
    virtual void NativeDestruct() override;

private:
    struct FActionRow {
        TWeakObjectPtr<UHorizontalBox> Container;
        TWeakObjectPtr<UMythicBoundActionButton> Button;
        TWeakObjectPtr<UCommonTextBlock> Reason;
    };

    bool EnsureActionRow(FActionRow &Row);
    void ShowAction(int32 Index, const FMythicInteractionAction &Action);
    void ClearActionData();
    void UpdateReveal();
    void ResetReveal();
    void UpdateUnavailableNudge();
    void ClearUnavailableNudge();

    UPROPERTY(Transient)
    FMythicInteractionData DisplayedData;

    TWeakObjectPtr<AActor> DisplayedActor;
    TStaticArray<FActionRow, 2> ActionRows;
    FTimerHandle RevealTimer;
    double RevealStartSeconds = 0.0;
    FVector2D RestingRevealScale = FVector2D::UnitVector;
    float RestingRevealOpacity = 1.0f;
    float RevealProgress = 1.0f;
    FTimerHandle UnavailableNudgeTimer;
    double UnavailableNudgeStart = 0.0;
    int32 UnavailableNudgeIndex = INDEX_NONE;
};
