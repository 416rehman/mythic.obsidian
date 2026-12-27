#pragma once

#include "CoreMinimal.h"
#include "MassAbilityResourceSample.h"
#include "MythicStatusMeter.generated.h"

/** Checkpoints store the points in this order. Append new meters before None. */
UENUM(BlueprintType)
enum class EMythicStatusMeter : uint8 {
    Burn, Bleed, Poison, Slow, Freeze, Stun, Weaken, Terrify, Stagger, None
};

struct FMythicBuildup {
    EMythicStatusMeter Meter;
    float Amount;
};

/** Players replicate independent samples to their owner. NPCs share a clock across the entire condition row. */
USTRUCT()
struct MYTHIC_API FMythicStatusMeters {
    GENERATED_BODY()

    enum class EResult : uint8 { Ignored, Building, Triggered };
    static constexpr int32 Count = static_cast<int32>(EMythicStatusMeter::None);

    UPROPERTY()
    FMassAbilityResourceSample Samples[static_cast<int32>(EMythicStatusMeter::None)];

    float Read(EMythicStatusMeter Meter, double Now) const {
        return Meter < EMythicStatusMeter::None ? Samples[static_cast<int32>(Meter)].Read(Now) : 0.f;
    }

    void Write(EMythicStatusMeter Meter, float Value, double Now, float Decay, float Threshold) {
        check(Meter < EMythicStatusMeter::None);
        auto &Sample = Samples[static_cast<int32>(Meter)];
        Sample = Value > 0.f ? FMassAbilityResourceSample{Now, Value, -FMath::Max(Decay, 0.f), FMath::Max(Threshold, Value)} : FMassAbilityResourceSample{};
    }

    // Scale only the new hit. Changing armor cannot undo points already earned or retrigger a status.
    static EResult Accumulate(float &Points, float Amount, float Multiplier, float Threshold, bool bPoise) {
        const float Gain = Amount * Multiplier;
        const float Total = Points + Gain;
        if (!(Amount > 0.f && Gain > 0.f && Threshold > 0.f) || !FMath::IsFinite(Total) || !FMath::IsFinite(Threshold)) {
            return EResult::Ignored;
        }
        if (Total < Threshold) {
            Points = Total;
            return EResult::Building;
        }
        Points = bPoise ? 0.f : Total - Threshold;
        return EResult::Triggered;
    }
};
static_assert(std::is_trivially_copyable_v<FMythicStatusMeters>);
