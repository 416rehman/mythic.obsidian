#pragma once

#include "Itemization/Storage/MythicContainerStock.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicContainerComponent.generated.h"

class UInventoryProfile;
class UMythicContainerInventory;
class UMythicContextActionDefinition;
struct FMythicEntityId;

/** A prop with goods in it that players open, such as a chest or a market stall. */
UCLASS(Abstract)
class MYTHIC_API UMythicContainerComponent : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /** The prompt that opens the container. The action sets its text, input and range, and what players read when it is closed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
    TObjectPtr<UMythicContextActionDefinition> OpenAction;

    /** Slots in the container. More slots hold more goods and make a longer window. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
    TObjectPtr<UInventoryProfile> Slots;

    /** Centimeters a player can move away before the window closes. Keep it above the range of the action, so opening at arm's length does not close it again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container", meta = (ClampMin = "0.0", Units = "cm"))
    float Reach = 500.f;

    /** What is inside when it is first opened, and when more arrives. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock")
    FMythicStockRules Stock;

    /** Title of the window. */
    virtual FText GetPlaceName(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const;

    /** Whose property the goods are. */
    virtual FMythicOwnership GetOwnership() const { return {}; }

    /** False while nobody can open it. The prompt stays and says so. */
    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const { return true; }

    /** True when each player has goods of their own here, left by their own work. Such a container has no deliveries. */
    virtual bool IsPrivate() const { return false; }

    /** What a delivery brings now. */
    virtual FMythicStockRules GetStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const { return Stock; }

    /** The inventory that holds the goods while somebody looks into it. */
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const;

    virtual UObject *FindProvider(const UMythicLivingWorldSubsystem &Living) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
