#pragma once

#include "CoreMinimal.h"
#include "ConversionTypes.generated.h"

class UItemDefinition;
class UMythicItemInstance;

UENUM(BlueprintType)
enum class EConversionMatchMode : uint8 {
    ExactItem UMETA(DisplayName="Exact Item"),
    TypeQuery UMETA(DisplayName="Item Type / Tag Query")
};

UENUM(BlueprintType)
enum class EConversionProductMode : uint8 {
    Create UMETA(DisplayName="Create New Item"),
    Transform UMETA(DisplayName="Transform Input In-Place")
};

UENUM(BlueprintType)
enum class EProductLevelMode : uint8 {
    FixedLevel UMETA(DisplayName="Fixed Level"),
    InheritInputLevel UMETA(DisplayName="Inherit Input Level"),
    InheritStationLevel UMETA(DisplayName="Inherit Station Level"),
    ProficiencyScaled UMETA(DisplayName="Scaled By Crafter Proficiency")
};
