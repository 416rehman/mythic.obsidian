#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "World/Hunting/MythicSpoor.h"

/** Leaves tracks at a chosen place, because a test world has no ground to walk on. */
struct FMythicSpoorTestAccess {
    static FMythicEntityId Leave(UMythicSpoor& Spoor, FMassEntityHandle Quarry, const FVector& Tracks) {
        const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
        auto& Trail = Spoor.Trails.Add(Id);
        Trail.Quarry = Quarry;
        Spoor.Show(Id, Trail, Tracks);
        return Id;
    }
};
#endif
