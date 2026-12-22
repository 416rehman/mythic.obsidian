#pragma once

#include "CoreMinimal.h"
#include "MythicStatusMeter.h"
#include "GameplayTagContainer.h"
#include "MassAbilities/ResourceBalance.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/Combat/MythicReactionPath.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "UObject/ObjectKey.h"
#include "World/Entity/MythicEntityId.h"

class UMythicAbilitySystemComponent;
class UMythicStatusRegistry;
struct FMythicMappedSurvivalStatus;
struct FMythicStatusSpill;

using FMythicRateAttribute = UE::MassAbilities::FResourceBalance;

/** Saved needs keep draining from the moment the character left the active simulation. */
struct MYTHIC_API FMythicMetabolism {
    FMythicRateAttribute Nourishment;
    FMythicRateAttribute Hydration;
    float MaxNourishment = 0.f;
    float MaxHydration = 0.f;
    float Warmth = 0.f;
    float Wetness = 0.f;
    uint8 StatusMask = 0;

    static float PredationMeal(float Capacity);
    static FMythicMetabolism Initial(const FMythicEntityId &Id, bool bHunter);
    static FMythicMetabolism Capture(const class UMythicAttributeSet_Survival &Set);
    float Hunger(double Elapsed) const;
    float Thirst(double Elapsed) const;
};

/** Recovery rates can change when a need crosses a threshold or a timed penalty expires. */
struct FMythicRecovery {
    struct FChange {
        double At;
        float Health;
        float Stamina;
    };
    struct FDrain {
        FMythicRateAttribute Gauge;
        float Maximum = 0.f;
        double WrittenAt = 0.;

        double Due(float Boundary) const {
            return WrittenAt + (static_cast<double>(Boundary) - Gauge.Value) / Gauge.PerSecond;
        }
    };
    struct FControl {
        FGameplayTag Status;
        FMythicCcTrackState Track;
    };
    TArray<FChange, TInlineAllocator<3>> Changes;
    TArray<FControl> Controls;
    double ImmuneUntil = 0.;

    bool IsEmpty() const { return Changes.IsEmpty() && Controls.IsEmpty() && ImmuneUntil == 0.; }

    bool AppendExposureChanges(const UMythicStatusRegistry &Registry, TConstArrayView<FMythicStatusSpill> Statuses, double Horizon);

    void AppendSurvivalChanges(const FDrain &Food, const FDrain &Water, uint8 Active, double From, double Until,
        TConstArrayView<FMythicMappedSurvivalStatus> Effects, TFunctionRef<bool(const FMythicMappedSurvivalStatus &, bool)> MayChange);

    float Read(FMythicRateAttribute Gauge, double Elapsed, float Maximum, float FChange::*Rate) const {
        double From = 0.;
        for (const auto &Change : Changes) {
            if (Change.At >= Elapsed) break;
            Gauge = {Gauge.Read(Change.At - From, Maximum), Change.*Rate};
            From = Change.At;
        }
        return Gauge.Read(Elapsed - From, Maximum);
    }
};

/** One application or stack, keyed by the definition's stacking policy. */
struct FMythicStatusSpill {
    FGameplayTag Status;
    FGameplayTag GrantedState;
    // Keep common grants inline. The definition restores the full set on load.
    using FStates = TArray<FGameplayTag, TInlineAllocator<2>>;
    FStates GrantedTags;
    FMythicEntityId Source;
    FObjectKey LocalSource;
    FGameplayTagContainer SourceTags;
    MythicCombat::FHitRollKey Rolls;
    FGuid Activation;
    uint32 Branch = 0;
    FMythicReactionPath Reactions;
    int32 Stacks = 0;
    int32 PulseOrder = INDEX_NONE;
    float Level = 1.f;
    float Damage = 0.f;
    float Incoming = 1.f;
    float ArmorMitigation = 0.f;
    TOptional<float> Control;
    double Remaining = 0.;
    double Period = 0.;
    double FirstPulse = 0.;
    bool bWorldSource = false;
    bool bInhibited = false;

    bool Grants(FGameplayTag Tag) const {
        return GrantedTags.ContainsByPredicate([Tag](FGameplayTag Given) { return Given.MatchesTag(Tag); });
    }
    bool GrantsAny(const FGameplayTagContainer &Tags) const {
        return GrantedTags.ContainsByPredicate([&](FGameplayTag Given) { return Given.MatchesAny(Tags); });
    }
};

struct FMythicMovementProjection {
    float Scale;
    double NextChange = MAX_dbl;
};

/** Values on the authority at a single Clock instant. Only the bodiless Mass row owns this state. */
struct MYTHIC_API FMythicConditionValues {
    double WrittenAt = 0.;
    FMythicEntityId Subject;
    FMythicRateAttribute Health;
    float MaxHealth = 0.f;
    int32 StrikesTaken = 0;
    FMythicRateAttribute Shield;
    float MaxShield = 0.f;
    FMythicRateAttribute Stamina;
    float MaxStamina = 0.f;
    FMythicMetabolism Needs;
    float Strain = 0.f;
    float EffectivePressure = 0.f;
    float MovementMultiplier = 1.f;
    float Buildups[FMythicStatusMeters::Count] = {};
    FMythicEntityLifeState Life;

    bool IsSet() const { return Health.Value > 0.f; }
    FMythicMovementProjection ProjectMovement(TConstArrayView<FMythicStatusSpill> Groups, double Now) const;
};

/** Transient GAS input or output. The Mass row holds only fixed-width values and its spill slot. */
struct MYTHIC_API FMythicCondition : FMythicConditionValues {
    TArray<FMythicStatusSpill> Statuses;
    FMythicRecovery Recovery;
    /** Clock instant of the first lethal pulse, or unset if the target survives all existing effects. */
    TOptional<double> LethalDeadline() const;
    bool Capture(UMythicAbilitySystemComponent &ASC, FName *OutFailure = nullptr);
    bool Restore(UMythicAbilitySystemComponent &ASC) const;
};
