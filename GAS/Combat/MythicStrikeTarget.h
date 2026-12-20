#pragma once

#include "Engine/HitResult.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityPresentationTypes.h"

struct FMythicCombatCapsule;
struct FMythicCombatQueryHit;
struct FMythicCombatQueryFilter;
struct FMythicWeaponHitSample;

// A player generation or a Mass serial protects the target through windup.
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
    bool WeaponContact(const UWorld &World, const FMythicWeaponHitSample &Shape, FMythicCombatQueryFilter Filter,
        FMythicCombatQueryHit &Out) const;
    static bool NaturalContact(const FTransform& Frame, const FMythicCombatCapsule& Target, float Reach, FMythicCombatQueryHit& Hit);
};

struct FMythicMassContact {
    FMythicStrikeTarget Target;
    FHitResult Trace;
    int32 ActorsBefore = 0;
};
