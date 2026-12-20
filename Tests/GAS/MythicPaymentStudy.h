#pragma once

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "MassAbilities/Execution.h"
#include "MassAbilityEffectRuntime.h"

class UMythicCombatSettings;
class UMythicItemizationDataRegistrySubsystem;

namespace MythicPaymentStudy {
using namespace UE::MassAbilities;

struct FBalance {
    enum ESlot { Shield, Health, Count };
    FModifierValue Values[Count];

    float GetShield() const { return Values[Shield].Current; }
    float GetHealth() const { return Values[Health].Current; }
};

struct FImpactExecution {
    static constexpr float CriticalScale = 2.f;
    static float Multiplier(const UMythicCombatSettings &Settings);
    enum EEffect { ShieldFirst, Bypass, EffectCount };
    FMassAbilityProgram Program;
    FEffectRuntime Effects{Program};

    static bool Describe(const UMythicItemizationDataRegistrySubsystem &Registry, TArray<FMassAbilityParameter> &Profile,
        TArray<FMassEffectSpec> &Specs, FText &Error);
    bool Compile(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error);
    bool Pay(FMassAbilityRows Rows, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total,
        TArray<FEffectSpend> *Receipts);
    bool Pay(FBalance &Balance, FParticipant Source, FParticipant Target, uint64 Incident, bool bShield, float Total);
};

struct FPayments {
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;
    const FMythicBoundedAttributePair *Bounds[FBalance::Count]{};

    bool Compile() {
        using Defense = UMythicAttributeSet_Defense;
        using Life = UMythicAttributeSet_Life;
        Bounds[FBalance::Shield] = GetDefault<Defense>()->FindBoundedPairByCurrent(Defense::GetShieldAttribute());
        Bounds[FBalance::Health] = GetDefault<Life>()->FindBoundedPairByCurrent(Life::GetHealthAttribute());
        FString Error;
        Execution.Reserve(FBalance::Count);
        return Bounds[FBalance::Shield] && Bounds[FBalance::Health] && Plan.Compile(FBalance::Count, {}, Error);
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
            Base = UMythicAttributeSet::ClampBaseValue(*Bounds[Slot], Base, Row.Values[Slot].Current);
            return true;
        });
    }
};
}
