#include "GAS/Executions/MythicMMC_StatContribution.h"

#include "GAS/MythicStatContribution.h"
#include "MassAbilities/ModifierPlan.h"
#include "Settings/MythicCombatSettings.h"

namespace {
bool AddContributions(float &Factor, TConstArrayView<float> Args, TConstArrayView<float> Params) {
    float Sum = 0.f;
    int32 I = 0;
    for (float Value : Args) {
        Sum += FMythicStatContributionRules::ResolveBonus(Value, Params[I], Params[I + 1], Params[I + 2]);
        I += 3;
    }
    Factor = UMythicMMC_StatContribution::MakeMultiplicativeFactor(Sum);
    return true;
}
}

float UMythicMMC_StatContribution::MakeMultiplicativeFactor(const float Contribution) {
    const float Factor = 1.0f + Contribution;
    return FMath::IsFinite(Factor) && Factor > 0.0f ? Factor : 1.0f;
}

bool UMythicMMC_StatContribution::Bind(const FMythicEffectModifier &Mod, TArray<FMythicStat> &Keys,
        UE::MassAbilities::FModifierCalculation &Out) const {
    if (Mod.Operation != EMassAbilityOperation::MultiplyAdditive || Mod.Stat != TargetAttribute) return false;
    UE::MassAbilities::FModifierCalculation Sum;
    Sum.Compute = AddContributions;
    for (const auto &Row : GetDefault<UMythicCombatSettings>()->StatContributions.Contributions) {
        if (Row.TargetAttribute != Mod.Stat || !FMythicStatContributionRules::IsRowLive(Row)) continue;
        Sum.Reads.Add(Keys.AddUnique(Row.SourceStat));
        Sum.Parameters.Append({Row.PerPoint, Row.SoftCapBonus, Row.CeilingBonus});
    }
    if (Sum.Reads.IsEmpty()) return false;
    Out = MoveTemp(Sum);
    return true;
}
