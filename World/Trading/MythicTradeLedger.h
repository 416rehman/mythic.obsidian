#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "World/LivingWorld/LivingWorldTypes.h"

struct FMythicTradeLedgerEntry {
    int32 SettlementId = INDEX_NONE;
    uint8 GoverningFactionIndex = 0xFF;
    FMythicResourceStock Prices;
    FMythicResourceStock Reserves;
};

namespace MythicTradeLedger {
    inline float PriceDifferential(float FromPrice, float ToPrice) {
        return ToPrice - FromPrice;
    }

    inline bool FindBestArbitrage(TConstArrayView<FMythicTradeLedgerEntry> Entries, EMythicResourceType Axis,
                                  int32 &OutFromIdx, int32 &OutToIdx, float &OutDifferential) {
        OutFromIdx = INDEX_NONE;
        OutToIdx = INDEX_NONE;
        OutDifferential = 0.0f;
        int32 CheapestIdx = INDEX_NONE;
        int32 DearestIdx = INDEX_NONE;
        for (int32 i = 0; i < Entries.Num(); ++i) {
            if (Entries[i].SettlementId == INDEX_NONE) {
                continue;
            }
            const float P = Entries[i].Prices.GetResource(Axis);
            if (CheapestIdx == INDEX_NONE || P < Entries[CheapestIdx].Prices.GetResource(Axis)) {
                CheapestIdx = i;
            }
            if (DearestIdx == INDEX_NONE || P > Entries[DearestIdx].Prices.GetResource(Axis)) {
                DearestIdx = i;
            }
        }
        if (CheapestIdx == INDEX_NONE || DearestIdx == INDEX_NONE || CheapestIdx == DearestIdx) {
            return false;
        }
        const float Diff = PriceDifferential(Entries[CheapestIdx].Prices.GetResource(Axis),
                                             Entries[DearestIdx].Prices.GetResource(Axis));
        if (Diff <= 0.0f) {
            return false;
        }
        OutFromIdx = CheapestIdx;
        OutToIdx = DearestIdx;
        OutDifferential = Diff;
        return true;
    }
}
