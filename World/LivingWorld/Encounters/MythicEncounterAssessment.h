#pragma once

#include "CoreMinimal.h"

class AActor;
class UMythicLivingWorldSubsystem;

struct FMythicEncounterCondition {
    float Strength = 1.0f;
    float Readiness = 1.0f;
    float Strain = 0.0f;
};

struct FMythicEncounterAssessment {
    float Advantage = 0.0f;
    float Risk = 0.0f;
};

namespace MythicEncounter {
    MYTHIC_API FMythicEncounterCondition ReadCondition(const AActor &Actor, const UMythicLivingWorldSubsystem *LivingWorld);
    MYTHIC_API FMythicEncounterAssessment Assess(float Threat, float Pressure, float FriendlyStrength, float OpposingStrength);
}
