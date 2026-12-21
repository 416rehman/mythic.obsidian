#pragma once

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "MassAbilities/Execution.h"
#include "GAS/Executions/MythicMassImpact.h"

class UMythicCombatSettings;

namespace MythicPaymentStudy {
using namespace UE::MassAbilities;

using MythicMassCombat::FBalance;

struct FImpactExecution : MythicMassCombat::FImpactExecution {
    static constexpr float CriticalScale = 2.f;
    static float Multiplier(const UMythicCombatSettings &Settings);
};

struct FPayments {
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;

    bool Compile() {
        FString Error;
        Execution.Reserve(FBalance::Count);
        return Plan.Compile(FBalance::Count, {}, Error);
    }

    bool Initialize(FBalance &Row, float Health, float Shield) {
        Row.Values[FBalance::Shield].Base = Shield;
        Row.Values[FBalance::Health].Base = Health;
        return Plan.Evaluate(Row.Values, {}, Work);
    }

    bool Pay(FBalance &Row, const FMythicDamagePayment &Payment) {
        if (Payment.Total <= 0.f) return true;
        const FExecutedModifier Outputs[] = {
            {FBalance::Shield, EModifierOp::AddBase, -Payment.Shield},
            {FBalance::Health, EModifierOp::AddBase, -Payment.Health()}
        };
        return Execution.Apply(Plan, Row.Values, {}, Work, Outputs, 1, [&](int32 Slot, float &Base) {
            // This comparison has no regeneration between impacts, so the previous balance is an upper bound.
            Base = FMath::Clamp(Base, 0.f, Row.Values[Slot].Current);
            return true;
        });
    }
};
}
