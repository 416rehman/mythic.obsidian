#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MythicNpcTemplates.generated.h"

struct FMassEntityManager;
struct FMythicIdentityFragment;

UENUM()
enum class EMythicNpcTemplate : uint8 {
    Npc, BodyLink, Visual, Site,
    Count UMETA(Hidden)
};

enum class EMythicNpcParts : uint8 {
    None = 0,
    Schedule = 1 << 0,
    Habitat = 1 << 1,
    Debug = 1 << 2,
    Encounter = 1 << 3,
    Group = 1 << 4,
    Patrol = 1 << 5,
    Passerby = 1 << 6,
    Traveler = 1 << 7
};
ENUM_CLASS_FLAGS(EMythicNpcParts)

namespace MythicNpcSpawner {
    bool PrepareTemplates(UWorld& World);
    /** From now on, the first NPC of a new group registers every version of that group with Mass. */
    void WatchNewGroups(UWorld& World);

    // The census reads the assigned cell as soon as Mass publishes the batch.
    TArray<FMassEntityHandle> CreateEntities(FMassEntityManager& Manager, EMythicNpcTemplate Template, int32 Count,
        TFunctionRef<void(TConstArrayView<FMassEntityHandle>)> Initialize, EMythicNpcParts Parts = EMythicNpcParts::None);
    FMassEntityHandle CreateBodyLink(FMassEntityManager& Manager, const FMythicIdentityFragment& Identity);
}
