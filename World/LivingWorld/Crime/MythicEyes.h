#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"

struct FCollisionQueryParams;
struct FMassEntityView;
class UMythicLivingWorldSubsystem;

/** What one NPC can make out from where it stands. */
struct FMythicEyes {
    FVector Eye;
    FVector Facing;
    /** Cosine of the half angle of its view. */
    double Cosine;
    float Reach;

    /** Unset for somebody who sleeps, is down, or is of a kind that cannot tell anybody what it saw. */
    static TOptional<FMythicEyes> Of(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id, double Now);

    /** Where one must look to know who somebody is. Unset for somebody out of the world or out of sight. */
    static TOptional<FVector> FindFace(const UWorld& World, const FMythicEntityId& Id);

    /** With bAllAround it does not matter which way the NPC faces, as for somebody who is attacked. */
    bool See(const UWorld& World, const FVector& Point, const FCollisionQueryParams& Query, bool bAllAround = false) const;
};
