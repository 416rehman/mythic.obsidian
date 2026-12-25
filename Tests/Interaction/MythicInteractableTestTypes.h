#pragma once

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "Interaction/IMythicInteractable.h"
#include "MythicInteractableTestTypes.generated.h"

/** A lever that the primary interaction throws. */
UCLASS(NotBlueprintable, NotPlaceable, Transient)
class AMythicInteractableTestLever final : public AActor, public IMythicInteractable {
    GENERATED_BODY()

public:
    AMythicInteractableTestLever() { SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root"))); }

    virtual void OnPrimaryInteract_Implementation(AActor*) override { bOn = !bOn; }
    virtual void OnSecondaryInteract_Implementation(AActor*) override {}
    virtual USceneComponent* GetWidgetAttachmentComponent_Implementation() const override { return GetRootComponent(); }
    virtual bool GetInteractionData_Implementation(AActor*, FMythicInteractionData& Data) const override {
        Data.PrimaryAction = Action;
        return true;
    }
    virtual void OnFocused_Implementation(AActor*) override {}
    virtual void OnUnfocused_Implementation(AActor*) override {}

    bool IsOn() const { return bOn; }

    FMythicInteractionAction Action{FText::FromString(TEXT("Pull"))};

private:
    bool bOn = false;
};
