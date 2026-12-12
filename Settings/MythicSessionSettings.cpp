#include "Settings/MythicSessionSettings.h"

#include "GameModes/MythicTags_Session.h"

#define LOCTEXT_NAMESPACE "MythicSessionSettings"

namespace {
FMythicSessionRuleDefinition MakeRule(const FGameplayTag &Id, const FText &Label, EMythicSessionRuleKind Kind,
                                      float Default, float Min, float Max, bool bPersists) {
    FMythicSessionRuleDefinition Def;
    Def.Id = Id;
    Def.Label = Label;
    Def.Kind = Kind;
    Def.DefaultValue = Default;
    Def.MinValue = Min;
    Def.MaxValue = Max;
    Def.bPersistsWithWorld = bPersists;
    return Def;
}
}

UMythicSessionSettings::UMythicSessionSettings() {
    UnnamedPlayerName = NSLOCTEXT("MythicSession", "UnnamedPlayerName", "Adventurer");
    if (Rules.Rules.IsEmpty()) {
        Rules.Rules = {
            MakeRule(SESSION_RULE_FRIENDLYFIRE, LOCTEXT("FriendlyFire", "Friendly Fire"), EMythicSessionRuleKind::Toggle,
                     0.0f, 0.0f, 1.0f, true),
            MakeRule(SESSION_RULE_PVP, LOCTEXT("PvP", "Player vs Player"), EMythicSessionRuleKind::Toggle,
                     0.0f, 0.0f, 1.0f, true),
            MakeRule(SESSION_RULE_SHAREDPARTY, LOCTEXT("SharedParty", "Shared Party"), EMythicSessionRuleKind::Toggle,
                     1.0f, 0.0f, 1.0f, true),
        };
    }
}

#undef LOCTEXT_NAMESPACE
