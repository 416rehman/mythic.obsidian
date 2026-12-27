#pragma once

#include "Stats/MythicStat.h"
#include "MythicProficiencyTrack.generated.h"

class UProficiencyDefinition;

/** A proficiency and the two stats that hold its XP. */
USTRUCT()
struct FMythicProficiencyTrack {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<const UProficiencyDefinition> Definition;

    FMythicStat Xp;
    FMythicStat MaxXp;
};
