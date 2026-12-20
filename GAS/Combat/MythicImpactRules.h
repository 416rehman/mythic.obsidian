#pragma once

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicTags_GAS.h"
#include "MassAbilityLoadout.h"

struct FMythicImpactSample {
    UE::MassAbilities::FParticipant Source;
    UE::MassAbilities::FParticipant Target;
    const FMassAbilityContext &Event;
    const FVector &Origin;
    const FTransform &Recipient;
    const FHitResult *Trace = nullptr;
    const UE::MassAbilities::FEventCapture *Launch = nullptr;
    const FVector *OwnerAtContact = nullptr;
};

struct FMythicImpactRolls {
    MythicCombat::FHitRollKey Key;
    TConstArrayView<FMythicStatusProc> Procs;
    TConstArrayView<float> Chances;
    float SoftCap;
};

struct FMythicImpactRules {
private:
    FGameplayTagContainer Natural;

public:
    FMassAbilityContext Settled;
    TMap<FGameplayTag, float> Measurements;
    UE::MassAbilities::FOutcomeSelection Decisions;

    [[nodiscard]] bool Evaluate(const UE::MassAbilities::FAbilityLoadout &Loadout, UE::MassAbilities::FParticipant Source,
            UE::MassAbilities::FParticipant Target, const FMassAbilityContext &Event, const FVector &Origin,
            const FTransform &Recipient, const FHitResult *Trace = nullptr, const UE::MassAbilities::FEventCapture *Launch = nullptr,
            const FGameplayTagContainer *Rolled = nullptr, const FVector *OwnerAtContact = nullptr,
            const FGameplayTagContainer *Fixed = nullptr) {
        Measurements.Reset();
        if (OwnerAtContact) {
            const auto Facing = MythicCombat::OtherFacingOwner(Recipient.GetRotation().GetForwardVector(),
                *OwnerAtContact - Recipient.GetLocation());
            if (Facing.IsSet()) Measurements.Add(GAS_MEASURE_OTHER_FACING_OWNER, Facing.GetValue());
        }
        FVector Travel = MythicCombat::Travel(Trace);
        if (Travel.IsNearlyZero()) Travel = Recipient.GetLocation() - Origin;
        if (!Travel.ContainsNaN()) {
            const auto Direction = Travel.GetSafeNormal();
            if (!Direction.IsZero()) {
                Measurements.Add(GAS_MEASURE_IMPACT_FACING, MythicCombat::IncomingFacing(Direction, Recipient.GetRotation().GetForwardVector()));
            }
            Measurements.Add(GAS_MEASURE_IMPACT_DISTANCE, float(Travel.Size()));
        }
        return Loadout.Decide(Source, Target, Event, Measurements, Decisions, nullptr, Launch, Rolled, Fixed);
    }

    void RecordPayment(float HealthBefore, float HealthAfter, float ShieldAbsorbed) {
        using FLife = UMythicAttributeSet_Life;
        Measurements.Add(GAS_MEASURE_HEALTH_LOST, FLife::ResolveAppliedHealthDamage(HealthBefore, HealthAfter));
        Measurements.Add(GAS_MEASURE_SHIELD_ABSORBED, FLife::ResolveAppliedShieldDamage(ShieldAbsorbed));
    }

    FMythicHitIntent Intent(FGameplayTag Type, FMythicHitIntent Rolled = {}) const {
        const auto *Choice = Decisions.Find(Type);
        return Choice ? FMythicHitIntent{Choice->Guaranteed(), true} : Rolled;
    }

    bool Resolve(const UE::MassAbilities::FAbilityLoadout &Loadout, const FMythicImpactSample &Hit,
            const FMythicImpactRolls &Rolls, TArrayView<FMythicHitIntent> Results) {
        for (auto &Result : Results) Result = {};
        if (!UMythicDamageCalculation::ResolveCapturedIntents(Rolls.Key, Rolls.Procs, Rolls.Chances, Rolls.SoftCap, Results)) return false;
        const auto Type = [&](int32 Index) { return Index ? Rolls.Procs[Index - 1].Type : GAS_HIT_CRITICAL.GetTag(); };
        Natural.Reset();
        for (int32 I = 0; I < Results.Num(); ++I) if (Results[I].bEnabled) Natural.AddTag(Type(I));
        if (!Evaluate(Loadout, Hit.Source, Hit.Target, Hit.Event, Hit.Origin, Hit.Recipient, Hit.Trace, Hit.Launch,
                &Natural, Hit.OwnerAtContact)) return false;

        Settled.CopyFrom(Hit.Event);
        Settled.Action.AppendTags(Natural);
        Decisions.Apply(Settled.Action);
        for (int32 I = 0; I < Results.Num(); ++I) Results[I] = Intent(Type(I), Results[I]);
        return true;
    }
};

#endif
