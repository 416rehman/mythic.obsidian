#include "MythicAbilityTagRelationshipMapping.h"

void UMythicAbilityTagRelationshipMapping::GetRequiredAndBlockedActivationTags(const FGameplayTagContainer &AbilityTags,
                                                                               FGameplayTagContainer *OutActivationRequired,
                                                                               FGameplayTagContainer *OutActivationBlocked) const {
    for (int32 i = 0; i < AbilityTagRelationships.Num(); i++) {
        const FMythicAbilityTagRelationship &Tags = AbilityTagRelationships[i];
        if (AbilityTags.HasTag(Tags.AbilityTag)) {
            if (OutActivationRequired) {
                OutActivationRequired->AppendTags(Tags.ActivationRequiredTags);
            }
            if (OutActivationBlocked) {
                OutActivationBlocked->AppendTags(Tags.ActivationBlockedTags);
            }
        }
    }
}
