#pragma once

#include "World/Ownership/MythicOwnership.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicFarmPlotComponent.generated.h"

/**
 * Lets players plant, water and harvest one crop on a prop. The crop stands on the Aim Point, so put that on the surface of
 * the soil. At zero it stands on top of the prop's meshes. Which seed grows into what is set on the seed items, and the growing rules are in Mythic World Simulation.
 */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Farm Plot"))
class MYTHIC_API UMythicFarmPlotComponent final : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /** Whose field it is. Harvesting it is theft when somebody sees it. Nobody lets everybody use it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Plot")
    FMythicOwnership Ownership;

    virtual FMythicOwnership GetOwnership() const override { return Ownership; }

    virtual UObject* FindProvider(const UMythicLivingWorldSubsystem& Living) const override;
};
