// Copyright Stellar Games. All Rights Reserved.

#include "GAS/Combat/MythicWeaponOffenseProjection.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicStatDiminishing.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"

namespace {
bool ResolveWeaponClassBonusAttribute(
    const FGameplayTagContainer &SourceTags,
    FGameplayTag &OutWeaponClassTag,
    const FMythicStat *&OutBonusAttribute) {
    OutWeaponClassTag = FGameplayTag();
    OutBonusAttribute = nullptr;

    if (!SourceTags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)) {
        return true;
    }

    struct FWeaponClassBinding {
        FGameplayTag Tag;
        FMythicStat BonusAttribute;
    };
    static const FWeaponClassBinding Bindings[] = {
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD, STAT_BONUS_SWORD_DAMAGE},
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE, STAT_BONUS_AXE_DAMAGE},
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_DAGGERS, STAT_BONUS_DAGGER_DAMAGE},
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SICKLE, STAT_BONUS_SICKLE_DAMAGE},
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SPEAR, STAT_BONUS_SPEAR_DAMAGE},
        {ITEMIZATION_TYPE_EQUIPMENT_WEAPON_HAMMER, STAT_BONUS_HAMMER_DAMAGE},
    };

    int32 MatchCount = 0;
    for (const FWeaponClassBinding &Binding : Bindings) {
        if (!SourceTags.HasTagExact(Binding.Tag)) {
            continue;
        }
        ++MatchCount;
        OutWeaponClassTag = Binding.Tag;
        OutBonusAttribute = &Binding.BonusAttribute;
    }
    if (MatchCount != 1) {
        OutWeaponClassTag = FGameplayTag();
        OutBonusAttribute = nullptr;
        return false;
    }
    return true;
}
}

