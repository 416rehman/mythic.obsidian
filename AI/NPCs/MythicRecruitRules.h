#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

struct MYTHIC_API FMythicRecruitRules {
    /** Every tag the NPC demands must be one the player owns. An empty requirement asks nothing. */
    static bool MeetsTagGate(const FGameplayTagContainer &PlayerTags, const FGameplayTagContainer &RequiredTags) {
        if (RequiredTags.IsEmpty()) {
            return true;
        }
        return PlayerTags.HasAll(RequiredTags);
    }
};
