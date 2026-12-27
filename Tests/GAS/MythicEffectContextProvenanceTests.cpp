#include "Misc/AutomationTest.h"
#include "GAS/MythicTags_GAS.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Progression/Skills/MythicSkillDefinition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicEffectContext.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Misc/ScopeExit.h"

namespace {

FMythicEffectContext MakeSourcedContext(const UObject *Source, const FGameplayTag Origin) {
    FMythicEffectContext Context;
    Context.AddSourceObject(Source);
    Context.DamageOrigin = Origin;
    return Context;
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProvenanceSourceRulesTest,
    "Mythic.Stats.Provenance.SourceRules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProvenanceSourceRulesTest::RunTest(const FString &Parameters) {
    const UObject *Helmet = GetDefault<UTalentFragment>();
    const UObject *Weapon = GetDefault<UAttackFragment>();
    const UMythicStatusEffectDefinition *Status = GetDefault<UMythicStatusEffectDefinition>();

    TestTrue(TEXT("an effect from a talent fragment is a talent's"),
             MythicEffectOrigin::Classify(Helmet) == GAS_HIT_TALENT);
    TestTrue(TEXT("a skill definition is a skill"), MythicEffectOrigin::Classify(GetDefault<UMythicSkillDefinition>()) == GAS_HIT_SKILL);
    TestTrue(TEXT("a rune definition is a rune"),
             MythicEffectOrigin::Classify(GetDefault<UMythicRuneDefinition>()) == GAS_HIT_RUNE);
    TestTrue(TEXT("an attack fragment outside any item is not a weapon hit"),
             MythicEffectOrigin::Classify(Weapon) == FGameplayTag{});

    const FMythicEffectContext Own = MakeSourcedContext(Helmet, GAS_HIT_TALENT);
    TestTrue(TEXT("the same item is one source, whatever the origin"),
             FMythicEffectContext::IsSameSource(Own, MakeSourcedContext(Helmet, FGameplayTag{})));
    TestFalse(TEXT("another item is another source"),
              FMythicEffectContext::IsSameSource(Own, MakeSourcedContext(Weapon, GAS_HIT_TALENT)));
    TestFalse(TEXT("two unattributed effects are not one source"),
              FMythicEffectContext::IsSameSource(MakeSourcedContext(nullptr, GAS_HIT_TALENT),
                                                         MakeSourcedContext(nullptr, GAS_HIT_TALENT)));

    FMythicEffectContext StatusContext = MakeSourcedContext(Helmet, GAS_HIT_PERIODIC);
    StatusContext.SetStatusDefinition(Status);
    TestTrue(TEXT("a status names its definition"), StatusContext.GetStatusDefinition() == Status);

    FMythicEffectContext Reaction = MakeSourcedContext(Helmet, GAS_HIT_TALENT);
    TestFalse(TEXT("a fresh context has no cause"), Reaction.HasCause());
    Reaction.SetCause(StatusContext, 2);
    TestTrue(TEXT("a cause from this source is a same-source cause, whatever its origin"),
             Reaction.HasCause() && Reaction.IsCauseSameSource());
    TestTrue(TEXT("the cause keeps its origin and the firing clause"),
             Reaction.GetCauseOrigin() == GAS_HIT_PERIODIC && Reaction.GetTriggerClause() == 2);

    Reaction.SetCause(MakeSourcedContext(Weapon, GAS_HIT_DIRECTWEAPON), 1);
    TestFalse(TEXT("a kill by another source is not this source"), Reaction.IsCauseSameSource());
    TestTrue(TEXT("a cross-source cause names the other source"), Reaction.GetCauseSourceObject() == Weapon);
    return true;
}

#endif
