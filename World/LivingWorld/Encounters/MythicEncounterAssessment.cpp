#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

const FMythicEncounterTuning &MythicEncounter::GetTuning() {
    return GetDefault<UMythicCombatSettings>()->Encounter;
}

FMythicEncounterCondition MythicEncounter::MakeCondition(const FMythicEncounterVitals &Vitals, float CapabilityExponent,
                                                         const FMythicEncounterTuning &Tuning) {
    const FMythicEncounterAssessmentTuning &Rules = Tuning.Assessment;
    const float Strain = FMath::Clamp(Vitals.Strain, 0.0f, 1.0f);
    const float Readiness = FMath::Clamp(FMath::Lerp(Rules.HealthReadinessFloor, 1.0f, FMath::Clamp(Vitals.HealthFraction, 0.0f, 1.0f))
        * FMath::Lerp(Rules.StaminaReadinessFloor, 1.0f, FMath::Clamp(Vitals.StaminaFraction, 0.0f, 1.0f))
        * (1.0f - Rules.StrainReadinessLoss * Strain), 0.0f, 1.0f);
    const float Pressure = FMath::IsFinite(Vitals.EffectivePressure) ? static_cast<float>(FMath::Max(0.0, Vitals.EffectivePressure)) : 0.0f;
    // A combatant that cannot fight brings nothing, whatever the exponent.
    const float Capability = Pressure > 0.0f ? FMath::Pow(Pressure, FMath::Max(0.0f, CapabilityExponent)) : 0.0f;
    return {Capability * Readiness, Readiness, Strain, Capability, Vitals.bShowsFire};
}

FMythicEncounterCondition MythicEncounter::ReadCondition(const AActor &Actor, const UMythicLivingWorldSubsystem *LivingWorld,
                                                        float CapabilityExponent, const FMythicEncounterTuning &Tuning) {
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Actor);
    if (!Life || Life->IsDead() || Life->IsDowned()) {
        return {0.0f, 0.0f, 0.0f, 0.0f};
    }

    const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor);
    const auto *Utility = ASC ? ASC->GetSet<UMythicAttributeSet_Utility>() : nullptr;
    FMythicEncounterVitals Vitals;
    Vitals.HealthFraction = Life->GetHealthNormalized();
    Vitals.StaminaFraction = Utility && Utility->GetMaxStamina() > 0.0f ? Utility->GetCurrentStamina() / Utility->GetMaxStamina() : 1.0f;
    Vitals.bShowsFire = ASC && ASC->HasAnyMatchingGameplayTags(UMythicDecisionSettings::Get().FireSignals);
    Vitals.Strain = LivingWorld ? LivingWorld->ReadRecentEncounterStrain(Actor, ASC) : 0.0f;
    if (const UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(ASC)) {
        Vitals.EffectivePressure = MythicASC->GetCachedEffectivePressure(&Actor, &Actor);
    }
    else {
        Vitals.EffectivePressure = FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(
            FMythicCombatPresentationProjectionRules::BuildAuthorityPressureSnapshot(&Actor, &Actor, ASC));
    }
    return MakeCondition(Vitals, CapabilityExponent, Tuning);
}

FMythicEncounterAssessment MythicEncounter::Assess(float Threat, float Pressure, float FriendlyStrength, float OpposingStrength,
                                                   const FMythicEncounterTuning &Tuning) {
    const FMythicEncounterAssessmentTuning &Rules = Tuning.Assessment;
    const float Friendly = FMath::Max(0.0f, FriendlyStrength);
    const float Opposing = FMath::Max(0.0f, OpposingStrength);
    const float Combined = Friendly + Opposing;
    const float Advantage = Combined > UE_SMALL_NUMBER ? (Friendly - Opposing) / Combined : 0.0f;
    const float Risk = FMath::Clamp(Threat * (1.0f - Rules.RiskAdvantageWeight * Advantage) + Rules.RiskPressureWeight * Pressure, 0.0f, 1.0f);
    return {Advantage, Risk};
}

