#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

#include "AbilitySystemGlobals.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Components/CapsuleComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

FMythicEncounterCondition MythicEncounter::ReadCondition(const AActor &Actor, const UMythicLivingWorldSubsystem *LivingWorld) {
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Actor);
    if (!Life || Life->IsDead() || Life->IsDowned()) {
        return {0.0f, 0.0f, 0.0f};
    }

    const auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor);
    const auto *Utility = ASC ? ASC->GetSet<UMythicAttributeSet_Utility>() : nullptr;
    const float Stamina = Utility && Utility->GetMaxStamina() > 0.0f
        ? FMath::Clamp(Utility->GetCurrentStamina() / Utility->GetMaxStamina(), 0.0f, 1.0f) : 1.0f;
    const float Strain = LivingWorld ? LivingWorld->ReadRecentEncounterStrain(Actor) : 0.0f;
    const float Readiness = FMath::Clamp((0.20f + 0.80f * Life->GetHealthNormalized())
        * (0.35f + 0.65f * Stamina) * (1.0f - 0.65f * Strain), 0.0f, 1.0f);

    const auto *Character = Cast<ACharacter>(&Actor);
    const auto *Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
    const float Size = Capsule ? FMath::Clamp(Capsule->GetScaledCapsuleHalfHeight() / 90.0f, 0.25f, 1.60f) : 1.0f;
    const auto *NPC = Cast<AMythicNPCCharacter>(&Actor);
    const float Capability = NPC && (NPC->IsUnarmedCivilian() || !NPC->GetAttackAbility()) ? 0.25f : 1.0f;
    return {Size * Capability * Readiness, Readiness, Strain};
}

FMythicEncounterAssessment MythicEncounter::Assess(float Threat, float Pressure, float FriendlyStrength, float OpposingStrength) {
    const float Friendly = FMath::Max(0.0f, FriendlyStrength);
    const float Opposing = FMath::Max(0.0f, OpposingStrength);
    const float Combined = Friendly + Opposing;
    const float Advantage = Combined > UE_SMALL_NUMBER ? (Friendly - Opposing) / Combined : 0.0f;
    const float Risk = FMath::Clamp(Threat * (1.0f - 0.72f * Advantage) + 0.22f * Pressure, 0.0f, 1.0f);
    return {Advantage, Risk};
}
