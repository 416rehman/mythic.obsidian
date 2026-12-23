#pragma once

#include "MassAbilityEffectRuntime.h"
#include "MassAbilityReaction.h"

class FMythicStatRegistry;
class UGameplayEffect;
class UTalentDefinition;
struct FAbilityDefinition;
struct FAbilityRollSpec;
struct FMythicTriggerSpec;
struct FGameplayAttribute;
struct FGameplayEffectModifierMagnitude;
struct FGameplayModifierInfo;
struct FGameplayTagRequirements;
struct FMythicBoundedAttributePair;
namespace UE::MassAbilities {
struct FModifierCalculation;
struct FValueRange;
}

namespace MythicEffectTranslation {
/** The amount a source gives for a Set By Caller tag. Null when it has none. */
using FSuppliedAmounts = TFunctionRef<const float*(FGameplayTag)>;
/** For an effect that carries all its amounts itself. */
inline const float* NothingSupplied(FGameplayTag) { return nullptr; }

FGameplayTagQuery RequirementQuery(const FGameplayTagRequirements& Rules);
UE::MassAbilities::FEffectPolicy LifetimeOf(const UGameplayEffect& Effect);
const FMythicBoundedAttributePair* BindLimits(const FGameplayAttribute& Attribute, UE::MassAbilities::FValueRange& Range);
bool ReadTagGrant(const UGameplayEffect& Effect, FMassEffectSpec& Buff);
FText UnsupportedBehavior(const UGameplayEffect& Effect, FMassEffectSpec* Grant = nullptr, bool bHandlesCues = false);
FText UnsupportedModifier(const FGameplayModifierInfo& Mod);
/** Why this effect cannot give a character starting or derived stats. Empty when it can. */
FText UnsupportedStart(const UGameplayEffect& Effect);

bool ReadAmount(const FGameplayEffectModifierMagnitude& Magnitude, float Level, FSuppliedAmounts Supplied, float& Out);
/** One stack of every modifier, in authored order. */
bool ReadAmounts(const UGameplayEffect& Effect, float Level, FSuppliedAmounts Supplied, TArray<float, TInlineAllocator<4>>& Out);
/** Why this change cannot be read from the effect's level alone. Empty when it can. */
FText UnsupportedAmount(const FGameplayModifierInfo& Mod);
/** Whether each pulse pays the status's damage. */
bool PaysStatusDamage(const UGameplayEffect& Effect);
/** Why a status cannot put this effect on a player. Empty when it can, with the tags they need to receive it. */
FText UnsupportedStatus(const UGameplayEffect& Effect, FGameplayTagQuery& Recipients);
/** Why a hazard cannot apply this effect to players and NPCs. Empty when it can. */
FText UnsupportedExposure(const UGameplayEffect& Effect);
/** Why hunger, thirst or temperature cannot hold this effect on players and NPCs. Empty when they can. */
FText UnsupportedNeed(const UGameplayEffect& Effect);
/** Why a rune, hazard, ally bonus or item cannot hold this effect on a player. Empty when it can.
 *  A source that ends the effect itself needs its own copy, so its effect cannot stack. */
MYTHIC_API FText UnsupportedHold(const UGameplayEffect& Effect, bool bOwnCopy);
/** Turn a stat contribution or level growth calculation into one that reads plain values. Adds the stats it reads to Keys. */
bool BindCalculation(const FGameplayModifierInfo& Mod, TArray<FGameplayAttribute>& Keys, UE::MassAbilities::FModifierCalculation& Out);
}

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS

struct MYTHIC_API FMythicReactionProjection {
    TArray<FMassAbilityParameter> Parameters;
    FMassReactionSpec Reaction;

    static const FMythicTriggerSpec* SingleRule(const UTalentDefinition& Talent, FText& Error);
    static void ExampleFacing(const FMythicTriggerSpec& Rule, TMap<FGameplayTag, float>& Measurements);
    bool Translate(const FMythicTriggerSpec& Rule, FText& Error);
    bool ReadRolls(const FAbilityDefinition& Grant, const FAbilityRollSpec& Copy,
        FMassAbilityGrantRolls& Out, FText& Error) const;
};

struct MYTHIC_API FMythicPassiveProjection {
    TArray<FMassAbilityParameter> Parameters;
    TArray<FMassAbilityModifier> Modifiers;

    bool Translate(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
        float Level, int32 Priority, FText& Error);
};

struct MYTHIC_API FMythicTagProjection {
    FMassEffectSpec Buff;
    FMassAbilityParameter Duration;

    TConstArrayView<FMassAbilityParameter> Layout() const {
        return MakeArrayView(&Duration, Duration.Key.IsValid() ? 1 : 0);
    }

    FMassAbilityPreview Preview(float Seconds) const;
    bool Translate(const UGameplayEffect& Effect, float Level, float CallerSeconds, FText& Error);
};

struct MYTHIC_API FMythicEffectProjection {
    enum EValue { Recipient, Amount, Lifetime, Capacity, Slots };

    FMassEffectSpec Buff;
    FMassAbilityParameter Values[Slots];

    TConstArrayView<FMassAbilityParameter> Layout() const {
        return MakeArrayView(Values, Values[Capacity].Key.IsValid() ? int32(Slots) : int32(Capacity));
    }

    FMassAbilityPreview Preview(float Seconds) const;

    static FText Unsupported(const UGameplayEffect& Effect);
    bool Translate(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry,
        float Magnitude, float Duration, FText& Error);

#if WITH_DEV_AUTOMATION_TESTS
    // The numeric comparison can suppress a presentation cue. Editor conversion must account for every binding.
    bool CompareValues(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry, float Magnitude, float Duration,
        FText& Error, FGameplayTag ApplicationTag, bool bFromEvent);
#endif

private:
    bool Bind(const UGameplayEffect& Effect, const FMythicStatRegistry& Registry, float Magnitude, float Duration,
        FText& Error, FGameplayTag ApplicationTag, bool bFromEvent);
};

#endif
