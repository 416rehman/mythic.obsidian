#pragma once

#include "Components/BoxComponent.h"
#include "MythicSpawnProtectionComponent.generated.h"

/** An interior where nobody should be placed, such as a house. */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicSpawnProtectionComponent : public UBoxComponent {
    GENERATED_BODY()

public:
    UMythicSpawnProtectionComponent();
};
