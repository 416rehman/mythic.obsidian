#include "MythicTags_Session.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(SESSION_RULE, "Session.Rule", "Parent of every host-set session rule");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(SESSION_RULE_FRIENDLYFIRE, "Session.Rule.FriendlyFire",
                               "Party members and owned companions can be hurt by a player's weapons, skills and statuses");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(SESSION_RULE_PVP, "Session.Rule.PvP",
                               "Players outside each other's party can target and hurt each other; dissolves the shared party");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(SESSION_RULE_SHAREDPARTY, "Session.Rule.SharedParty",
                               "Everyone in the session is one party; ignored while PvP is on");
