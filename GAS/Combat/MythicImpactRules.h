#pragma once

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicTags_GAS.h"
#include "MassAbilityLoadout.h"

struct FMythicImpactRules {
    TMap<FGameplayTag, float> Measurements;
    UE::MassAbilities::FOutcomeSelection Decisions;

    void Evaluate(const UE::MassAbilities::FAbilityLoadout &Loadout, UE::MassAbilities::FParticipant Source,
            UE::MassAbilities::FParticipant Target, const FMassAbilityContext &Event, const FVector &Origin,
            const FTransform &Recipient, const FHitResult *Trace = nullptr) {
        Measurements.Reset();
        FVector Travel = MythicCombat::Travel(Trace);
        if (Travel.IsNearlyZero()) Travel = Recipient.GetLocation() - Origin;
        if (!Travel.ContainsNaN()) {
            const auto Direction = Travel.GetSafeNormal();
            if (!Direction.IsZero()) {
                Measurements.Add(GAS_MEASURE_IMPACT_FACING, MythicCombat::IncomingFacing(Direction, Recipient.GetRotation().GetForwardVector()));
            }
            Measurements.Add(GAS_MEASURE_IMPACT_DISTANCE, float(Travel.Size()));
        }
        Loadout.Decide(Source, Target, Event, Measurements, Decisions);
    }

    FMythicHitIntent Intent(FGameplayTag Type) const {
        const auto *Choice = Decisions.Find(Type);
        return Choice ? FMythicHitIntent{Choice->Guaranteed(), true} : FMythicHitIntent{};
    }
};

#endif
