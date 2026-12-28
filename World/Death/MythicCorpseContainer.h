#pragma once

#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "MythicCorpseContainer.generated.h"

/** The goods on a body while somebody searches it. More follow as the slots empty. */
UCLASS()
class MYTHIC_API UMythicCorpseInventory final : public UMythicContainerInventory {
    GENERATED_BODY()

public:
    virtual void BeginPlay() override;
    virtual void CatchUp() override;

private:
    UFUNCTION()
    void HandleGoodsChanged(int32 Slot);
};

/** What every body shares as a container. The Bodies settings fill it in. */
UCLASS()
class UMythicCorpseSettings final : public UMythicContainerComponent {
    GENERATED_BODY()

public:
    virtual UObject* FindProvider(const UMythicLivingWorldSubsystem& Living) const override;
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods> Inside) const override { return FMythicActionEffect::Gives(Inside); }
    virtual FText GetPlaceName(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id) const override;
    virtual UMythicContainerInventory* MakeGoods(AActor& Host, const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id) const override;

    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> SkinAction;

    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> FeedAction;
};
