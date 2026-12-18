#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/MythicTags_AI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/MythicNpcAgent.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include <cmath>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDamageOriginTest, "Mythic.Combat.Origins.RowsHonoured",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDamageOriginTest::RunTest(const FString &) {
    const auto &Rows = GetDefault<UMythicCombatSettings>()->DamageOrigins;
    const FGameplayTag Shipped[] = {GAS_HIT_DIRECTWEAPON, GAS_HIT_NATURALATTACK, GAS_HIT_SKILL, GAS_HIT_RUNE,
        GAS_HIT_TALENT, GAS_HIT_PERIODIC, GAS_HIT_FALL, GAS_HIT_ENVIRONMENT, GAS_HIT_ENVIRONMENT_KILLZ, GAS_HIT_SELF};
    for (const auto Tag : Shipped) {
        TestTrue(*Tag.ToString(), Rows.Contains(Tag));
    }
    for (const auto &[Tag, Row] : Rows) {
        const FMythicTargetDamageRules Target{Row};
        const FString Label = Tag.ToString();
        TestEqual(Label + TEXT(" invincibility"), Target.Blocks(true), Row.bInvincibility);
        TestFalse(Label + TEXT(" a vulnerable recipient is admitted"), Target.Blocks(false));
        TestEqual(Label + TEXT(" incoming and control effects"), Target.Scale(16.f, 0.5f, 0.5f), Row.bTargetModifiers ? 4.f : 16.f);
        const auto Payment = Target.Settle(16.f, 0.5f, 1.f, 4.f);
        TestEqual(Label + TEXT(" armour"), Payment.Total, Row.bArmor ? 8.f : 16.f);
        TestEqual(Label + TEXT(" shield"), Payment.Shield, Row.bShield ? 4.f : 0.f);
        TestEqual(Label + TEXT(" split the payment once"), Payment.Health() + Payment.Shield, Payment.Total);
        TestEqual(Label + TEXT(" chip"), Target.Settle(0.5f, 0.f, 1.f, 0.f).Total, Row.bChip ? 1.f : 0.5f);
        TestEqual(Label + TEXT(" no chip from immunity"), Target.Settle(0.f, 0.f, 1.f, 4.f).Total, 0.f);
        TestTrue(Label + TEXT(" valid consumer weights"),
            FMath::IsFinite(Row.EncounterStrainWeight) && Row.EncounterStrainWeight >= 0.f
            && FMath::IsFinite(Row.ViolenceWeight) && Row.ViolenceWeight >= 0.f
            && FMath::IsFinite(Row.ThreatWeight) && Row.ThreatWeight >= 0.f
            && FMath::IsFinite(Row.DamageSenseWeight) && Row.DamageSenseWeight >= 0.f);
    }
    const auto *Tick = Rows.Find(GAS_HIT_PERIODIC);
    TestTrue(TEXT("periodic sources meet shield and buffs and feed consumers through weights"),
        Tick && Tick->bShield && Tick->bInvincibility && Tick->bTargetModifiers && !Tick->bWearArmor
        && !Tick->bCountStrike && !Tick->bCanStagger && !Tick->bChip
        && Tick->EncounterStrainWeight > 0.f && Tick->ViolenceWeight > 0.f
        && Tick->ThreatWeight > 0.f && Tick->DamageSenseWeight > 0.f);
    const auto *Self = Rows.Find(GAS_HIT_SELF);
    const auto *Env = Rows.Find(GAS_HIT_ENVIRONMENT);
    TestTrue(TEXT("self and environment origins suppress hostile consumer weights"),
        Self && Self->EncounterStrainWeight == 0.f && Self->ViolenceWeight == 0.f && Self->ThreatWeight == 0.f && Self->DamageSenseWeight == 0.f
        && Env && Env->EncounterStrainWeight == 0.f && Env->ViolenceWeight == 0.f && Env->ThreatWeight == 0.f && Env->DamageSenseWeight == 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDamageOriginConsumersTest, "Mythic.Combat.Origins.ConsumersHonourWeights",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDamageOriginConsumersTest::RunTest(const FString &) {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    ON_SCOPE_EXIT { if (World) DestroyOwnedAbilityTestWorld(Game.Get()); };
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Living || !Living->IsSystemActive()) return false;
    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    const auto Enemy = Living->GetFactionDatabase()->FindFactionId(Living->GetRoleCatalog().EnemyFaction);
    const auto Attacker = [&] { return MythicTestIdentity::SpawnCombatant(*Living, MythicTestIdentity::BanditRole(), Enemy); };
    auto* Victim = MythicTestIdentity::SpawnCombatant(*Living, MythicTestIdentity::GuardRole(), Faction);
    auto* PeriodicAttacker = Attacker();
    auto* DirectAttacker = Attacker();
    auto* EnvAttacker = Attacker();
    if (!TestTrue(TEXT("The population admitted four combatants"),
        Victim && PeriodicAttacker && DirectAttacker && EnvAttacker)) return false;
    auto* VictimASC = Victim->GetAbilitySystemComponent();
    const auto Fight = [&]() -> const FMythicNpcFightFragment& {
        return Mass->GetEntityManager().GetFragmentDataChecked<FMythicNpcFightFragment>(Victim->GetMassSource());
    };

    UGameplayEffect *FixedHit = NewObject<UGameplayEffect>();
    FixedHit->DurationPolicy = EGameplayEffectDurationType::Instant;
    FixedHit->Executions.AddDefaulted_GetRef().CalculationClass = UMythicFixedDamage::StaticClass();

    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByBuildupAttribute(UMythicAttributeSet_Defense::GetPoisonBuildupAttribute()) : nullptr;
    const double Period = (Poison && Poison->EffectToApply) ? Poison->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f) : 0.;
    if (!TestTrue(TEXT("periodic poison status ready for consumer weight test"), Clock && Poison && Period > 0.)) return false;
    Clock->SetPaused(true);
    const double Start = Clock->GetWorldTime();
    VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.f);

    const float HitDamage = 10.f;
    const auto ApplyTypedHit = [&](AMythicNpcHusk *Source, FGameplayTag Origin) {
        auto *SourceASC = Source->GetAbilitySystemComponent();
        auto Context = SourceASC->MakeEffectContext();
        FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = Origin;
        FGameplayEffectSpec Spec(FixedHit, Context, 1.f);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, HitDamage);
        SourceASC->ApplyGameplayEffectSpecToTarget(Spec, VictimASC);
    };

    const auto &Origins = GetDefault<UMythicCombatSettings>()->DamageOrigins;
    const auto *DirectRule = Origins.Find(GAS_HIT_DIRECTWEAPON);
    const auto *PeriodicRule = Origins.Find(GAS_HIT_PERIODIC);
    if (!TestTrue(TEXT("shipped DirectWeapon and Periodic rules exist"), DirectRule && PeriodicRule)) return false;

    VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetEncounterStrainAttribute(), 0.f);
    const float HealthBeforePeriodic = VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    if (!TestTrue(TEXT("periodic poison status applied"),
            Registry->ApplyStatusEffect(VictimASC, Poison, PeriodicAttacker, PeriodicAttacker))) return false;
    Clock->Restore(Start + Period);
    World->Tick(LEVELTICK_All, 0.f);
    Clock->SetPaused(true);
    for (const FActiveGameplayEffectHandle Handle : VictimASC->GetActiveEffects(
             FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer()))) {
        VictimASC->RemoveActiveGameplayEffect(Handle);
    }
    const float PeriodicHealthLost = HealthBeforePeriodic - VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    const float PeriodicStrain = VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetEncounterStrainAttribute());
    TestTrue(TEXT("periodic poison tick dealt health damage"), PeriodicHealthLost > 0.f);
    TestTrue(TEXT("periodic hit feeds LivingWorld encounter strain according to EncounterStrainWeight"), PeriodicStrain > 0.f);
    const auto CheckThreat = [&](const FMythicDamageOriginRules& Rule, float Lost) {
        const float Duration = MythicEncounter::GetTuning().Assessment.StruckMemorySeconds * Rule.DamageSenseWeight;
        if (!TestTrue(TEXT("A remembered hit has a positive duration"), Duration > 0.f)) return;
        const double Now = Clock->GetWorldTime();
        const float Strength = Lost * Rule.ThreatWeight;
        TestEqual(TEXT("The damage sense sets the memory deadline"), Fight().RememberUntil, Now + Duration);
        TestEqual(TEXT("Threat decays at the authored rate"), Fight().ThreatDecay, Strength / Duration, 0.f);
        // Reconstructing strength from a float decay rate can round by one representable step.
        const float Step = std::nextafter(Strength, TNumericLimits<float>::Max()) - Strength;
        TestEqual(TEXT("Threat matches the weighted health loss"), Fight().ThreatAt(Now), Strength, Step);
    };
    CheckThreat(*PeriodicRule, PeriodicHealthLost);
    const auto PoisonFocus = Fight().Focus;
    const float PeriodicThreat = Fight().ThreatAt(Clock->GetWorldTime());
    TestTrue(TEXT("Poison remembers its source"), PoisonFocus == PeriodicAttacker->GetEntityId());

    VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetEncounterStrainAttribute(), 0.f);
    const float HealthBeforeEnv = VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    ApplyTypedHit(EnvAttacker, GAS_HIT_ENVIRONMENT);
    const float EnvHealthLost = HealthBeforeEnv - VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    const float EnvStrain = VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetEncounterStrainAttribute());
    TestTrue(TEXT("environment hit dealt health damage"), EnvHealthLost > 0.f);
    TestEqual(TEXT("environment hit with zero EncounterStrainWeight adds no encounter strain"), EnvStrain, 0.f);
    TestTrue(TEXT("Environmental damage does not divert attention"), Fight().Focus == PoisonFocus
        && Fight().ThreatAt(Clock->GetWorldTime()) == PeriodicThreat);

    const float HealthBeforeDirect = VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    ApplyTypedHit(DirectAttacker, GAS_HIT_DIRECTWEAPON);
    const float DirectHealthLost = HealthBeforeDirect - VictimASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
    TestTrue(TEXT("direct hit dealt health damage"), DirectHealthLost > 0.f);

    CheckThreat(*DirectRule, DirectHealthLost);
    TestTrue(TEXT("The stronger blow wins the victim's attention"),
        DirectHealthLost * DirectRule->ThreatWeight > PeriodicThreat && Fight().Focus == DirectAttacker->GetEntityId());
    TestEqual(TEXT("An expired wound holds no threat"), Fight().ThreatAt(Fight().RememberUntil), 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActionCategoryAndWitnessTest, "Mythic.Combat.ActionCategory.AuthoredAndWitnessed",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActionCategoryAndWitnessTest::RunTest(const FString &) {
    auto Resolve = [](FGameplayTag Origin, FGameplayTagContainer Facets) {
        return UMythicCombatSettings::ResolveActionCategory(Origin, FGameplayTag{}, Facets);
    };
    {
        FGameplayTagContainer Empty;
        TestEqual(TEXT("environment hit maps to Environmental"), Resolve(GAS_HIT_ENVIRONMENT, Empty), EMythicActionCategory::Environmental);
        TestEqual(TEXT("fall hit maps to Environmental"), Resolve(GAS_HIT_FALL, Empty), EMythicActionCategory::Environmental);
        TestEqual(TEXT("rune hit maps to Magic_Damage"), Resolve(GAS_HIT_RUNE, Empty), EMythicActionCategory::Magic_Damage);
        TestEqual(TEXT("plain direct weapon hit maps to Melee"), Resolve(GAS_HIT_DIRECTWEAPON, Empty), EMythicActionCategory::Melee);
    }
    {
        FGameplayTagContainer Facets;
        Facets.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Witchcraft.Word.Yol")));
        TestEqual(TEXT("witchcraft word facet maps to Magic_Forbidden"), Resolve(GAS_HIT_SKILL, Facets), EMythicActionCategory::Magic_Forbidden);
    }
    {
        FGameplayTagContainer Facets;
        Facets.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Element.Fire")));
        TestEqual(TEXT("elemental fire facet maps to Magic_Damage"), Resolve(GAS_HIT_SKILL, Facets), EMythicActionCategory::Magic_Damage);
    }
    {
        FGameplayTagContainer Facets;
        Facets.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Reach.Ranged")));
        TestEqual(TEXT("ranged reach facet maps to Ranged"), Resolve(GAS_HIT_SKILL, Facets), EMythicActionCategory::Ranged);
    }

    const auto &Offsets = UMythicRelationsAndLawSettings::Get().WitnessActionCategoryOffsets;
    const auto HasShift = [&](EMythicActionCategory Cat, EMythicMoralAxis Axis) {
        return Offsets.ContainsByPredicate([&](const FMythicWitnessCategoryMoralOffset &Row) {
            return Row.Category == Cat && Row.Axis == Axis && Row.Offset != 0.f;
        });
    };
    TestTrue(TEXT("authored witness offset for Magic_Damage Arcane"), HasShift(EMythicActionCategory::Magic_Damage, EMythicMoralAxis::Arcane));
    TestTrue(TEXT("authored witness offset for Magic_Healing Mercy"), HasShift(EMythicActionCategory::Magic_Healing, EMythicMoralAxis::Mercy));
    TestTrue(TEXT("authored witness offset for Magic_Forbidden Sanctity"), HasShift(EMythicActionCategory::Magic_Forbidden, EMythicMoralAxis::Sanctity));

    FAbilityCombatFixture Fixture;
    if (!Fixture.World->SetGameMode(FURL())) return false;
    Fixture.World->InitializeActorsForPlay(FURL());
    auto *Actions = Fixture.World->GetSubsystem<UMythicActionEventSubsystem>();
    auto *Living = Fixture.World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("LivingWorld action event subsystem active"), Actions && Living && Living->IsSystemActive())) return false;

    auto *Healer = Fixture.Combatant();
    auto *Patient = Fixture.Combatant();
    Patient->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.f);
    Patient->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), 50.f);

    UGameplayEffect *Heal = NewObject<UGameplayEffect>();
    Heal->DurationPolicy = EGameplayEffectDurationType::Instant;
    auto &Mod = Heal->Modifiers.AddDefaulted_GetRef();
    Mod.Attribute = UMythicAttributeSet_Life::GetHealingAttribute();
    Mod.ModifierOp = EGameplayModOp::Additive;
    Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(25.f));

    Healer->ApplyGameplayEffectToTarget(Heal, Patient, 1.f, Healer->MakeEffectContext());
    const bool bQueuedHeal = Actions->GetPendingEvents().ContainsByPredicate([](const FMythicPendingActionEvent &Pending) {
        return Pending.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_MERCY_TEND
            && Pending.WorldEvent.ActionCategory == EMythicActionCategory::Magic_Healing;
    });
    TestTrue(TEXT("external healing emits Magic_Healing action event for witnesses"), bQueuedHeal);
    return true;
}
#endif
