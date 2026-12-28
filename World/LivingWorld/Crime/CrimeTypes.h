#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "CrimeTypes.generated.h"

struct FMythicBelief;

UENUM()
enum class EMythicViolenceDisposition : uint8 { None, Unlawful, SelfDefense, ExemptTarget, Unattributed, DefenseOfOthers };

/** What one faction makes of one act. A crime counts only once somebody has brought it to that faction's law. */
struct MYTHIC_API FMythicVerdict {
    FGuid Incident;
    FMythicEntityId Culprit;
    /** Whom or what it happened to. Unset for an act against a whole faction. */
    FMythicEntityId Subject;
    FMythicFactionId Faction;
    FGameplayTag Act;
    /** Unset for a good deed and for a slight that no law forbids. */
    FGameplayTag Crime;
    /** True for the side that it was done to. Its friends and enemies take sides. */
    bool bWronged = false;
    /** Points of standing that it moves, below zero for a crime. */
    float Standing = 0.f;
    /** Coins that the culprit owes for it. */
    int32 Price = 0;
    FMythicCellCoord Cell;
    double Time = 0.;

    /** True when Fact is what somebody who saw it would remember. */
    bool IsAbout(const FMythicBelief& Fact) const;
};
