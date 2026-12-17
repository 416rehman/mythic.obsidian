#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "MythicNpcFlightPath.generated.h"

USTRUCT()
struct FMythicNpcFlightPath {
    GENERATED_BODY()

    UPROPERTY() FVector_NetQuantize10 Start;
    UPROPERTY() FVector_NetQuantize10 End;
    UPROPERTY() double Takeoff = 0.;
    UPROPERTY() double Duration = 0.;
    UPROPERTY() double Lift = 0.;

    bool operator==(const FMythicNpcFlightPath&) const = default;

    FVector Sample(double WorldTime) const {
        const double Alpha = FMath::Clamp((WorldTime - Takeoff) / Duration, 0., 1.);
        return FMath::Lerp(FVector(Start), FVector(End), Alpha) + FVector::UpVector * (Lift * Alpha * (1. - Alpha));
    }
};
