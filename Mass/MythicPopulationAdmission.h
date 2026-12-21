#pragma once

#include "CoreMinimal.h"
#include "Settings/MythicPopulationSettings.h"

class FMythicMassViewers;

struct FMythicAdmissionLimits {
    int32 Minds = 0;
    int32 Promotions = 0;
    int32 Demotions = 0;
    int32 Microseconds = 0;
    double IntervalSeconds = 0;

    static FMythicAdmissionLimits Resolve(ENetMode Mode, const FMythicMassViewers& Viewers);
};

struct FMythicAdmissionRank {
    double DistanceSquared = TNumericLimits<double>::Max();
    int32 Viewer = INDEX_NONE;
    bool bEngaged = false;

    bool operator<(const FMythicAdmissionRank &Other) const {
        return bEngaged != Other.bEngaged ? bEngaged : DistanceSquared < Other.DistanceSquared;
    }
};
