#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MythicNpcTemplates.generated.h"

struct FMassEntityManager;
struct FMythicIdentityFragment;

UENUM()
enum class EMythicNpcTemplate : uint8 {
    Scheduled, DebugScheduled, EncounterScheduled,
    Ecology, DebugEcology, EncounterEcology,
    Group, Patrol, Passerby, Traveler,
    BodyLink, ModularVisual, SingleVisual, Site,
    Count UMETA(Hidden)
};

namespace MythicPedFactory {
    bool PrepareTemplates(UWorld& World);

    // The census reads the assigned cell as soon as Mass publishes the batch.
    TArray<FMassEntityHandle> CreateEntities(FMassEntityManager& Manager, EMythicNpcTemplate Template, int32 Count,
        TFunctionRef<void(TConstArrayView<FMassEntityHandle>)> Initialize);
    FMassEntityHandle CreateBodyLink(FMassEntityManager& Manager, const FMythicIdentityFragment& Identity);
}
