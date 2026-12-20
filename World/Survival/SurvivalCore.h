
#pragma once

#include "CoreMinimal.h"
#include "Settings/MythicValuesSettings.h"
#include <cmath>

enum ESurvivalStatusBit : uint8 {
    ESSB_None = 0,
    ESSB_Starving = 1 << 0,
    ESSB_WellFed = 1 << 1,
    ESSB_Dehydrated = 1 << 2,
    ESSB_Cold = 1 << 3,
    ESSB_Overheated = 1 << 4,
};

struct FSurvivalThresholds {
    float StarvingEnter, StarvingExit, WellFedEnter, WellFedExit;
    float DehydratedEnter, DehydratedExit, ColdEnter, ColdExit, WetColdAggravation;
    float OverheatedEnter, OverheatedExit;

    explicit FSurvivalThresholds(const UMythicValuesSettings &Values = UMythicValuesSettings::Get()) {
        const float Band = FMath::Max(0.f, Values.SurvivalHysteresisBand);
        StarvingEnter = Values.StarvingThreshold;
        StarvingExit = StarvingEnter + Band;
        WellFedEnter = Values.WellFedThreshold;
        WellFedExit = FMath::Max(0.f, WellFedEnter - Band);
        DehydratedEnter = Values.DehydratedThreshold;
        DehydratedExit = DehydratedEnter + Band;
        ColdEnter = Values.ColdThreshold;
        ColdExit = ColdEnter + Band;
        WetColdAggravation = Values.WetColdAggravation;
        OverheatedEnter = Values.OverheatedThreshold;
        OverheatedExit = FMath::Max(0.f, OverheatedEnter - Band);
    }

    uint8 InitialFoodState(float Value, float Maximum) const {
        return Maximum > 0.f && Value / Maximum > WellFedEnter ? ESSB_WellFed : ESSB_None;
    }

    float WellFedEnd(float Maximum) const {
        const float Exit = WellFedExit * Maximum;
        return Exit / Maximum > WellFedExit ? std::nextafter(Exit, 0.f) : Exit;
    }

    static float LowEntry(float Enter, float Maximum) {
        // A low band uses a strict comparison, including after rounding into resource points.
        const float Edge = std::nextafter(Enter * Maximum, 0.f);
        return Edge / Maximum >= Enter ? std::nextafter(Edge, 0.f) : Edge;
    }

    float NextDrainBoundary(bool bFood, float Value, float Maximum) const {
        if (Maximum <= 0.f) return 0.f;
        if (bFood && Value / Maximum > WellFedExit) return WellFedEnd(Maximum);
        const float Enter = bFood ? StarvingEnter : DehydratedEnter;
        return Value / Maximum < Enter || Enter <= 0.f ? 0.f : LowEntry(Enter, Maximum);
    }
};

struct FWarmthWetnessRates {
    float WarmSourceWarmthPerSecond, ColdWeatherWarmthPerSecond, WetChillWarmthPerSecond;
    float PassiveWarmthRegenPerSecond, WettingPerSecond, DryingPerSecond;
    float MaxWarmth, MaxWetness, NeutralWarmth;

    explicit FWarmthWetnessRates(const UMythicValuesSettings &Values = UMythicValuesSettings::Get())
        : FWarmthWetnessRates(Values, Values.WarmthCapacity, Values.WetnessCapacity) {}

    FWarmthWetnessRates(const UMythicValuesSettings &Values, float Warmth, float Wetness)
        : WarmSourceWarmthPerSecond(Values.WarmSourceWarmthPerSecond), ColdWeatherWarmthPerSecond(Values.ColdWeatherWarmthPerSecond),
          WetChillWarmthPerSecond(Values.WetChillWarmthPerSecond), PassiveWarmthRegenPerSecond(Values.PassiveWarmthRegenPerSecond),
          WettingPerSecond(Values.WettingPerSecond), DryingPerSecond(Values.DryingPerSecond),
          MaxWarmth(Warmth), MaxWetness(Wetness), NeutralWarmth(FMath::Clamp(Values.NeutralWarmthFraction, 0.f, 1.f) * Warmth) {}
};

