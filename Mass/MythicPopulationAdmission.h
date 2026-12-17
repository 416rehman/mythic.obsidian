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

class FMythicPopulationAdmission {
public:
    static void ShareHusks(ENetMode Mode, TArrayView<int32> Demand) {
        const auto &Pool = UMythicPopulationSettings::Get().EmbodimentPool;
        int32 Remaining = Pool.HuskLimit(Mode);
        int32 Players = Demand.Num();
        for (auto &Count : Demand) Count = FMath::Min(Count, Pool.HusksPerPlayer);

        // Small fights leave their unused places to the remaining players.
        int32 Covered = -1;
        while (Players) {
            const int32 Share = Remaining / Players;
            const int32 Before = Players;
            for (const int32 Count : Demand) {
                if (Count > Covered && Count <= Share) {
                    Remaining -= Count;
                    --Players;
                }
            }
            Covered = Share;
            if (Before == Players) break;
        }
        for (auto &Count : Demand) {
            if (Count <= Covered) continue;
            Count = Remaining / Players;
            --Players;
            Remaining -= Count;
        }
    }
};
