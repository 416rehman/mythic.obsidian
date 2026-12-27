#pragma once

#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Senses/MythicSenses.h"

struct FMassEntityView;
struct FMythicIdentityFragment;
class UMythicLivingWorldSubsystem;

/** Finds what the senses have to go on for somebody in the world. */
struct MYTHIC_API FMythicEyes {
    /** Unset for somebody who sleeps, is down or cannot see. */
    static TOptional<FMythicViewpoint> Of(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id,
        double Now, const FMythicAir& Air);

    /** True for a kind or job that can tell others what it saw. */
    static bool IsWitness(const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);

    /** Where one must look to know who somebody is. Unset for somebody out of the world or out of sight. */
    static TOptional<FVector> FindFace(const UWorld& World, const FMythicEntityId& Id);

    /** Where one must look to see something at Place. A handle sits inside its own door, which does not hide it. */
    static FVector FindSurface(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, const FVector& Eye, const FVector& Place);

    /** What there is to see and hear of somebody right now. */
    static FMythicPresence FindPresence(const UWorld& World, const FMythicEntityId& Id, const FMythicAir& Air);

    /** Everybody near an NPC with what it sees and hears of them and why, for tuning. */
    static TArray<FString> Explain(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id, double Now);
};
