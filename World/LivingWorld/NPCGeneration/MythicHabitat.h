#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

/** A roaming occupant keeps its place at home. */
struct MYTHIC_API FMythicHabitatSlot {
    FVector Anchor = FVector::ZeroVector;
    FMythicCellCoord Cell;
    FGameplayTag Kind;
    uint8 Member = 0;
    bool bAtAnchor = false;

    bool operator==(const FMythicHabitatSlot&) const = default;

    friend uint32 GetTypeHash(const FMythicHabitatSlot& Slot) {
        const uint32 Home = Slot.bAtAnchor ? GetTypeHash(Slot.Anchor) : GetTypeHash(Slot.Cell);
        return HashCombineFast(HashCombineFast(Home, GetTypeHash(Slot.Kind)), Slot.Member);
    }
};

struct MYTHIC_API FMythicHabitatMember {
    FMythicEntityId Id;
    double LostAt = -1.;

    bool CanReplace(double Now, double Delay) const {
        return LostAt >= 0. && Delay > 0. && Now - LostAt >= Delay;
    }
};

struct MYTHIC_API FMythicHabitatAdmission {
    FMythicHabitatSlot Slot;
    uint32 Seed = 0;
    float RoamRadius = 0.f;
    uint64 PackId = 0;
};
