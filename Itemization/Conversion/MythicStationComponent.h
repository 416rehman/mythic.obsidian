#pragma once

#include "GameplayTagContainer.h"
#include "Itemization/Storage/MythicContainerComponent.h"
#include "MythicStationComponent.generated.h"

/**
 * Makes a prop a place where players and NPCs make things, such as a workbench or a smelter. Everybody has orders and a tray
 * of their own here, so one crafter's work never holds up another's.
 */
UCLASS(ClassGroup = (Custom), HideCategories = (Stock), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Crafting Station"))
class MYTHIC_API UMythicStationComponent final : public UMythicContainerComponent {
    GENERATED_BODY()

public:
    /** What can be done here. It offers every recipe whose Station Tag Query matches these, and recipes that ask for no station. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station", meta = (Categories = "Itemization.Station"))
    FGameplayTagContainer StationTags;

    /** How good the station is. Products whose Level Mode is Inherit Station Level get this item level, so a higher one makes better goods. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station", meta = (ClampMin = "1"))
    int32 StationLevel = 1;

    /** Orders one crafter can have here at once, counting the one being worked on. More of them let a player leave a longer list of work behind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station", meta = (ClampMin = "1"))
    int32 MaxOrders = 4;

    virtual bool IsPrivate() const override { return true; }
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods> Tray) const override {
        auto Effect = FMythicActionEffect::Gives(Tray);
        Effect.bTakesPlace = true;
        return Effect;
    }
    virtual void GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicParticipant &User,
        const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
