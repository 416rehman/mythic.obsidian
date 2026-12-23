
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicHealthBands.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/Combat/MythicTestTalent.h"

namespace {
FMythicHealthBand Band(const FGameplayTag &Tag, float Min, float Max) {
    FMythicHealthBand Result;
    Result.Tag = Tag;
    Result.MinFraction = Min;
    Result.MaxFraction = Max;
    return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHealthBandRulesTest,
    "Mythic.Combat.HealthBandRules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHealthBandRulesTest::RunTest(const FString &Parameters) {
    using Rules = FMythicHealthBandRules;

    TestEqual(TEXT("no maximum reads as unhurt"), Rules::FractionOf(0.0f, 0.0f), 1.0f);
    TestEqual(TEXT("half health is half"), Rules::FractionOf(50.0f, 100.0f), 0.5f);
    TestEqual(TEXT("overheal cannot exceed full"), Rules::FractionOf(300.0f, 100.0f), 1.0f);

    const FMythicHealthBand Low = Band(GAS_STATE_HEALTH_LOW, 0.0f, 0.5f);
    TestTrue(TEXT("exactly at the edge is inside"), Rules::BandContains(Low, 0.5f));
    TestFalse(TEXT("just past the edge is outside"), Rules::BandContains(Low, 0.5001f));
    TestTrue(TEXT("empty health is inside a low band"), Rules::BandContains(Low, 0.0f));

    // A row with no tag would publish nothing, so treating it as a match would only hide the authoring slip.
    TestFalse(TEXT("an untagged row never matches"), Rules::BandContains(Band(FGameplayTag(), 0.0f, 1.0f), 0.5f));

    // An inverted row is an authoring slip, not a request for a band that matches nothing.
    TestTrue(TEXT("an inverted row still covers its span"), Rules::BandContains(Band(GAS_STATE_HEALTH_LOW, 0.5f, 0.0f), 0.25f));

    const TArray<FMythicHealthBand> Bands = {
        Band(GAS_STATE_HEALTH_CRITICAL, 0.0f, 0.20f),
        Band(GAS_STATE_HEALTH_LOW, 0.0f, 0.50f),
        Band(GAS_STATE_HEALTH_WOUNDED, 0.0f, 0.90f),
        Band(GAS_STATE_HEALTH_UNHURT, 0.90f, 1.0f),
    };

    FGameplayTagContainer Active;

    // Nesting is the whole reason a two-tier talent is two modifiers instead of a special case.
    Rules::ResolveBands(Bands, 0.10f, Active);
    TestEqual(TEXT("a dying actor is in all three low bands"), Active.Num(), 3);
    TestTrue(TEXT("critical"), Active.HasTagExact(GAS_STATE_HEALTH_CRITICAL));
    TestTrue(TEXT("low"), Active.HasTagExact(GAS_STATE_HEALTH_LOW));
    TestTrue(TEXT("wounded"), Active.HasTagExact(GAS_STATE_HEALTH_WOUNDED));

    Rules::ResolveBands(Bands, 0.40f, Active);
    TestFalse(TEXT("40% is not critical"), Active.HasTagExact(GAS_STATE_HEALTH_CRITICAL));
    TestTrue(TEXT("40% is low"), Active.HasTagExact(GAS_STATE_HEALTH_LOW));

    Rules::ResolveBands(Bands, 1.0f, Active);
    TestEqual(TEXT("full health is unhurt and nothing else"), Active.Num(), 1);
    TestTrue(TEXT("unhurt"), Active.HasTagExact(GAS_STATE_HEALTH_UNHURT));

    // 0.90 sits on the shared edge of two bands and must belong to both, or a talent gated on one of them
    // silently misses the boundary case a designer is most likely to test.
    Rules::ResolveBands(Bands, 0.90f, Active);
    TestTrue(TEXT("the shared edge is wounded"), Active.HasTagExact(GAS_STATE_HEALTH_WOUNDED));
    TestTrue(TEXT("the shared edge is also unhurt"), Active.HasTagExact(GAS_STATE_HEALTH_UNHURT));

    // Resolve must clear what it found last time, or the container grows forever as health moves.
    Rules::ResolveBands(Bands, 0.10f, Active);
    Rules::ResolveBands(Bands, 1.0f, Active);
    TestEqual(TEXT("resolve replaces rather than accumulates"), Active.Num(), 1);

    const TArray<FMythicHealthBand> None;
    Rules::ResolveBands(None, 0.5f, Active);
    TestEqual(TEXT("no bands authored, nothing published"), Active.Num(), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHealthBandTagTest,
    "Mythic.Combat.HealthBandTags",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHealthBandTagTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!TestNotNull(TEXT("combat settings exist"), Settings)) {
        return false;
    }
    // Everything below reads the shipped band set, so a project that cleared it would pass vacuously.
    if (!TestTrue(TEXT("bands ship configured"), Settings->HealthBands.IsConfigured())) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };

