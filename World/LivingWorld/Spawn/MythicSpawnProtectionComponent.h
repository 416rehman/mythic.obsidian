#pragma once

#include "Components/BoxComponent.h"
#include "MythicSpawnProtectionComponent.generated.h"

/** An authored interior or a protected footprint on a deployable structure. */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicSpawnProtectionComponent : public UBoxComponent {
    GENERATED_BODY()

public:
    UMythicSpawnProtectionComponent();
};
