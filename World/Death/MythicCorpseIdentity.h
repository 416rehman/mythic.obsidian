#pragma once

#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Hunting/MythicSkinningRules.h"

/** Who died and how. The body, the memory of witnesses and the rewards all read the same facts. */
struct FMythicCorpseIdentity {
    uint32 SourceNameHash = 0;
    FGuid DeathIncidentId;
    FMythicEntityId SourceEntityId;
    /** Allegiance at death, even if the faction loses the territory later. */
    FGameplayTag Faction;
    FGameplayTag RoleTag;
    /** The exact kind survives death and supplies grave essence. */
    FGameplayTag SourceKind;
    /** Combat rank from 1 for normal to 5 for a boss, or 0 when unknown. */
    int32 SourceTier = 0;
    FMythicKillContext KillContext;
};
