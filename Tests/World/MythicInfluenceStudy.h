#pragma once

#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Influence/MythicTags_Influence.h"

namespace MythicInfluenceStudy {
inline const FMythicInfluenceRule* FindRule(FGameplayTag Tag) {
    return GetDefault<UMythicWorldSimulationSettings>()->Influences.FindByPredicate([Tag](const auto& Rule) { return Rule.Tag == Tag; });
}

/** What a dead body spreads. */
inline const FMythicCorpseInfluence* FindFromBody(FGameplayTag Tag) {
    return FMythicCorpseConfig::Get().Influences.FindByPredicate([Tag](const auto& Row) { return Row.Tag == Tag; });
}
}
