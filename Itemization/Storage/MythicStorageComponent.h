#pragma once

#include "Itemization/Storage/MythicContainerStock.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicStorageComponent.generated.h"

class UInventoryProfile;
class UMythicContextActionDefinition;

/**
 * Makes a prop a container that players open. Add it to a Blueprint of meshes, then place as many copies as the level
 * needs. Each copy keeps its own goods in the world save from the first time somebody opens it.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Storage"))
class MYTHIC_API UMythicStorageComponent final : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /** The prompt that opens the container. The action sets its text, input and range. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Storage")
    TObjectPtr<UMythicContextActionDefinition> OpenAction;

    /** Slots in the container. More slots hold more goods and make a longer window. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Storage")
    TObjectPtr<UInventoryProfile> Slots;

    /** Centimeters a player can move away before the window closes. Keep it above the range of the action, so opening at arm's length does not close it again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Storage", meta = (ClampMin = "0.0", Units = "cm"))
    float Reach = 500.f;

    /** What is inside when it is first opened, and when more arrives. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Storage")
    FMythicStockRules Stock;

    /** Whose property the goods are. Taking them is theft, which witnesses can report. Leave empty for goods that belong to nobody. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Storage")
    FMythicOwnership Ownership;

    virtual UObject *FindProvider(const UMythicLivingWorldSubsystem &Living) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
