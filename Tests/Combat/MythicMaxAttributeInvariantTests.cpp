#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Stats/MythicStatRules.h"
#include "Tests/Combat/MythicTestBody.h"

#include <limits>

namespace {

struct FMaxInvariantCase {
    const TCHAR *Name;
    FMythicStat Current;
    FMythicStat Maximum;
    float MaximumFloor;
    bool bPreserveBaseOverflow;
};

bool MaxInvariantNearlyEqual(const float Actual, const float Expected) {
    return FMath::IsFinite(Actual)
        && FMath::IsNearlyEqual(Actual, Expected, KINDA_SMALL_NUMBER);
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMaxAttributeInvariantTest,
    "Mythic.Combat.Attributes.MaximumInvariant",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicMaxAttributeInvariantTest::RunTest(
    const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT { GameInstance->Shutdown(); };

    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    AActor *Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("authoritative attribute owner spawned"), Owner)) {
        return false;
    }

    auto *AbilitySystem = FMythicTestBody::Give(*Owner);

    const TArray<FMaxInvariantCase> Cases = {
        {TEXT("CooldownReduction"),
         STAT_COOLDOWN_REDUCTION,
         STAT_MAX_COOLDOWN_REDUCTION,
         0.0f, true},
        {TEXT("CombatProficiency"),
         STAT_COMBAT_PROFICIENCY,
         STAT_COMBAT_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("WoodcuttingProficiency"),
         STAT_WOODCUTTING_PROFICIENCY,
         STAT_WOODCUTTING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("MiningProficiency"),
         STAT_MINING_PROFICIENCY,
         STAT_MINING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("ConstructionProficiency"),
         STAT_CONSTRUCTION_PROFICIENCY,
         STAT_CONSTRUCTION_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("TradingProficiency"),
         STAT_TRADING_PROFICIENCY,
         STAT_TRADING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("HuntingProficiency"),
         STAT_HUNTING_PROFICIENCY,
         STAT_HUNTING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("FishingProficiency"),
         STAT_FISHING_PROFICIENCY,
         STAT_FISHING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("FarmingProficiency"),
         STAT_FARMING_PROFICIENCY,
         STAT_FARMING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("HarvestingProficiency"),
         STAT_HARVESTING_PROFICIENCY,
         STAT_HARVESTING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("CraftingProficiency"),
         STAT_CRAFTING_PROFICIENCY,
         STAT_CRAFTING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("AlchemyProficiency"),
         STAT_ALCHEMY_PROFICIENCY,
         STAT_ALCHEMY_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("CookingProficiency"),
         STAT_COOKING_PROFICIENCY,
         STAT_COOKING_PROFICIENCY_MAX,
         0.0f, false},
        {TEXT("OverallXp"),
         STAT_OVERALL_XP,
         STAT_OVERALL_XP_MAX, 0.0f,
         false},
    };

    int32 Pairs = 0;
    for (const auto &Rule : FMythicStatRules::Get().GetAll()) Pairs += Rule.LimitedBy.IsValid();
    TestEqual(TEXT("every stat that another one limits is covered"), Cases.Num(), Pairs);

    auto *Vitals = NewObject<UMythicLifeComponent>(Owner);
    Owner->AddInstanceComponent(Vitals);
    Vitals->RegisterComponent();
    Vitals->InitializeWithAbilitySystem(AbilitySystem);
    const auto &Capacity = STAT_MAX_STAMINA;
    const float Full = Vitals->GetCurrentStamina();
    if (!TestTrue(TEXT("The starting reserve is full"), Full > 0.f && Full == AbilitySystem->GetStat(Capacity))) return false;
    AbilitySystem->SetStatBase(Capacity, Full * .5f);
    TestEqual(TEXT("A lower capacity drops surplus stamina"), Vitals->GetCurrentStamina(), Full * .5f);
    AbilitySystem->SetStatBase(Capacity, Full);
    TestEqual(TEXT("Raising capacity cannot restore that surplus"), Vitals->GetCurrentStamina(), Full * .5f);
    AbilitySystem->SetStatBase(Capacity, -Full);
    TestEqual(TEXT("Capacity cannot be negative"), Vitals->GetStaminaSample().Maximum, 0.f);
    TestEqual(TEXT("Zero capacity empties the reserve"), Vitals->GetCurrentStamina(), 0.f);
    const auto &MaxHealth = STAT_MAX_HEALTH;
    const float Start = Vitals->GetHealth();
    TestTrue(TEXT("Health starts full"), Start > 1.f && Start == Vitals->GetMaxHealth());
    AbilitySystem->SetStatBase(MaxHealth, Start * .5f);
    TestEqual(TEXT("A lower maximum removes excess health"), Vitals->GetHealth(), Start * .5f);
    AbilitySystem->SetStatBase(MaxHealth, Start);
    TestEqual(TEXT("Restoring the maximum cannot heal"), Vitals->GetHealth(), Start * .5f);
    AbilitySystem->SetStatBase(MaxHealth, 0.f);
    TestEqual(TEXT("Maximum health keeps a one-point floor"), Vitals->GetHealthSample().Maximum, 1.f);
    TestEqual(TEXT("Health follows that floor"), Vitals->GetHealth(), 1.f);

