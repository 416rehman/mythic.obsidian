#include "GAS/MythicWeatherCombatRules.h"

#include "GameplayTagsManager.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"

FMythicWeatherCombatRules::FResult FMythicWeatherCombatRules::Resolve(TConstArrayView<FMythicWeatherDamageMod> Mods,
    FGameplayTag Weather, const FGameplayTagContainer *Tags, const FMythicGameplayEffectContext *Intents) {
    FResult Result;
    if (Mods.IsEmpty() || !Weather.IsValid()) return Result;
    // Hold the node through the scan. MatchesTag would lock the tag map again for every weather row.
    const auto Sky = UGameplayTagsManager::Get().FindTagNode(Weather);
    if (!Sky) return Result;
    const auto &CurrentTags = Sky->GetSingleTagContainer();
    for (const auto &Row : Mods) {
        if (!FMythicWeatherState::MatchesWeather(CurrentTags, Row.WeatherTag)) continue;
        if (Row.DamageTypeTag.IsValid() && (!Tags || !Tags->HasTag(Row.DamageTypeTag))
            && (!Intents || !Intents->HitIntents.HasTag(Row.DamageTypeTag))) continue;
        Result.Multiplier *= FMath::Max(0.f, Row.Multiplier);
        if (!Result.StatusBonus.IsValid() && Row.AddStatusTag.IsValid()) Result.StatusBonus = Row.AddStatusTag;
    }
    return Result;
}
