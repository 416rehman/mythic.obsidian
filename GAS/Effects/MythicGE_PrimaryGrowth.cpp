// Copyright Stellar Games. All Rights Reserved.

#include "GAS/Effects/MythicGE_PrimaryGrowth.h"

#include "GAS/Executions/MythicMMC_PrimaryFromLevel.h"
#include "Stats/MythicTags_Stats.h"

UMythicGE_PrimaryGrowth::UMythicGE_PrimaryGrowth() {
    Lifetime = EMassEffectLifetime::Infinite;
    Modifiers = {
        {STAT_POWER, EMassAbilityOperation::AddBase, FMythicEffectAmount::CalculatedBy(UMythicMMC_PowerFromLevel::StaticClass())},
        {STAT_STRENGTH, EMassAbilityOperation::AddBase, FMythicEffectAmount::CalculatedBy(UMythicMMC_StrengthFromLevel::StaticClass())}
    };
}