    const auto &MaxShield = STAT_MAX_SHIELD;
    AbilitySystem->SetStatBase(MaxShield, Full);
    UMythicCombatComponent::SeedShield(*AbilitySystem, Full * 2.f);
    TestEqual(TEXT("Shield cannot exceed capacity"), AbilitySystem->GetShield(), Full);
    AbilitySystem->SetStatBase(MaxShield, Full * .5f);
    TestEqual(TEXT("Reduced capacity discards surplus shield"), AbilitySystem->GetShield(), Full * .5f);
    AbilitySystem->SetStatBase(MaxShield, Full);
    TestEqual(TEXT("Restoring capacity cannot recover that shield"), AbilitySystem->GetShield(), Full * .5f);
    UMythicCombatComponent::SeedShield(*AbilitySystem, -Full);
    TestEqual(TEXT("Shield cannot go negative"), AbilitySystem->GetShield(), 0.f);
    if (!Vitals->CommitNeeds({Full, Full, Full, Full})) return false;
    const FMythicStat Limits[] = {STAT_MAX_NOURISHMENT, STAT_MAX_HYDRATION, STAT_MAX_WARMTH, STAT_MAX_WETNESS};
    for (const auto &Limit : Limits) {
        const auto Field = AbilitySystem->FindBalance(Limit);
        if (!Field) return false;
        const float Value = AbilitySystem->GetLevels().*Field;
        if (!TestTrue(Limit.GetName() + TEXT(" starts above zero"), Value > 0.f)) return false;
        AbilitySystem->SetStatBase(Limit, Value * .5f);
        TestEqual(Limit.GetName() + TEXT(" discards surplus"), AbilitySystem->GetLevels().*Field, Value * .5f);
        AbilitySystem->SetStatBase(Limit, Value);
        TestEqual(Limit.GetName() + TEXT(" cannot restore excess points"), AbilitySystem->GetLevels().*Field, Value * .5f);
        AbilitySystem->SetStatBase(Limit, -Value);
        TestEqual(Limit.GetName() + TEXT(" cannot go negative"), AbilitySystem->GetLevels().*Field, 0.f);
    }
    Vitals->UninitializeFromAbilitySystem();

