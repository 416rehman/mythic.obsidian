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

FText UMythicSessionSettings::PublicName(const FText &Name, uint32 Number, bool bNamesake) const {
    // Someone can type the exact label shown for another player.
    FString Prefix;
    const bool bHasBadge = Name.ToString().Split(NameNumberMark.ToString(), &Prefix, nullptr) && Prefix.TrimStartAndEnd().IsNumeric();
    if (!bHasBadge && !bNamesake) return Name;

    const FText Pattern = bHasBadge ? LOCTEXT("QuotedSeat", "{0} {1} “{2}”") : LOCTEXT("Namesake", "{0} {1} {2}");
    return FText::Format(Pattern, FText::AsNumber(Number, &FNumberFormattingOptions::DefaultNoGrouping()), NameNumberMark, Name);
}

#undef LOCTEXT_NAMESPACE
