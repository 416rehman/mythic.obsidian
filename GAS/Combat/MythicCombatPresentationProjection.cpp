#include "GAS/Combat/MythicCombatPresentationProjection.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "AI/MythicTags_AI.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Settings/MythicCombatSettings.h"

namespace {
float ReadCombatAttribute(const UAbilitySystemComponent *AbilitySystem,
                          const FGameplayAttribute &Attribute,
                          const float Fallback = 0.0f) {
    return AbilitySystem && Attribute.IsValid()
        && AbilitySystem->HasAttributeSetForAttribute(Attribute)
        ? AbilitySystem->GetNumericAttribute(Attribute) : Fallback;
}

bool IsCombatCapable(const AActor *Actor,
                     const UAbilitySystemComponent *AbilitySystem) {
    if (const auto *Husk = Cast<AMythicNpcHusk>(Actor)) return Husk->GetAttackClass() != nullptr;
    if (const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(Actor)) {
        return NPC->GetAttackAbility() != nullptr;
    }
    if (const APawn *Pawn = Cast<APawn>(Actor);
        Pawn && Pawn->IsPlayerControlled()) {
        return true;
    }
    return AbilitySystem
        && AbilitySystem->HasAttributeSetForAttribute(
            UMythicAttributeSet_Life::GetMaxHealthAttribute())
        && AbilitySystem->HasAttributeSetForAttribute(
            UMythicAttributeSet_Offense::GetDamagePerHitAttribute())
        && ReadCombatAttribute(
            AbilitySystem,
            UMythicAttributeSet_Life::GetMaxHealthAttribute()) > 0.0f
        && ReadCombatAttribute(
            AbilitySystem,
            UMythicAttributeSet_Offense::GetDamagePerHitAttribute()) > 0.0f;
}
}

UAbilitySystemComponent *
FMythicCombatPresentationProjectionRules::ResolveAbilitySystem(AActor *Actor) {
    const IAbilitySystemInterface *AbilitySystemOwner =
        Cast<IAbilitySystemInterface>(Actor);
    return AbilitySystemOwner
        ? AbilitySystemOwner->GetAbilitySystemComponent() : nullptr;
}

EMythicPresentedCombatRank
FMythicCombatPresentationProjectionRules::ResolveAuthorityNpcPresentedCombatRank(
    const AMythicNPCCharacter *NPC) {
    if (!IsValid(NPC) || !NPC->HasAuthority()) {
        return EMythicPresentedCombatRank::Unknown;
    }

    const FGameplayTag EnemyTier = NPC->GetEnemyTier();
    if (EnemyTier.MatchesTagExact(AI_TIER_NORMAL)) {
        return EMythicPresentedCombatRank::Standard;
    }
    if (EnemyTier.MatchesTagExact(AI_TIER_SUPERIOR)) {
        return EMythicPresentedCombatRank::Superior;
    }
    if (EnemyTier.MatchesTagExact(AI_TIER_ELITE)) {
        return EMythicPresentedCombatRank::Elite;
    }
    if (EnemyTier.MatchesTagExact(AI_TIER_CHAMPION)) {
        return EMythicPresentedCombatRank::Champion;
    }
    if (EnemyTier.MatchesTagExact(AI_TIER_BOSS)) {
        return EMythicPresentedCombatRank::Boss;
    }
    return EMythicPresentedCombatRank::Unknown;
}

bool FMythicCombatPresentationProjectionRules::HasPublicCombatCommitment(
    const AActor *SubjectActor,
    const UAbilitySystemComponent *SubjectAbilitySystem,
    const APawn *ViewerPawn) {
    if (!IsValid(SubjectActor) || !IsValid(ViewerPawn)
        || SubjectActor == ViewerPawn) {
        return false;
    }
    if (SubjectAbilitySystem
        && SubjectAbilitySystem->HasMatchingGameplayTag(GAS_STATE_INCOMBAT)) {
        return true;
    }
    const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(SubjectActor);
    return NPC && NPC->HasAuthority() && NPC->GetEngagedTarget() == ViewerPawn;
}

