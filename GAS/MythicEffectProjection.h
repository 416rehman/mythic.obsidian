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
struct FGameplayModifierInfo;
struct FGameplayTagRequirements;
struct FMythicBoundedAttributePair;
namespace UE::MassAbilities {
struct FModifierCalculation;
struct FValueRange;
}

namespace MythicEffectTranslation {
FGameplayTagQuery RequirementQuery(const FGameplayTagRequirements& Rules);
UE::MassAbilities::FEffectPolicy LifetimeOf(const UGameplayEffect& Effect);
const FMythicBoundedAttributePair* BindLimits(const FGameplayAttribute& Attribute, UE::MassAbilities::FValueRange& Range);
bool ReadTagGrant(const UGameplayEffect& Effect, FMassEffectSpec& Buff);
FText UnsupportedBehavior(const UGameplayEffect& Effect, FMassEffectSpec* Grant = nullptr, bool bHandlesCues = false);
FText UnsupportedModifier(const FGameplayModifierInfo& Mod);

/** Why this change cannot be read from the effect's level alone. Empty when it can. */
FText UnsupportedAmount(const FGameplayModifierInfo& Mod);
/** Why a hazard cannot apply this effect to players and NPCs. Empty when it can. */
FText UnsupportedExposure(const UGameplayEffect& Effect);
/** Why hunger, thirst or temperature cannot hold this effect on players and NPCs. Empty when they can. */
FText UnsupportedNeed(const UGameplayEffect& Effect);
bool BindContribution(const FGameplayModifierInfo& Mod, TArray<FGameplayAttribute>& Keys, UE::MassAbilities::FModifierCalculation& Out);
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
