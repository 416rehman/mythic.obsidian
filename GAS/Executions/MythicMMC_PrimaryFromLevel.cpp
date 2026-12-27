// Copyright Stellar Games. All Rights Reserved.

#include "GAS/Executions/MythicMMC_PrimaryFromLevel.h"

#include "Algo/BinarySearch.h"
#include "MassAbilities/ModifierPlan.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"

namespace {
/** The first half of Params holds the XP where each level begins. The second half holds what the level adds. */
bool AddGrowth(float &Amount, TConstArrayView<float> Args, TConstArrayView<float> Params) {
    const int32 Levels = Params.Num() / 2;
    Amount = Params[Levels + FMath::Max(0, Algo::UpperBound(Params.Left(Levels), Args[0]) - 1)];
    return true;
}
}

bool UMythicMMC_PrimaryFromLevel::Bind(const FMythicEffectModifier &Mod, TArray<FMythicStat> &Keys,
        UE::MassAbilities::FModifierCalculation &Out) const {
    const auto *Combat = UProficiencyDefinition::FindByProgressAttribute(STAT_COMBAT_PROFICIENCY);
    if (!Combat || Mod.Operation != EMassAbilityOperation::AddBase) return false;
    const int32 Levels = FMath::Max(1, Combat->MaxLevel);
    Out.Compute = AddGrowth;
    Out.Reads = {Keys.AddUnique(STAT_COMBAT_PROFICIENCY)};
    Out.Parameters.Reserve(Levels * 2);
    for (int32 Level = 1; Level <= Levels; ++Level) Out.Parameters.Add(UProficiencyDefinition::CalcCumulativeXPForLevel(Level, Combat));
    for (int32 Level = 1; Level <= Levels; ++Level) Out.Parameters.Add(GrowthAtLevel(Level));
    return true;
}

float UMythicMMC_PrimaryFromLevel::GrowthAtLevel(int32 Level) const {
    const FCurveTableRowHandle *Curve = GetGrowthCurve();
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    if (!Curve || Curve->IsNull() || !Settings || Level <= 1) return 0.f;

    // The seed already includes the first level. Primary stats advance in whole points.
    const float Tail = Settings->PlayerPrimaryTailGrowth;
    return FMath::RoundToFloat(MythicCombat::SampleOpenEnded(*Curve, Level, Tail) - MythicCombat::SampleOpenEnded(*Curve, 1.0f, Tail));
}

const FCurveTableRowHandle *UMythicMMC_PowerFromLevel::GetGrowthCurve() const {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    return Settings ? &Settings->PlayerPowerCurve : nullptr;
}

const FCurveTableRowHandle *UMythicMMC_StrengthFromLevel::GetGrowthCurve() const {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    return Settings ? &Settings->PlayerStrengthCurve : nullptr;
}
