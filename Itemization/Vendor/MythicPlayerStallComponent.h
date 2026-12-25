#pragma once

#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Vendor/MythicPlayerStallInventory.h"
#include "MythicPlayerStallComponent.generated.h"

/**
 * Makes a prop a stall that somebody puts down and keeps. The owner stocks it and sets the price. Players and NPCs nearby
 * buy there. With Enable Trading on in the world simulation settings, residents also shop while nobody is near. For a stall
 * that stands in the level, use Mythic Vendor.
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

    /** Everything on the shelf has a price, so nothing is simply there to take. */
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods>) const override { return FMythicActionEffect::ChangesNothing(); }
    virtual void GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicParticipant &User,
        const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual bool ShowsGoods() const override { return true; }
    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif

private:
    FMythicVendorTerms MakeTerms(float AskingPrice) const;
};
