#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

class UWorld;
struct FMythicEntityId;

namespace MythicMass {
    MYTHIC_API FName Died();

    /** Combat calls this after committing permanent death. A true result includes a queued Mass update. */
    MYTHIC_API bool MarkDead(UWorld& World, FMassEntityHandle Entity, const FMythicEntityId& Victim);
}
