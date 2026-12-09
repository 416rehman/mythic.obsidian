
#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "IMythicInteractable.generated.h"

class UUserWidget;

USTRUCT(BlueprintType)
struct FMythicInteractionAction {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interaction")
    FText Label;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interaction", meta = (ClampMin = "0.0", Units = "s"))
    float HoldDurationSeconds = 0.0f;

    /** Whether the offered action can run for this player. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interaction")
    bool bAvailable = true;

    /** Player-facing reason when an offered action is blocked by a known condition. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interaction", meta = (EditCondition = "!bAvailable"))
    FText UnavailableReason;

    bool IsOffered() const {
        return !Label.IsEmpty() && FMath::IsFinite(HoldDurationSeconds) && HoldDurationSeconds >= 0.0f;
    }

    bool IsAvailable() const { return bAvailable && IsOffered(); }
};

USTRUCT(BlueprintType)
struct FMythicInteractionData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite)
    FMythicInteractionAction PrimaryAction;

    UPROPERTY(BlueprintReadWrite)
    FMythicInteractionAction SecondaryAction;

    // The complimentary widget to display along with the interaction UI
    UPROPERTY(BlueprintReadWrite)
    UUserWidget* ComplimentaryWidget = nullptr;
};


UINTERFACE(MinimalAPI, Blueprintable)
class UMythicInteractable : public UInterface {
    GENERATED_BODY()
};

class MYTHIC_API IMythicInteractable {
    GENERATED_BODY()

public:
    // Called when this item has been interacted with using the primary interaction.
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    void OnPrimaryInteract(AActor* Interactor);

    // Called when this item has been interacted with using the secondary interaction.
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    void OnSecondaryInteract(AActor* Interactor);

    // Get the root component to attach the interaction widget to.
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    USceneComponent* GetWidgetAttachmentComponent() const;

    /** Returns true to offer interaction data, including actions with an explicit unavailable reason. */
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    bool GetInteractionData(AActor* Interactor, FMythicInteractionData& OutInteractionData) const;

    // Called when this item is focused by the player. Visual feedback can be given here.
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    void OnFocused(AActor* Interactor);

    // Called when this item is no longer focused by the player. Visual feedback can be removed here.
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interactable")
    void OnUnfocused(AActor* Interactor);
};
