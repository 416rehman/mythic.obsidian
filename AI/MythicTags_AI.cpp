#include "MythicTags_AI.h"

UE_DEFINE_GAMEPLAY_TAG(AI_TIER_NORMAL, "AI.Tier.Normal");
UE_DEFINE_GAMEPLAY_TAG(AI_TIER_SUPERIOR, "AI.Tier.Superior");
UE_DEFINE_GAMEPLAY_TAG(AI_TIER_ELITE, "AI.Tier.Elite");
UE_DEFINE_GAMEPLAY_TAG(AI_TIER_CHAMPION, "AI.Tier.Champion");
UE_DEFINE_GAMEPLAY_TAG(AI_TIER_BOSS, "AI.Tier.Boss");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(AFFIX_MOLTEN, "Affix.Molten", "Burns nearby opponents.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(AFFIX_SHIELDED, "Affix.Shielded", "Raises maximum shield.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(AFFIX_FROZEN, "Affix.Frozen", "Slows nearby opponents.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(AFFIX_VORTEX, "Affix.Vortex", "Pulls opponents toward the bearer.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(AFFIX_STATE_SHIELDED, "Affix.State.Shielded", "The shield bonus expires when its grant ends.");

int32 GetAITierInt(const FGameplayTag &TierTag) {
    if (TierTag.MatchesTag(AI_TIER_NORMAL)) {
        return 1;
    }
    else if (TierTag.MatchesTag(AI_TIER_SUPERIOR)) {
        return 2;
    }
    else if (TierTag.MatchesTag(AI_TIER_ELITE)) {
        return 3;
    }
    else if (TierTag.MatchesTag(AI_TIER_CHAMPION)) {
        return 4;
    }
    else if (TierTag.MatchesTag(AI_TIER_BOSS)) {
        return 5;
    }

    return -1;
}