FMythicCombatPressureSnapshot
FMythicCombatPresentationProjectionRules::BuildAuthorityPressureSnapshot(
    const UObject *WorldContext, const AActor *Actor,
    const UAbilitySystemComponent *AbilitySystem) {
    if (const UMythicAbilitySystemComponent *MythicASC =
            Cast<UMythicAbilitySystemComponent>(AbilitySystem)) {
        return MythicASC->GetCachedAuthorityPressureSnapshot(WorldContext, Actor);
    }
    return BuildAuthorityPressureSnapshotUncached(WorldContext, Actor, AbilitySystem);
}

namespace {
template<typename TRead>
FMythicCombatPressureSnapshot ProjectPressure(const UObject* WorldContext, bool bCombatCapable, bool bCanProjectWeaponDamage,
    const FGameplayTagContainer& WeaponTypeTags, float BestCanonicalWeaponCadence, TRead Read) {
    FMythicCombatPressureSnapshot Snapshot;
    Snapshot.bCombatCapable = bCombatCapable;
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float DamagePerHit = Read(UMythicAttributeSet_Offense::GetDamagePerHitAttribute());
    FMythicWeaponDamageProjection WeaponDamage;
    if (bCanProjectWeaponDamage
        && MythicCombat::ResolveWeaponDamageProjection(
            DamagePerHit,
            WeaponTypeTags,
            Read,
            WeaponDamage)) {
        Snapshot.ExpectedDamagePerHit = WeaponDamage.EffectiveAverageDamage;
    }

    const float AttackSpeedBonus = Read(UMythicAttributeSet_Offense::GetAttackSpeedAttribute());
    // The shared rule owns the band, including the no-ceiling case; a second copy here would drift from the
    // swing the player actually gets.
    const float PlayRate = UMythicGameplayAbility::ComputeAttackSpeedPlayRate(
        AttackSpeedBonus,
        Settings->MinAttackSpeedPlayRate,
        Settings->MaxAttackSpeedPlayRate);
    const float FallbackAttacksPerSecond = FMath::IsFinite(Settings->CombatRatingFallbackAttacksPerSecond)
        ? FMath::Clamp(Settings->CombatRatingFallbackAttacksPerSecond, 0.01f, 20.0f)
        : 1.0f;
    const float BaseAttacksPerSecond = BestCanonicalWeaponCadence > 0.0f
        ? BestCanonicalWeaponCadence
        : FallbackAttacksPerSecond;
    Snapshot.AttacksPerSecond = BaseAttacksPerSecond * PlayRate;
    const float RawCriticalHitChance = Read(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute());
    Snapshot.CriticalHitChance = MythicCombat::DiminishProbability(
        RawCriticalHitChance, Settings->ProbabilitySoftCap);
    const float RawCriticalMultiplier = Read(UMythicAttributeSet_Offense::GetCriticalHitDamageAttribute(), 1.0f);
    Snapshot.CriticalDamageMultiplier = FMath::Max(
        1.0f,
        FMythicStatDiminishingRules::ApplyToBonus(
            Settings->StatDiminishing,
            UMythicAttributeSet_Offense::GetCriticalHitDamageAttribute(),
            RawCriticalMultiplier));
    Snapshot.OutgoingDamageMultiplier = FMath::Max(
        0.0f, Read(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(),
            1.0f));
    Snapshot.MaximumHealth = Read(UMythicAttributeSet_Life::GetMaxHealthAttribute());
    Snapshot.MaximumShield = Read(UMythicAttributeSet_Defense::GetMaxShieldAttribute());
    Snapshot.ArmorMitigationFraction =
        AMythicGameState::EvaluateArmorMitigation(
            WorldContext, Read(UMythicAttributeSet_Defense::GetArmorAttribute()));
    Snapshot.DodgeChance = FMath::Clamp(
        Read(UMythicAttributeSet_Defense::GetDodgeChanceAttribute()),
        0.0f, FMath::Max(0.0f, Settings->MaxDodgeChance));
    return Snapshot;
}
}

