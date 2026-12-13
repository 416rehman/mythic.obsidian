#include "GAS/MythicWeatherCombatRules.h"

#include "GameplayTagsManager.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"

namespace {
bool MatchesWeatherIntent(const FMythicGameplayEffectContext &Hit, FGameplayTag Required) {
    // Native tags and their parents are stable across hits. Keep the same intent set as the element rules.
    static const FGameplayTagContainer Burn(GAS_DEBUFF_BURNING);
    static const FGameplayTagContainer Bleed(GAS_DEBUFF_BLEEDING);
    static const FGameplayTagContainer Poison(GAS_DEBUFF_POISONED);
    static const FGameplayTagContainer Freeze(GAS_DEBUFF_FROZEN);
    static const FGameplayTagContainer Stun(GAS_DEBUFF_STUNNED);
    static const FGameplayTagContainer Slow(GAS_DEBUFF_SLOWED);
    return (Hit.IsBurn() && Burn.HasTag(Required)) || (Hit.IsBleed() && Bleed.HasTag(Required))
        || (Hit.IsPoison() && Poison.HasTag(Required)) || (Hit.IsFreeze() && Freeze.HasTag(Required))
        || (Hit.IsStun() && Stun.HasTag(Required)) || (Hit.IsSlow() && Slow.HasTag(Required));
}
}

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
            && (!Intents || !MatchesWeatherIntent(*Intents, Row.DamageTypeTag))) continue;
        Result.Multiplier *= FMath::Max(0.f, Row.Multiplier);
        if (!Result.StatusBonus.IsValid() && Row.AddStatusTag.IsValid()) Result.StatusBonus = Row.AddStatusTag;
    }
    return Result;
}