struct FMythicExposureFlow {
    float Warmth = 0.f;
    float Wetness = 0.f;
    float Goal = 0.f;
};

struct FMythicSurvivalCore {
    static bool ResolveLowBand(bool bWasActive, float Value, float Enter, float Exit) {
        return bWasActive ? (Value < Exit) : (Value < Enter);
    }

    static bool ResolveHighBand(bool bWasActive, float Value, float Enter, float Exit) {
        return bWasActive ? (Value > Exit) : (Value > Enter);
    }

    static uint8 ResolveGauges(float Food, float MaxFood, float Water, float MaxWater, float Warmth, float MaxWarmth,
                               float Wetness, float MaxWetness, const FSurvivalThresholds &Thresholds, uint8 Previous) {
        const auto Fraction = [](float Value, float Maximum) { return Maximum > 0.f ? FMath::Clamp(Value / Maximum, 0.f, 1.f) : 0.f; };
        return ResolveStatus(Fraction(Food, MaxFood), Fraction(Water, MaxWater), Fraction(Warmth, MaxWarmth),
                             Fraction(Wetness, MaxWetness), Thresholds, Previous);
    }

    static uint8 ResolveStatus(float NourishmentFrac, float HydrationFrac, float WarmthFrac, float WetnessFrac,
                               const FSurvivalThresholds &T, uint8 PreviousMask) {
        uint8 Mask = ESSB_None;

        if (ResolveLowBand((PreviousMask & ESSB_Starving) != 0, NourishmentFrac, T.StarvingEnter, T.StarvingExit)) {
            Mask |= ESSB_Starving;
        }
        if (ResolveHighBand((PreviousMask & ESSB_WellFed) != 0, NourishmentFrac, T.WellFedEnter, T.WellFedExit)) {
            Mask |= ESSB_WellFed;
        }
        if (ResolveLowBand((PreviousMask & ESSB_Dehydrated) != 0, HydrationFrac, T.DehydratedEnter, T.DehydratedExit)) {
            Mask |= ESSB_Dehydrated;
        }

        const float WetShift = FMath::Clamp(WetnessFrac, 0.0f, 1.0f) * T.WetColdAggravation;
        if (ResolveLowBand((PreviousMask & ESSB_Cold) != 0, WarmthFrac, T.ColdEnter + WetShift, T.ColdExit + WetShift)) {
            Mask |= ESSB_Cold;
        }
        if (ResolveHighBand((PreviousMask & ESSB_Overheated) != 0, WarmthFrac, T.OverheatedEnter, T.OverheatedExit)) {
            Mask |= ESSB_Overheated;
        }

        return Mask;
    }

    static FMythicExposureFlow Exposure(bool bWarm, bool bSheltered, bool bCold, bool bWet, float Warmth, float Wetness,
                                        const FWarmthWetnessRates &Rates) {
        FMythicExposureFlow Flow;
        const bool bExposed = !bWarm && !bSheltered;
        if (bWarm) {
            Flow.Goal = Rates.MaxWarmth;
            Flow.Warmth = Rates.WarmSourceWarmthPerSecond;
        } else if (bCold && bExposed) {
            const float WetFraction = Rates.MaxWetness > 0.f ? FMath::Clamp(Wetness / Rates.MaxWetness, 0.f, 1.f) : 0.f;
            Flow.Warmth = -(Rates.ColdWeatherWarmthPerSecond + Rates.WetChillWarmthPerSecond * WetFraction);
        } else {
            Flow.Goal = Rates.NeutralWarmth;
            Flow.Warmth = FMath::Sign(Flow.Goal - Warmth) * Rates.PassiveWarmthRegenPerSecond;
        }
        if (Flow.Goal == Warmth) Flow.Warmth = 0.f;
        if (bWet && bExposed) {
            if (Wetness < Rates.MaxWetness) Flow.Wetness = Rates.WettingPerSecond;
        } else if (Wetness > 0.f) {
            Flow.Wetness = -Rates.DryingPerSecond;
        }
        return Flow;
    }

    static bool IsSurvivalActive(bool bMasterEnabled, bool bHasSurvivalSet, bool bIsDead) {
        return bMasterEnabled && bHasSurvivalSet && !bIsDead;
    }
};