namespace MythicCombat {
bool ResolveWeaponDamageProjection(
    const float DamagePerHit,
    const FGameplayTagContainer &AttackSourceTags,
    TFunctionRef<float(const FMythicStat &)> ReadSourceStat,
    FMythicWeaponDamageProjection &OutProjection) {
    OutProjection = FMythicWeaponDamageProjection();

    FMythicWeaponDamageProjection Candidate;
    if (!ResolveWeaponDamageRange(
            DamagePerHit,
            Candidate.BaseMinimumDamage,
            Candidate.BaseMaximumDamage,
            Candidate.BaseAverageDamage)) {
        return false;
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();

    bool bReadInvalidSourceStat = false;
    const auto ReadFiniteSourceStat =
        [&ReadSourceStat, &bReadInvalidSourceStat](const FMythicStat &Attribute) {
            const float Value = ReadSourceStat(Attribute);
            if (!FMath::IsFinite(Value)) {
                bReadInvalidSourceStat = true;
                return 0.0f;
            }
            return Value;
        };

    Candidate.PrimaryStatBonusFraction = FMythicStatContributionRules::ResolveTarget(
        Settings->StatContributions.Contributions,
        STAT_DAMAGE_PER_HIT,
        ReadFiniteSourceStat);
    const float PrimaryFactor = 1.0f + Candidate.PrimaryStatBonusFraction;
    if (bReadInvalidSourceStat || !FMath::IsFinite(PrimaryFactor) || PrimaryFactor < 0.0f) {
        return false;
    }

    Candidate.PrimaryAdjustedMinimumDamage = Candidate.BaseMinimumDamage * PrimaryFactor;
    Candidate.PrimaryAdjustedMaximumDamage = Candidate.BaseMaximumDamage * PrimaryFactor;
    Candidate.PrimaryAdjustedAverageDamage = Candidate.BaseAverageDamage * PrimaryFactor;

    const FMythicStat *WeaponBonusAttribute = nullptr;
    if (!ResolveWeaponClassBonusAttribute(
            AttackSourceTags,
            Candidate.WeaponClassTag,
            WeaponBonusAttribute)) {
        return false;
    }
    if (WeaponBonusAttribute) {
        const float RawWeaponClassBonus = ReadFiniteSourceStat(*WeaponBonusAttribute);
        Candidate.WeaponClassBonusMultiplier = FMythicStatDiminishingRules::ApplyToBonus(
            Settings->StatDiminishing, *WeaponBonusAttribute, RawWeaponClassBonus);
    }
    if (bReadInvalidSourceStat
        || !FMath::IsFinite(Candidate.WeaponClassBonusMultiplier)
        || Candidate.WeaponClassBonusMultiplier < 0.0f) {
        return false;
    }

    Candidate.EffectiveMinimumDamage =
        Candidate.PrimaryAdjustedMinimumDamage * Candidate.WeaponClassBonusMultiplier;
    Candidate.EffectiveMaximumDamage =
        Candidate.PrimaryAdjustedMaximumDamage * Candidate.WeaponClassBonusMultiplier;
    Candidate.EffectiveAverageDamage =
        Candidate.PrimaryAdjustedAverageDamage * Candidate.WeaponClassBonusMultiplier;
    if (!FMath::IsFinite(Candidate.PrimaryAdjustedMinimumDamage)
        || !FMath::IsFinite(Candidate.PrimaryAdjustedMaximumDamage)
        || !FMath::IsFinite(Candidate.PrimaryAdjustedAverageDamage)
        || !FMath::IsFinite(Candidate.EffectiveMinimumDamage)
        || !FMath::IsFinite(Candidate.EffectiveMaximumDamage)
        || !FMath::IsFinite(Candidate.EffectiveAverageDamage)) {
        return false;
    }

    OutProjection = Candidate;
    return true;
}

bool ResolveWeaponTypeTags(
    const UAttackFragment *AttackFragment,
    FGameplayTagContainer &OutWeaponTypeTags) {
    OutWeaponTypeTags.Reset();
    const UMythicItemInstance *Item = AttackFragment
        ? AttackFragment->GetOwningItemInstance() : nullptr;
    if (!IsValid(Item)) {
        return false;
    }

    Item->AppendTypeTags(OutWeaponTypeTags, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);

    FGameplayTag WeaponClassTag;
    const FMythicStat *BonusAttribute = nullptr;
    if (!ResolveWeaponClassBonusAttribute(
            OutWeaponTypeTags,
            WeaponClassTag,
            BonusAttribute)
        || !WeaponClassTag.IsValid()
        || !BonusAttribute) {
        OutWeaponTypeTags.Reset();
        return false;
    }
    return true;
}

bool ResolveActiveWeaponTypeTags(
    const UMythicCombatComponent *AbilitySystem,
    FGameplayTagContainer &OutWeaponTypeTags,
    float *OutCadence) {
    if (OutCadence) *OutCadence = 0.f;
    const auto *Inventory = IInventoryProviderInterface::FindEquipment(AbilitySystem ? AbilitySystem->GetOwner() : nullptr);
    const auto *Attack = MythicWeaponAction::EquippedAttack(Inventory, false);
    if (!ResolveWeaponTypeTags(Attack, OutWeaponTypeTags)) return false;

    if (OutCadence) {
        const float Seconds = Attack->GetRuntimeNominalAttackCycleDuration();
        if (FMath::IsFinite(Seconds) && Seconds > UE_SMALL_NUMBER) *OutCadence = 1.f / Seconds;
    }
    return true;
}

bool BuildWeaponDamageProjection(
    const UMythicCombatComponent *AbilitySystem,
    FMythicWeaponDamageProjection &OutProjection) {
    OutProjection = FMythicWeaponDamageProjection();
    const FMythicStat &DamageAttribute =
        STAT_DAMAGE_PER_HIT;
    if (!AbilitySystem
        || !AbilitySystem->HasStat(DamageAttribute)) {
        return false;
    }

    FGameplayTagContainer WeaponTypeTags;
    if (!ResolveActiveWeaponTypeTags(AbilitySystem, WeaponTypeTags)) {
        return false;
    }
    return ResolveWeaponDamageProjection(
        UMythicStatComponent::Read(AbilitySystem, DamageAttribute),
        WeaponTypeTags,
        [AbilitySystem](const FMythicStat &Attribute) { return UMythicStatComponent::Read(AbilitySystem, Attribute); },
        OutProjection);
}
}
