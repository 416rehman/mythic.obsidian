#pragma once

#include "MassAbilities/ReactionPath.h"
#include "World/Entity/MythicEntityId.h"

struct FMythicReactionGrant {
    FGuid Source;
    FName Definition;
    int32 Clause = INDEX_NONE;

    bool operator==(const FMythicReactionGrant &) const = default;
    friend uint32 GetTypeHash(const FMythicReactionGrant &Grant) {
        return HashCombineFast(GetTypeHash(Grant.Source),
            HashCombineFast(GetTypeHash(Grant.Definition), GetTypeHash(Grant.Clause)));
    }
};

using FMythicReactionStep = UE::MassAbilities::TReactionStep<FMythicEntityId, FMythicReactionGrant, FName>;
using FMythicReactionPath = UE::MassAbilities::TReactionPath<FMythicReactionStep>;