double FMythicCombatPresentationProjectionRules::EstimateStartingPressure(const UObject* WorldContext,
    TConstArrayView<TSubclassOf<UGameplayEffect>> Effects) {
    // This is an estimate for perception only. Dynamic bonuses, equipment and affixes enter with the first live reading.
    TMap<FGameplayAttribute, float> Defaults;
    for (const auto& Class : Effects) {
        const auto* Effect = Class.GetDefaultObject();
        if (!Effect || Effect->DurationPolicy != EGameplayEffectDurationType::Instant) continue;
        for (const auto& Modifier : Effect->Modifiers) {
            float Value = 0.f;
            if (Modifier.ModifierOp == EGameplayModOp::Override && Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Value)) {
                Defaults.Add(Modifier.Attribute, Value);
            }
        }
    }
    return ComputeEffectivePressure(ProjectPressure(WorldContext, true, true, {}, 0.f,
        [&Defaults](const FGameplayAttribute& Attribute, float Fallback = 0.f) {
            const float* Value = Defaults.Find(Attribute);
            return Value ? *Value : Fallback;
        }));
}

FMythicCombatPressureSnapshot
FMythicCombatPresentationProjectionRules::BuildAuthorityPressureSnapshotUncached(
    const UObject *WorldContext, const AActor *Actor,
    const UAbilitySystemComponent *AbilitySystem) {
    if (!AbilitySystem) return {};
    FGameplayTagContainer Tags;
    float Cadence = 0.f;
    const bool bWeapon = MythicCombat::ResolveActiveWeaponTypeTags(AbilitySystem, Tags, &Cadence);
    const bool bNaturalAttack = Cast<AMythicNPCCharacter>(Actor) || Cast<AMythicNpcHusk>(Actor);
    return ProjectPressure(WorldContext, IsCombatCapable(Actor, AbilitySystem), bWeapon || bNaturalAttack, Tags, Cadence,
        [AbilitySystem](const FGameplayAttribute& Attribute, float Fallback = 0.f) {
            return ReadCombatAttribute(AbilitySystem, Attribute, Fallback);
        });
}

int32 FMythicCombatPresentationProjectionRules::ResolveAuthorityCombatLevel(
    const AActor *Actor, const UAbilitySystemComponent *AbilitySystem) {
    if (const auto *Husk = Cast<AMythicNpcHusk>(Actor)) return FMath::Max(1, Husk->GetCombatLevel());
    if (const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(Actor)) {
        return FMath::Max(1, NPC->GetNPCDataRef().CombatLevel);
    }
    if (!IsValid(AbilitySystem)) {
        return 0;
    }
    bool bFoundLevel = false;
    const int32 Level = UMythicAttributeSet_Proficiencies::GetLevel(
        AbilitySystem, bFoundLevel);
    return bFoundLevel ? FMath::Max(1, Level) : 0;
}

bool FMythicCombatPresentationProjectionPolicy::IsValid() const {
    return FMath::IsFinite(MaximumFocusRangeCentimeters)
        && MaximumFocusRangeCentimeters >= 100.0f
        && MaximumFocusRangeCentimeters <= 20000.0f
        && FMath::IsFinite(MinimumFocusViewDot)
        && MinimumFocusViewDot >= -1.0f && MinimumFocusViewDot <= 1.0f
        && LineOfSightTraceChannel >= ECC_WorldStatic
        && LineOfSightTraceChannel < ECC_MAX
        && FMath::IsFinite(MinimumClientRequestIntervalSeconds)
        && MinimumClientRequestIntervalSeconds >= 0.02f
        && MinimumClientRequestIntervalSeconds <= 0.50f
        && FMath::IsFinite(AuthorityRefreshIntervalSeconds)
        && AuthorityRefreshIntervalSeconds >= 0.10f
        && AuthorityRefreshIntervalSeconds <= 2.0f
        && FMath::IsFinite(PresentationLeaseDurationSeconds)
        && PresentationLeaseDurationSeconds > AuthorityRefreshIntervalSeconds
        && PresentationLeaseDurationSeconds <= 10.0f;
}

double FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(
    const FMythicCombatPressureSnapshot &Snapshot) {
    const float Values[] = {
        Snapshot.ExpectedDamagePerHit,
        Snapshot.AttacksPerSecond,
        Snapshot.CriticalHitChance,
        Snapshot.CriticalDamageMultiplier,
        Snapshot.OutgoingDamageMultiplier,
        Snapshot.MaximumHealth,
        Snapshot.MaximumShield,
        Snapshot.ArmorMitigationFraction,
        Snapshot.DodgeChance,
    };
    for (const float Value : Values) {
        if (!FMath::IsFinite(Value)) {
            return 0.0f;
        }
    }
    if (!Snapshot.bCombatCapable || Snapshot.ExpectedDamagePerHit <= 0.0f
        || Snapshot.AttacksPerSecond <= 0.0f
        || Snapshot.OutgoingDamageMultiplier <= 0.0f) {
        return 0.0f;
    }

    const double Capacity = static_cast<double>(FMath::Max(0.0f, Snapshot.MaximumHealth))
        + static_cast<double>(FMath::Max(0.0f, Snapshot.MaximumShield));
    if (Capacity <= UE_SMALL_NUMBER) {
        return 0.0f;
    }

    const double CriticalChance = static_cast<double>(FMath::Clamp(Snapshot.CriticalHitChance, 0.0f, 1.0f));
    const double CriticalMultiplier = static_cast<double>(FMath::Max(1.0f, Snapshot.CriticalDamageMultiplier));
    const double ExpectedCriticalScale = 1.0 + CriticalChance * (CriticalMultiplier - 1.0);
    const double SustainedOffense = static_cast<double>(Snapshot.ExpectedDamagePerHit)
        * static_cast<double>(Snapshot.AttacksPerSecond)
        * ExpectedCriticalScale
        * static_cast<double>(Snapshot.OutgoingDamageMultiplier);

    const double ArmorPassThrough = 1.0 - static_cast<double>(FMath::Clamp(Snapshot.ArmorMitigationFraction, 0.0f, 0.95f));
    const double DodgePassThrough = 1.0 - static_cast<double>(FMath::Clamp(Snapshot.DodgeChance, 0.0f, 0.95f));
    const double EffectiveSurvivability = Capacity / FMath::Max(ArmorPassThrough * DodgePassThrough, 0.01);
    const double Pressure = SustainedOffense * EffectiveSurvivability;
    if (!FMath::IsFinite(Pressure) || Pressure <= 0.0) {
        return 0.0f;
    }
    return Pressure;
}

bool FMythicCombatPresentationProjectionRules::IsSpatiallyEligible(
    const float DistanceSquared, const float ViewDot, const bool bHasLineOfSight,
    const FMythicCombatPresentationProjectionPolicy &Policy) {
    return Policy.IsValid() && bHasLineOfSight
        && FMath::IsFinite(DistanceSquared) && DistanceSquared >= 0.0f
        && DistanceSquared <= FMath::Square(Policy.MaximumFocusRangeCentimeters)
        && FMath::IsFinite(ViewDot) && ViewDot >= Policy.MinimumFocusViewDot;
}

double FMythicCombatPresentationProjectionRules::GetRequestThrottleDelaySeconds(
    const double NowSeconds, const double LastAcceptedSeconds,
    const float MinimumIntervalSeconds) {
    if (!FMath::IsFinite(NowSeconds) || !FMath::IsFinite(LastAcceptedSeconds)
        || !FMath::IsFinite(MinimumIntervalSeconds)
        || MinimumIntervalSeconds < 0.02f || MinimumIntervalSeconds > 0.50f) {
        return TNumericLimits<double>::Max();
    }
    if (LastAcceptedSeconds == -DBL_MAX) {
        return 0.0;
    }
    return FMath::Max(0.0, static_cast<double>(MinimumIntervalSeconds)
        - FMath::Max(0.0, NowSeconds - LastAcceptedSeconds));
}

uint32 FMythicCombatPresentationProjectionRules::AdvanceNonzeroRevision(
    const uint32 CurrentRevision) {
    const uint32 Next = CurrentRevision + 1u;
    return Next == 0u ? 1u : Next;
}
