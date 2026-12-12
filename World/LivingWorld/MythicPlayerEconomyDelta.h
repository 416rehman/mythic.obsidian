#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include <atomic>

namespace MythicPlayerEconomyDelta {
    inline uint32 MakeKey(const FMythicFactionId &FactionId, EMythicResourceType Axis) {
        return (static_cast<uint32>(FactionId.Index) << 8) | static_cast<uint32>(Axis);
    }
}

class FMythicPlayerResourceDeltas {
    static_assert(std::atomic<double>::is_always_lock_free);

public:
    void Enqueue(FMythicFactionId Faction, EMythicResourceType Axis, float Delta) {
        if (Faction.IsValid() && Axis < EMythicResourceType::COUNT && FMath::IsFinite(Delta) && Delta != 0.0f) {
            Totals[Faction.Index][static_cast<int32>(Axis)].fetch_add(Delta, std::memory_order_relaxed);
        }
    }

    /** The simulation takes one capped share per axis before production and trade. */
    void Apply(FMythicFactionId Faction, FMythicResourceStock &Reserves, double Limit, float MaxReserve) {
        if (!Faction.IsValid() || Limit <= 0.0 || !FMath::IsFinite(Limit)) {
            return;
        }
        for (int32 Index = 0; Index < ResourceTypeCount; ++Index) {
            auto &Total = Totals[Faction.Index][Index];
            double Pending = Total.load(std::memory_order_relaxed);
            while (Pending != 0.0) {
                const double Applied = FMath::Clamp(Pending, -Limit, Limit);
                // A concurrent delivery can reverse the sign of the pending amount.
                if (Total.compare_exchange_weak(Pending, Pending - Applied, std::memory_order_relaxed)) {
                    float &Reserve = Reserves.GetResourceMutable(static_cast<EMythicResourceType>(Index));
                    Reserve = FMath::Clamp(Reserve + static_cast<float>(Applied), -MaxReserve, MaxReserve);
                    break;
                }
            }
        }
    }

private:
    // Relaxed ordering is enough because each total is the entire message.
    std::atomic<double> Totals[FMythicFactionId::InvalidIndex][ResourceTypeCount]{};
};
