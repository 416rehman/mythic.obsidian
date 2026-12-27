#pragma once

#include "MassAbilityEffectRuntime.h"
#include "MassAbilityReaction.h"

class UMythicEffect;
class UTalentDefinition;
struct FAbilityDefinition;
struct FAbilityRollSpec;
struct FMythicTriggerSpec;
struct FMythicEffectAmount;
struct FMythicEffectModifier;

namespace MythicEffectTranslation {
/** The amount a source gives under a tag. Null when it has none. */
using FSuppliedAmounts = TFunctionRef<const float*(FGameplayTag)>;
/** For an effect that carries all its amounts itself. */
inline const float* NothingSupplied(FGameplayTag) { return nullptr; }

UE::MassAbilities::FEffectPolicy LifetimeOf(const UMythicEffect& Effect);
/** Why only a status can apply this effect. Empty when anything can. bPlaysCues is for a source that heals or feeds. */
FText UnsupportedBehavior(const UMythicEffect& Effect, bool bPlaysCues = false);
FText UnsupportedModifier(const FMythicEffectModifier& Mod);
/** Why this effect cannot give a character starting or derived stats. Empty when it can. */
FText UnsupportedStart(const UMythicEffect& Effect);

bool ReadAmount(const FMythicEffectAmount& Amount, float Level, FSuppliedAmounts Supplied, float& Out);
/** One stack of every modifier, in authored order. */
bool ReadAmounts(const UMythicEffect& Effect, float Level, FSuppliedAmounts Supplied, TArray<float, TInlineAllocator<4>>& Out);
/** Why a status cannot put this effect on a player. Empty when it can. */
FText UnsupportedStatus(const UMythicEffect& Effect);
/** Why a hazard cannot apply this effect to players and NPCs. Empty when it can. */
FText UnsupportedExposure(const UMythicEffect& Effect);
/** Why hunger, thirst or temperature cannot hold this effect on players and NPCs. Empty when they can. */
FText UnsupportedNeed(const UMythicEffect& Effect);
/** Why a rune, hazard, ally bonus or item cannot hold this effect on a player. Empty when it can.
 *  A source that ends the effect itself needs its own copy, so its effect cannot stack. */
MYTHIC_API FText UnsupportedHold(const UMythicEffect& Effect, bool bOwnCopy);
}

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

struct MYTHIC_API FMythicReactionProjection {
    TArray<FMassAbilityStat> Parameters;
    FMassReactionSpec Reaction;

    static const FMythicTriggerSpec* SingleRule(const UTalentDefinition& Talent, FText& Error);
    static void ExampleFacing(const FMythicTriggerSpec& Rule, TMap<FGameplayTag, float>& Measurements);
    bool Translate(const FMythicTriggerSpec& Rule, FText& Error);
    bool ReadRolls(const FAbilityDefinition& Grant, const FAbilityRollSpec& Copy,
        FMassAbilityGrantRolls& Out, FText& Error) const;
};

#endif
