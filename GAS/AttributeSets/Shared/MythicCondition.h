#pragma once

#include "CoreMinimal.h"

class UMythicAbilitySystemComponent;

struct FMythicRateAttribute {
    float Value = 0.f;
    float PerSecond = 0.f;

    float Read(double Elapsed, float Maximum) const {
        return static_cast<float>(FMath::Clamp(Value + PerSecond * FMath::Max(0., Elapsed), 0., static_cast<double>(Maximum)));
    }
};

/** Values on the authority at a single Clock instant. Only the bodiless Mass row owns this state. */
struct MYTHIC_API FMythicCondition {
    enum class EBuildup : uint8 { Burn, Bleed, Poison, Slow, Freeze, Stun, Weaken, Terrify, Count };
    double WrittenAt = 0.;
    FMythicRateAttribute Health;
    FMythicRateAttribute Shield;
    FMythicRateAttribute Stamina;
    float Strain = 0.f;
    float Buildups[static_cast<uint8>(EBuildup::Count)] = {};

    bool IsSet() const { return Health.Value > 0.f; }
    bool Capture(const UMythicAbilitySystemComponent &ASC);
    bool Restore(UMythicAbilitySystemComponent &ASC) const;
};
