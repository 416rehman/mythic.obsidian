#pragma once

#include "Itemization/Storage/MythicContainerComponent.h"
#include "MythicStorageComponent.generated.h"

/**
 * Makes a prop a container that players open. Add it to a Blueprint of meshes, then place as many copies as the level
 * needs. Each copy keeps its own goods in the world save from the first time somebody opens it.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Storage"))
class MYTHIC_API UMythicStorageComponent final : public UMythicContainerComponent {
    GENERATED_BODY()

public:
    /** Whose property the goods are. Taking them is theft, which witnesses can report. Give it to the town for anything that a new ruler should inherit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
    FMythicOwnership Ownership;

    virtual FMythicOwnership GetOwnership() const override { return Ownership; }
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods> Inside) const override {
        auto Effect = FMythicActionEffect::Gives(Inside);
        Effect.bStored = true;
        return Effect;
    }
};
