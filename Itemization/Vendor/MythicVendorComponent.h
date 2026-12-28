#pragma once

#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Vendor/MythicVendorTerms.h"
#include "MythicVendorComponent.generated.h"

/**
 * Makes a prop a stall that a resident keeps. The keeper's role supplies the merchandise and the working hours, and
 * their faction sets how standing moves the prices. Stock > Tables adds goods this stall sells besides those.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Vendor"))
class MYTHIC_API UMythicVendorComponent final : public UMythicContainerComponent {
    GENERATED_BODY()

public:
    /** The job of the resident who keeps this stall. Its role needs Trade Stock. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Keeper", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag KeeperAssignment;

    /** Where the keeper's feet stand, in centimeters from the prop. Drag the handle in the level to a spot beside the counter, clear of its supports and of customers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Keeper", meta = (MakeEditWidget))
    FVector KeeperPost = FVector::ZeroVector;

    /** What this stall charges, pays, mends and refuses. Every price starts from the Value of the item, and the keeper's faction, the buyer's Trading level and recent sales move it from there. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Trade")
    FMythicVendorTerms Terms;

    /** Everything on the shelf has a price, so nothing is simply there to take. */
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods>) const override { return FMythicActionEffect::ChangesNothing(); }
    virtual void GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicParticipant &User,
        const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual bool ShowsGoods() const override { return true; }
    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;
    virtual UMythicLootTable *FindExtraStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;
    virtual void FitSavedGoods(UMythicContainerInventory &Container, TConstArrayView<FSerializedSlotData> Saved) const override;
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