    for (const FMaxInvariantCase &Entry : Cases) {
        const float InitialMaximum =
            Entry.bPreserveBaseOverflow ? 0.80f : 100.0f;
        const float InitialCurrent =
            Entry.bPreserveBaseOverflow ? 0.75f : 80.0f;
        const float LowerMaximum =
            Entry.bPreserveBaseOverflow ? 0.50f : 50.0f;
        const float RaisedMaximum =
            Entry.bPreserveBaseOverflow ? 0.80f : 120.0f;

        AbilitySystem->SetStatBase(
            Entry.Maximum, InitialMaximum);
        AbilitySystem->SetStatBase(
            Entry.Current, InitialCurrent);
        TestTrue(
            *FString::Printf(TEXT("%s accepts a current value below its max"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStat(Entry.Current),
                InitialCurrent));

        AbilitySystem->SetStatBase(
            Entry.Maximum, LowerMaximum);
        TestTrue(
            *FString::Printf(
                TEXT("lowering %s max immediately clips its current value"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStat(Entry.Current),
                LowerMaximum));

        const float ExpectedBaseAfterClip =
            Entry.bPreserveBaseOverflow ? InitialCurrent : LowerMaximum;
        TestTrue(
            *FString::Printf(TEXT("%s applies its authored overflow policy"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStatBase(Entry.Current),
                ExpectedBaseAfterClip));

        AbilitySystem->SetStatBase(
            Entry.Maximum, RaisedMaximum);
        const float ExpectedAfterRaise =
            Entry.bPreserveBaseOverflow ? InitialCurrent : LowerMaximum;
        const FString RaiseExpectation = Entry.bPreserveBaseOverflow
            ? FString::Printf(
                  TEXT("raising %s max reveals preserved stat investment"),
                  Entry.Name)
            : FString::Printf(
                  TEXT("raising %s max does not refill its current value"),
                  Entry.Name);
        TestTrue(
            *RaiseExpectation,
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStat(Entry.Current),
                ExpectedAfterRaise));
    }

    for (const FMaxInvariantCase &Entry : Cases) {
        AbilitySystem->SetStatBase(
            Entry.Maximum,
            Entry.bPreserveBaseOverflow ? 0.80f : 100.0f);
        AbilitySystem->SetStatBase(
            Entry.Current,
            Entry.bPreserveBaseOverflow ? 0.25f : 25.0f);
        AbilitySystem->SetStatBase(Entry.Maximum, -10.0f);
        TestTrue(
            *FString::Printf(TEXT("%s max respects its authored floor"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStat(Entry.Maximum),
                Entry.MaximumFloor));
        TestTrue(
            *FString::Printf(
                TEXT("%s does not retain an invalid maximum base"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStatBase(Entry.Maximum),
                Entry.MaximumFloor));
        TestTrue(
            *FString::Printf(
                TEXT("%s current follows a max sanitized to its floor"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetStat(Entry.Current),
                Entry.MaximumFloor));
    }

    const float NaN = std::numeric_limits<float>::quiet_NaN();
    const float Infinity = std::numeric_limits<float>::infinity();

    AbilitySystem->SetStatBase(MaxHealth, NaN);
    const float Default = FMythicStatRules::GetDefault(MaxHealth);
    TestTrue(TEXT("a NaN health max falls back to the stat's default"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetStat(MaxHealth), Default));
    TestTrue(TEXT("a NaN health max cannot poison its stored base"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetStatBase(MaxHealth),
                 Default));

    AbilitySystem->SetStatBase(MaxShield, Infinity);
    TestTrue(TEXT("an infinite non-health max sanitizes to zero"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetStat(MaxShield), 0.0f));
    TestTrue(TEXT("an infinite non-health max cannot poison its stored base"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetStatBase(MaxShield),
                 0.0f));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClientBoundedAttributeTest,
    "Mythic.Combat.Attributes.ClientKeepsServerValue",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicClientBoundedAttributeTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT { GameInstance->Shutdown(); };

    UWorld *World = GameInstance->GetWorld();
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    if (!TestNotNull(TEXT("attribute owner spawned"), Owner)) {
        return false;
    }

    auto *AbilitySystem =
        FMythicTestBody::Give(*Owner);
    auto *Vitals = NewObject<UMythicLifeComponent>(Owner);
    Owner->AddInstanceComponent(Vitals);
    Vitals->RegisterComponent();
    Vitals->InitializeWithAbilitySystem(AbilitySystem);

    const auto Previous = Vitals->GetHealthSample();
    const float Raised = Previous.Maximum * 2.f;
    Owner->SetRole(ROLE_AutonomousProxy);
    // The refill can arrive before the stats that raised the maximum.
    Vitals->HealthSample = {0., Raised, 0.f, Raised};
    Vitals->OnRep_HealthSample(Previous);
    TestEqual(TEXT("The old capacity cannot clip a server refill"), AbilitySystem->GetHealth(), Raised);
    TestEqual(TEXT("The client has the matching capacity"), Vitals->GetMaxHealth(), Raised);
    Vitals->ServerSetHealthFraction(0.f);
    TestEqual(TEXT("A client cannot replace server health"), Vitals->GetHealth(), Raised);
    Vitals->UninitializeFromAbilitySystem();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
