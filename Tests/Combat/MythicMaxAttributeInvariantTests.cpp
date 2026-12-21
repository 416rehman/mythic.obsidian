#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/MythicAbilitySystemComponent.h"

#include <limits>

namespace {

struct FMaxInvariantCase {
    const TCHAR *Name;
    FGameplayAttribute Current;
    FGameplayAttribute Maximum;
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

    UMythicAbilitySystemComponent *AbilitySystem =
        NewObject<UMythicAbilitySystemComponent>(Owner);
    if (!TestNotNull(TEXT("ability system was created"), AbilitySystem)) {
        return false;
    }
    AbilitySystem->RegisterComponent();
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Life>(Owner));
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Defense>(Owner));
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Utility>(Owner));
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Survival>(Owner));
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Proficiencies>(Owner));
    AbilitySystem->InitAbilityActorInfo(Owner, Owner);

    const TArray<FMaxInvariantCase> Cases = {
        {TEXT("CooldownReduction"),
         UMythicAttributeSet_Utility::GetCooldownReductionAttribute(),
         UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute(),
         0.0f, true},
        {TEXT("CombatProficiency"),
         UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetCombatProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("WoodcuttingProficiency"),
         UMythicAttributeSet_Proficiencies::GetWoodcuttingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetWoodcuttingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("MiningProficiency"),
         UMythicAttributeSet_Proficiencies::GetMiningProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetMiningProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("ConstructionProficiency"),
         UMythicAttributeSet_Proficiencies::GetConstructionProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetConstructionProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("TradingProficiency"),
         UMythicAttributeSet_Proficiencies::GetTradingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetTradingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("HuntingProficiency"),
         UMythicAttributeSet_Proficiencies::GetHuntingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetHuntingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("FishingProficiency"),
         UMythicAttributeSet_Proficiencies::GetFishingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetFishingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("FarmingProficiency"),
         UMythicAttributeSet_Proficiencies::GetFarmingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetFarmingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("HarvestingProficiency"),
         UMythicAttributeSet_Proficiencies::GetHarvestingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetHarvestingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("CraftingProficiency"),
         UMythicAttributeSet_Proficiencies::GetCraftingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetCraftingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("AlchemyProficiency"),
         UMythicAttributeSet_Proficiencies::GetAlchemyProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetAlchemyProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("CookingProficiency"),
         UMythicAttributeSet_Proficiencies::GetCookingProficiencyAttribute(),
         UMythicAttributeSet_Proficiencies::GetCookingProficiencyMaxAttribute(),
         0.0f, false},
        {TEXT("OverallXp"),
         UMythicAttributeSet_Proficiencies::GetOverallXpAttribute(),
         UMythicAttributeSet_Proficiencies::GetOverallXpMaxAttribute(), 0.0f,
         false},
    };

    TestEqual(TEXT("the typed roster covers the remaining attribute pairs"), Cases.Num(), 14);

    auto *Vitals = NewObject<UMythicLifeComponent>(Owner);
    Owner->AddInstanceComponent(Vitals);
    Vitals->RegisterComponent();
    Vitals->InitializeWithAbilitySystem(AbilitySystem);
    const auto &Capacity = UMythicAttributeSet_Utility::GetMaxStaminaAttribute();
    const float Full = Vitals->GetCurrentStamina();
    if (!TestTrue(TEXT("The starting reserve is full"), Full > 0.f && Full == AbilitySystem->GetNumericAttribute(Capacity))) return false;
    AbilitySystem->SetNumericAttributeBase(Capacity, Full * .5f);
    TestEqual(TEXT("A lower capacity drops surplus stamina"), Vitals->GetCurrentStamina(), Full * .5f);
    AbilitySystem->SetNumericAttributeBase(Capacity, Full);
    TestEqual(TEXT("Raising capacity cannot restore that surplus"), Vitals->GetCurrentStamina(), Full * .5f);
    AbilitySystem->SetNumericAttributeBase(Capacity, -Full);
    TestEqual(TEXT("Capacity cannot be negative"), Vitals->GetStaminaSample().Maximum, 0.f);
    TestEqual(TEXT("Zero capacity empties the reserve"), Vitals->GetCurrentStamina(), 0.f);
    const auto &MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const float Start = Vitals->GetHealth();
    TestTrue(TEXT("Health starts full"), Start > 1.f && Start == Vitals->GetMaxHealth());
    AbilitySystem->SetNumericAttributeBase(MaxHealth, Start * .5f);
    TestEqual(TEXT("A lower maximum removes excess health"), Vitals->GetHealth(), Start * .5f);
    AbilitySystem->SetNumericAttributeBase(MaxHealth, Start);
    TestEqual(TEXT("Restoring the maximum cannot heal"), Vitals->GetHealth(), Start * .5f);
    AbilitySystem->SetNumericAttributeBase(MaxHealth, 0.f);
    TestEqual(TEXT("Maximum health keeps a one-point floor"), Vitals->GetHealthSample().Maximum, 1.f);
    TestEqual(TEXT("Health follows that floor"), Vitals->GetHealth(), 1.f);

    const auto &MaxShield = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
    const auto *Defense = AbilitySystem->GetSet<UMythicAttributeSet_Defense>();
    AbilitySystem->SetNumericAttributeBase(MaxShield, Full);
    UMythicAttributeSet_Defense::SeedShield(*AbilitySystem, Full * 2.f);
    TestEqual(TEXT("Shield cannot exceed capacity"), Defense->GetShield(), Full);
    AbilitySystem->SetNumericAttributeBase(MaxShield, Full * .5f);
    TestEqual(TEXT("Reduced capacity discards surplus shield"), Defense->GetShield(), Full * .5f);
    AbilitySystem->SetNumericAttributeBase(MaxShield, Full);
    TestEqual(TEXT("Restoring capacity cannot recover that shield"), Defense->GetShield(), Full * .5f);
    UMythicAttributeSet_Defense::SeedShield(*AbilitySystem, -Full);
    TestEqual(TEXT("Shield cannot go negative"), Defense->GetShield(), 0.f);
    const auto *Needs = AbilitySystem->GetSet<UMythicAttributeSet_Survival>();
    if (!Needs || !Vitals->CommitNeeds({Full, Full, Full, Full})) return false;
    for (const auto &Limit : {Needs->GetMaxNourishmentAttribute(), Needs->GetMaxHydrationAttribute(),
                              Needs->GetMaxWarmthAttribute(), Needs->GetMaxWetnessAttribute()}) {
        const auto Field = Needs->FindBalance(Limit);
        if (!Field) return false;
        const float Value = Needs->GetLevels().*Field;
        if (!TestTrue(Limit.GetName() + TEXT(" starts above zero"), Value > 0.f)) return false;
        AbilitySystem->SetNumericAttributeBase(Limit, Value * .5f);
        TestEqual(Limit.GetName() + TEXT(" discards surplus"), Needs->GetLevels().*Field, Value * .5f);
        AbilitySystem->SetNumericAttributeBase(Limit, Value);
        TestEqual(Limit.GetName() + TEXT(" cannot restore excess points"), Needs->GetLevels().*Field, Value * .5f);
        AbilitySystem->SetNumericAttributeBase(Limit, -Value);
        TestEqual(Limit.GetName() + TEXT(" cannot go negative"), Needs->GetLevels().*Field, 0.f);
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

        AbilitySystem->SetNumericAttributeBase(
            Entry.Maximum, InitialMaximum);
        AbilitySystem->SetNumericAttributeBase(
            Entry.Current, InitialCurrent);
        TestTrue(
            *FString::Printf(TEXT("%s accepts a current value below its max"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttribute(Entry.Current),
                InitialCurrent));

        AbilitySystem->SetNumericAttributeBase(
            Entry.Maximum, LowerMaximum);
        TestTrue(
            *FString::Printf(
                TEXT("lowering %s max immediately clips its current value"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttribute(Entry.Current),
                LowerMaximum));

        const float ExpectedBaseAfterClip =
            Entry.bPreserveBaseOverflow ? InitialCurrent : LowerMaximum;
        TestTrue(
            *FString::Printf(TEXT("%s applies its authored overflow policy"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttributeBase(Entry.Current),
                ExpectedBaseAfterClip));

        AbilitySystem->SetNumericAttributeBase(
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
                AbilitySystem->GetNumericAttribute(Entry.Current),
                ExpectedAfterRaise));
    }

    for (const FMaxInvariantCase &Entry : Cases) {
        AbilitySystem->SetNumericAttributeBase(
            Entry.Maximum,
            Entry.bPreserveBaseOverflow ? 0.80f : 100.0f);
        AbilitySystem->SetNumericAttributeBase(
            Entry.Current,
            Entry.bPreserveBaseOverflow ? 0.25f : 25.0f);
        AbilitySystem->SetNumericAttributeBase(Entry.Maximum, -10.0f);
        TestTrue(
            *FString::Printf(TEXT("%s max respects its authored floor"),
                             Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttribute(Entry.Maximum),
                Entry.MaximumFloor));
        TestTrue(
            *FString::Printf(
                TEXT("%s does not retain an invalid maximum base"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttributeBase(Entry.Maximum),
                Entry.MaximumFloor));
        TestTrue(
            *FString::Printf(
                TEXT("%s current follows a max sanitized to its floor"),
                Entry.Name),
            MaxInvariantNearlyEqual(
                AbilitySystem->GetNumericAttribute(Entry.Current),
                Entry.MaximumFloor));
    }

    const float NaN = std::numeric_limits<float>::quiet_NaN();
    const float Infinity = std::numeric_limits<float>::infinity();

    AbilitySystem->SetNumericAttributeBase(MaxHealth, NaN);
    TestTrue(TEXT("a NaN health max sanitizes to one"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetNumericAttribute(MaxHealth), 1.0f));
    TestTrue(TEXT("a NaN health max cannot poison its stored base"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(MaxHealth),
                 1.0f));

    AbilitySystem->SetNumericAttributeBase(MaxShield, Infinity);
    TestTrue(TEXT("an infinite non-health max sanitizes to zero"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetNumericAttribute(MaxShield), 0.0f));
    TestTrue(TEXT("an infinite non-health max cannot poison its stored base"),
             MaxInvariantNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(MaxShield),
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

    UMythicAbilitySystemComponent *AbilitySystem =
        NewObject<UMythicAbilitySystemComponent>(Owner);
    AbilitySystem->SetIsReplicated(true);
    AbilitySystem->RegisterComponent();
    auto *Life = NewObject<UMythicAttributeSet_Life>(Owner);
    AbilitySystem->AddAttributeSetSubobject(Life);
    AbilitySystem->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Defense>(Owner));
    AbilitySystem->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(Owner));
    AbilitySystem->InitAbilityActorInfo(Owner, Owner);
    auto *Vitals = NewObject<UMythicLifeComponent>(Owner);
    Owner->AddInstanceComponent(Vitals);
    Vitals->RegisterComponent();
    Vitals->InitializeWithAbilitySystem(AbilitySystem);

    const auto &Maximum = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const auto Previous = Vitals->GetHealthSample();
    const float Raised = Previous.Maximum * 2.f;
    Owner->SetRole(ROLE_AutonomousProxy);
    AbilitySystem->CacheIsNetSimulated();
    // The refill can arrive before the equipment that raised the maximum.
    Vitals->HealthSample = {0., Raised, 0.f, Raised};
    Vitals->OnRep_HealthSample(Previous);
    TestEqual(TEXT("The old capacity cannot clip a server refill"), Life->GetHealth(), Raised);
    TestEqual(TEXT("The client has the matching capacity"), Vitals->GetHealthSample().Maximum, Raised);
    AbilitySystem->SetNumericAttributeBase(Maximum, Raised);
    TestEqual(TEXT("Late capacity updates leave health alone"), Life->GetHealth(), Raised);
    Vitals->ServerSetHealthFraction(0.f);
    TestEqual(TEXT("A client cannot replace server health"), Vitals->GetHealth(), Raised);
    Vitals->UninitializeFromAbilitySystem();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