MythicEncounter::FWound::FWound(float HealthLost, float MaximumHealth, float Weight, bool bLethal) {
    const float Share = FMath::Min(1.f, (HealthLost / FMath::Max(1.f, MaximumHealth)) * Weight);
    if (Share <= 0.f) return;
    const auto &Tuning = GetTuning();
    Attacker = AttackerStrain(Share, bLethal, Tuning);
    Victim = VictimStrain(Share, Tuning);
    HerdThreat = HerdThreatFromWound(Share, Tuning);
}

float MythicEncounter::VictimStrain(float HealthLostFraction, const FMythicEncounterTuning &Tuning) {
    return Tuning.Strain.VictimPerHealthLost * FMath::Clamp(HealthLostFraction, 0.0f, 1.0f);
}

float MythicEncounter::AttackerStrain(float HealthRemovedFraction, bool bLethal, const FMythicEncounterTuning &Tuning) {
    const FMythicEncounterStrainTuning &Rules = Tuning.Strain;
    return Rules.AttackerPerHit + Rules.AttackerPerHealthRemoved * FMath::Clamp(HealthRemovedFraction, 0.0f, 1.0f)
        + (bLethal ? Rules.AttackerPerKill : 0.0f);
}

float MythicEncounter::DecayStrain(float Strain, double ElapsedSeconds, const FMythicEncounterTuning &Tuning) {
    const float RecoverySeconds = FMath::Max(Tuning.Strain.RecoverySeconds, UE_KINDA_SMALL_NUMBER);
    return FMath::Max(0.0f, Strain - static_cast<float>(FMath::Max(0.0, ElapsedSeconds)) / RecoverySeconds);
}

float MythicEncounter::HerdThreatFromWound(float HealthLostFraction, const FMythicEncounterTuning &Tuning) {
    return Tuning.Utility.HerdThreatPerHealthLost * FMath::Clamp(HealthLostFraction, 0.0f, 1.0f);
}

void FMythicEncounterUtilityInput::ReadStance(const FMythicStance& Stance, const FMythicEncounterBias& Bias,
                                                const FMythicEncounterUtilityTuning& Rules) {
    Grievance = Stance.Grievance;
    FightBias = Stance.FightBias;
    Predation = Stance.Weights.Predation * Bias.Appetite;
    Competition = Stance.Weights.Competition;
    Threat = FMath::Max3(Stance.Weights.Threat * Bias.Caution, Grievance * Rules.ThreatenedThreat,
        bHitUs ? Rules.StruckThreat : bThreatening ? Rules.ThreatenedThreat : 0.f);
    Care = bYoungNearby && Threat > 0.f && Proximity >= Rules.UnderAttackProximity ? Bias.Care : 0.f;
    if (bTargetShowsFire) Threat = FMath::Min(1.f, Threat + Bias.FireRisk);
}

