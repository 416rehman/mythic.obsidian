// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MythicHUDSalience.generated.h"

UENUM(BlueprintType)
enum class EMythicHUDSalience : uint8 {
    Hidden,
    Dim,
    Lit
};

UENUM(BlueprintType)
enum class EMythicHUDMode : uint8 {
    Contextual,
    Always,
    Off
};

UENUM(BlueprintType)
enum class EMythicHUDGroup : uint8 {
    Action,
    Vitals,
    Skills,
    Compass,
    Clock,
    Tasks,
    Party,
    Pickups,
    Markers
};
