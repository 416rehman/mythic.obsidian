#pragma once

#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityPresentationTypes.h"

struct FMythicCombatCapsule;
struct FMythicCombatQueryHit;

// Keep a public player generation or a Mass serial through windup. A target needs GAS only at contact.
struct MYTHIC_API FMythicStrikeTarget {
    FMythicStrikeTarget() = default;
    FMythicStrikeTarget(const FMythicEntityInstanceHandle& Player);
    FMythicStrikeTarget(FMassEntityHandle Row, const FMythicEntityId& Expected) : Id(Expected), Entity(Row) {}

    FMythicEntityId Id;
    FMassEntityHandle Entity;
    FMythicEntityInstanceHandle Presentation;

    bool IsSet() const { return Id.IsValid() && (Entity.IsSet() || Presentation.IsValid()); }
    AActor* GetActor() const;
    bool Resolve(const UWorld& World, FMythicCombatCapsule& Out) const;
    bool Matches(const AActor* Victim) const;
    static bool NaturalContact(const FTransform& Frame, const FMythicCombatCapsule& Target, float Reach, FMythicCombatQueryHit& Hit);
};