FMythicEncounterUtilityChoice ChooseMythicEncounterUtility(const FMythicEncounterUtilityInput &Input, const FMythicEncounterTuning &Tuning) {
    using Mode = EMythicEncounterMode;
    const FMythicEncounterUtilityTuning &Rules = Tuning.Utility;
    const bool bUnderAttack = Input.bHitUs || Input.bHitAlly || (Input.bThreatening && Input.Proximity >= Rules.UnderAttackProximity);
    const float Intrusion = Input.bHomeIntrusion ? Rules.IntrusionStake + Rules.IntrusionStakePerAggression * Input.Aggression : 0.0f;
    const float Personal = Input.bOrdered ? Rules.OrderedStake : Input.bHitUs ? Rules.StruckStake : Input.bHitAlly ? Rules.AllyStruckStake
        : bUnderAttack ? Rules.UnderAttackStake : Rules.UnderAttackStake * Input.Grievance;
    const float Defense = FMath::Max(Personal, Rules.AllyStruckStake * Input.Care);
    const float Stake = FMath::Max(Intrusion, Defense);
    const float Interest = FMath::Max3(Input.Threat, Input.Competition, Stake);
    const float Approach = Input.Approach * Interest;
    const float Resolve = Rules.ResolveWeight * Stake * Input.Readiness * FMath::Max(0.0f, Input.Advantage + Rules.ResolveAdvantageOffset);
    const float Danger = (Input.Risk * (Rules.DangerRiskBase + Rules.DangerRiskPerProximity * Input.Proximity
            + Rules.DangerRiskPerFatigue * (1.0f - Input.Readiness)) + Rules.DangerPerApproach * Approach
        + (Input.bThreatening ? Rules.DangerWhenThreatened : 0.0f) + (Input.bHitUs ? Rules.DangerWhenStruck : 0.0f)
        + (Input.bHitAlly ? Rules.DangerWhenAllyStruck : 0.0f) + (Input.bReported ? Rules.DangerWhenReported : 0.0f) - Resolve) * (1.f - Input.FightBias);
    FMythicEncounterUtilityChoice Choice{Mode::Idle, Rules.MinimumInterest, Stake};
    const auto Consider = [&](Mode CandidateMode, float Utility) {
        const float Score = Utility + (Utility > Rules.MinimumInterest && CandidateMode == Input.PreviousMode ? Rules.TargetCommitment : 0.0f);
        if (Score > Choice.Utility) {
            Choice = {CandidateMode, Score, Stake};
        }
    };

    if (Interest > 0.0f || Input.bReported) {
        if (Danger >= Rules.FleeDanger) {
            Consider(Mode::Flee, Danger);
        } else if (Danger >= Rules.AvoidDanger) {
            Consider(Mode::Avoid, Rules.AvoidUtilityScale * Danger + Rules.AvoidUtilityBias);
        }
        if (Input.bSeen || Input.bOrdered) {
            Consider(Mode::Watch, Rules.WatchInterestWeight * (Input.Threat + Input.Competition)
                * FMath::Lerp(Rules.WatchProximityFloor, 1.0f, Input.Proximity) + Rules.WatchApproachWeight * Approach
                + Rules.WatchStakeWeight * Stake + Rules.WatchRiskWeight * Input.Risk + (Input.bOrdered ? Rules.MinimumInterest : 0.0f));
        }
    }
    if (!Input.bCanEngage || !Input.bSeen) {
        return Choice;
    }

    const float Drive = Input.Temperament * Input.Readiness * (1.f + Input.FightBias);
    if (Input.Predation > 0.0f && Input.HuntDrive >= Rules.MinimumHuntDrive) {
        const float Opportunity = Input.Predation * FMath::Lerp(Rules.HuntOpportunityFloor, 1.0f, Input.HuntDrive)
            * FMath::Lerp(Rules.HuntProximityFloor, 1.0f, Input.Proximity);
        Consider(Mode::Hunt, Opportunity * Drive + Rules.HuntAdvantageWeight * Input.Advantage - Rules.HuntRiskWeight * Input.Risk);
    }
    if (Intrusion > 0.0f && Input.Competition > 0.0f
        && (Input.Proximity >= Rules.ContestMinimumProximity || Approach >= Rules.ContestMinimumApproach)) {
        const float Opportunity = Intrusion * (Rules.ContestCompetitionBase + Rules.ContestCompetitionWeight * Input.Competition)
            * FMath::Lerp(Rules.ContestProximityFloor, 1.0f, Input.Proximity);
        Consider(Mode::Contest, Opportunity * Drive + Rules.ContestAdvantageWeight * Input.Advantage - Rules.ContestRiskWeight * Input.Risk);
    }
    if (Defense > 0.0f) {
        Consider(Mode::Defend, Defense * FMath::Lerp(Rules.DefendProximityFloor, 1.0f, Input.Proximity) * Drive
            + Rules.DefendAdvantageWeight * Input.Advantage - Rules.DefendRiskWeight * Input.Risk
            + (Input.bOrdered ? Rules.DefendOrderedBonus : 0.0f));
    }
    return Choice;
}