    AActor *Actor = World->SpawnActor<AActor>();
    UMythicCombatComponent *ASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Actor);

    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 100.0f);

    UMythicLifeComponent *Life = NewObject<UMythicLifeComponent>(Actor);
    Life->RegisterComponent();
    Life->InitializeWithAbilitySystem(ASC);

    TestTrue(TEXT("a full-health actor advertises unhurt"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_UNHURT));
    TestFalse(TEXT("and nothing worse"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_LOW));

    UMythicAttributeSet_Life::SeedHealth(*ASC, 30.0f);
    TestTrue(TEXT("a hurt actor advertises low"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_LOW));
    TestFalse(TEXT("30% is not critical"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_CRITICAL));
    TestFalse(TEXT("and is no longer unhurt"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_UNHURT));

    UMythicAttributeSet_Life::SeedHealth(*ASC, 10.0f);
    TestTrue(TEXT("a dying actor advertises critical"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_CRITICAL));

    // Healing has to retract the band, or an execute talent keeps firing on a target that recovered.
    UMythicAttributeSet_Life::SeedHealth(*ASC, 100.0f);
    TestFalse(TEXT("healing clears critical"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_CRITICAL));
    TestFalse(TEXT("healing clears low"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_LOW));
    TestTrue(TEXT("healing restores unhurt"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_UNHURT));

    // A raised maximum makes the same health a smaller fraction, so the bands must follow MaxHealth too.
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 1000.0f);
    TestTrue(TEXT("a raised maximum drops the actor into critical"), UMythicTagComponent::Has(ASC, GAS_STATE_HEALTH_CRITICAL));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHealthBandGatesTalentTest,
    "Mythic.Combat.HealthBandGatesTalent",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** A talent can ask for a health band on its target, so "cripples whatever is nearly dead" is authored rather than coded. */
bool FMythicHealthBandGatesTalentTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    auto &Attacker = *Fixture.Combatant();
    auto &Victim = *Fixture.Combatant();
    FMythicTestBody::Join(Victim);
    Victim.SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 1000.f);
    Attacker.SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 10.f);

    const auto *Slow = Fixture.Game->GetSubsystem<UMythicStatusRegistry>()->FindStatus(
        FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Slow")));
    if (!TestNotNull(TEXT("the game ships a slow"), Slow)) return false;
    auto *Talent = NewObject<UTalentDefinition>(Attacker.GetOwner());
    auto &Rule = Talent->Triggers.AddDefaulted_GetRef();
    Rule.TriggerEvent = GAS_EVENT_DMG_DELIVERED;
    Rule.StatusToApply = Slow->StatusType;
    Rule.Condition.TargetQuery = FGameplayTagQuery::MakeQuery_MatchTag(GAS_STATE_HEALTH_CRITICAL);
    const FMythicTestTalent Worn(Attacker, *Talent);
    if (!TestTrue(TEXT("the attacker wears the talent"), Worn.IsWorn())) return false;

    const auto Slows = [&](float Health) {
        FMythicTestBody::ClearStatuses(Victim);
        UMythicAttributeSet_Life::SeedHealth(Victim, Health);
        TestTrue(TEXT("the hit lands"), MythicMassHit::ActorHitsActor(Attacker, *Victim.GetAvatarActor()));
        return !FMythicTestBody::FindStatuses(Victim, *Slow).IsEmpty();
    };
    TestFalse(TEXT("a healthy target only takes the hit"), Slows(1000.f));
    TestTrue(TEXT("a dying target is slowed as well"), Slows(100.f));
    TestFalse(TEXT("the talent stops once the target has healed"), Slows(1000.f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDuplicateLifeComponentInitializationTest,
    "Mythic.Combat.LifeComponent.RejectsDuplicateInitialization",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicDuplicateLifeComponentInitializationTest::RunTest(
    const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };

    AActor *Actor = World->SpawnActor<AActor>();
    UMythicCombatComponent *ASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Actor);

    UMythicLifeComponent *Canonical =
        NewObject<UMythicLifeComponent>(Actor, TEXT("CanonicalLife"));
    Canonical->CreationMethod = EComponentCreationMethod::Native;
    Canonical->RegisterComponent();

    UMythicLifeComponent *Duplicate =
        NewObject<UMythicLifeComponent>(Actor, TEXT("BlueprintDuplicateLife"));
    Duplicate->CreationMethod =
        EComponentCreationMethod::SimpleConstructionScript;
    Duplicate->RegisterComponent();

    AddExpectedError(TEXT("rejected duplicate life component"),
                     EAutomationExpectedErrorFlags::Contains, 1);
    Duplicate->InitializeWithAbilitySystem(ASC);
    TestFalse(TEXT("a Blueprint duplicate cannot bind the ASC"),
              Duplicate->IsInitialized());

    Canonical->InitializeWithAbilitySystem(ASC);
    TestTrue(TEXT("the native canonical component owns the ASC"),
             Canonical->IsInitialized());
    Canonical->UninitializeFromAbilitySystem();

    return true;
}
