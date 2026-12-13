#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicReplicationSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Replication"))
class MYTHIC_API UMythicReplicationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicReplicationSettings &Get() { return *GetDefault<UMythicReplicationSettings>(); }

    /** Minimum camera half angle in degrees, above zero and below the maximum. Raise to protect more of the view at high zoom or lower for tighter culling. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (Units = "deg", ClampMin = "0", ClampMax = "90"))
    float MinimumViewHalfAngle;

    /** Maximum camera half angle in degrees, below 90. Raise to protect wider views or lower to limit the cost of placement visibility checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (Units = "deg", ClampMin = "0", ClampMax = "90"))
    float MaximumViewHalfAngle;

    /** Lowest width to height ratio for projection, above zero. Lower for taller views or raise to narrow vertical coverage. Also protects remote viewers with unknown resolution. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (ClampMin = "0"))
    float MinimumViewAspect;

    /** Highest width to height ratio, at least the minimum. Raise for wider screens or lower for more conservative vertical visibility at the edge of a view. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (ClampMin = "0"))
    float MaximumViewAspect;
};
