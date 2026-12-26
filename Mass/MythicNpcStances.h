#pragma once

#include "MassEntityHandle.h"

struct FMassEntityManager;
struct FMassEntityQuery;
struct FMassExecutionContext;

/** What an NPC has to know about somebody close by. */
struct FMythicNpcStance {
    FVector Location = FVector::ZeroVector;
    FVector2f Velocity = FVector2f::ZeroVector;
    FVector2f Forward = FVector2f::ZeroVector;
    /** From the body to the point it stands on, in cm. */
    FVector2f Post = FVector2f::ZeroVector;
    /** Distance in cm from that point to the place the NPC was sent to. Below zero for anybody who does not stand. */
    float Stray = -1.f;
    float Radius = 0.f;
    int32 Serial = 0;
    uint32 Pass = 0;
};

/**
 * How everybody stood when this update began. In a crowd each NPC looks at dozens of others, and reading them from Mass one by one costs
 * several times as much. Threads can also move NPCs while others read this.
 */
class FMythicNpcStances {
public:
    static void Configure(FMassEntityQuery& Everyone);
    void Capture(FMassEntityQuery& Everyone, FMassExecutionContext& Context);

    /** Null for somebody who has left the world. Anybody outside the query is read into Other. */
    const FMythicNpcStance* Find(const FMassEntityManager& Manager, FMassEntityHandle Entity, FMythicNpcStance& Other) const;

private:
    // By the index of the entity.
    TArray<FMythicNpcStance> Rows;
    uint32 Pass = 0;
};
