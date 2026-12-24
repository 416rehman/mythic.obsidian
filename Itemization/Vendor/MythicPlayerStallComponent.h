#pragma once

#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Vendor/MythicPlayerStallInventory.h"
#include "MythicPlayerStallComponent.generated.h"

/**
 * Makes a prop a stall that a player puts down and keeps. The owner stocks it and sets the price. Other players buy
 * there, and so do residents when Enable Trading is on in the world simulation settings. For a stall that stands in the
 * level, use Mythic Vendor.
 */
UCLASS(ClassGroup = (Custom), HideCategories = (Stock), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Player Stall"))
class MYTHIC_API UMythicPlayerStallComponent final : public UMythicContainerComponent {
    GENERATED_BODY()

public:
    /** What the owner can ask for their goods. A new stall asks what the goods are worth. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Trade")
    FMythicAskingPrices Prices;

    /** How the reserves of the faction that holds the land move what goods are worth here. An Elasticity of zero turns this off. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    FMythicEconomyPricingParams EconomyParams;

    /** Which reserve of that faction grows when a resident buys an item of each type. A sale of a type that is missing changes no reserve. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    TMap<FGameplayTag, EMythicResourceType> ItemAxisMap;

    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
