
#include "Misc/AutomationTest.h"
#include "GAS/MythicWeatherCombatRules.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "GAS/MythicTags_GAS.h"

namespace {
FMythicWeatherDamageMod MakeMod(FGameplayTag Weather, FGameplayTag DamageType, float Mult, FGameplayTag AddStatus = FGameplayTag()) {
    FMythicWeatherDamageMod Mod;
    Mod.WeatherTag = Weather;
    Mod.DamageTypeTag = DamageType;
    Mod.Multiplier = Mult;
    Mod.AddStatusTag = AddStatus;
    return Mod;
}
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeatherCombatMultiplierTest,
    "Mythic.Combat.WeatherCombat.Multiplier",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherCombatMultiplierTest::RunTest(const FString &Parameters) {
    const FGameplayTag Rain = Environment_Weather_Rain;
    const FGameplayTag Snow = Environment_Weather_Snow;
    const FGameplayTag Clear = Environment_Weather_Clear;
    const FGameplayTag WeatherParent = Environment_Weather;
    const FGameplayTag Fire = GAS_DEBUFF_BURNING;
    const FGameplayTag Frost = GAS_DEBUFF_FROZEN;

    FGameplayTagContainer FireHit;
    FireHit.AddTag(Fire);
    FGameplayTagContainer FrostHit;
    FrostHit.AddTag(Frost);

    {
        const TArray<FMythicWeatherDamageMod> Empty;
        TestEqual(TEXT("empty config → exactly 1.0"),
                  FMythicWeatherCombatRules::Resolve(Empty, Rain, &FireHit).Multiplier, 1.0f);
        TestEqual(TEXT("empty config + invalid weather → 1.0"),
                  FMythicWeatherCombatRules::Resolve(Empty, FGameplayTag(), &FireHit).Multiplier, 1.0f);
    }

    TArray<FMythicWeatherDamageMod> Mods;
    Mods.Add(MakeMod(Rain, Fire, 0.75f));
    Mods.Add(MakeMod(Snow, Frost, 1.15f));
    Mods.Add(MakeMod(Clear, Fire, 1.10f));

    TestEqual(TEXT("rain + fire hit → 0.75"),
              FMythicWeatherCombatRules::Resolve(Mods, Rain, &FireHit).Multiplier, 0.75f);
    TestEqual(TEXT("snow + frost hit → 1.15"),
              FMythicWeatherCombatRules::Resolve(Mods, Snow, &FrostHit).Multiplier, 1.15f);

    TestEqual(TEXT("snow + fire hit → 1.0 (no snow-fire row)"),
              FMythicWeatherCombatRules::Resolve(Mods, Snow, &FireHit).Multiplier, 1.0f);
    TestEqual(TEXT("rain + frost hit → 1.0 (no rain-frost row)"),
              FMythicWeatherCombatRules::Resolve(Mods, Rain, &FrostHit).Multiplier, 1.0f);
    TestEqual(TEXT("invalid current weather → 1.0"),
              FMythicWeatherCombatRules::Resolve(Mods, FGameplayTag(), &FireHit).Multiplier, 1.0f);
    {
        const FGameplayTagContainer NoTags;
        TestEqual(TEXT("hit with no damage-type tags → 1.0"),
                  FMythicWeatherCombatRules::Resolve(Mods, Rain, &NoTags).Multiplier, 1.0f);
    }

    {
        TArray<FMythicWeatherDamageMod> Wide;
        Wide.Add(MakeMod(Rain, FGameplayTag(), 0.9f));
        const FGameplayTagContainer NoTags;
        TestEqual(TEXT("weather-wide row matches an untagged hit"),
                  FMythicWeatherCombatRules::Resolve(Wide, Rain, &NoTags).Multiplier, 0.9f);

        TArray<FMythicWeatherDamageMod> Parent;
        Parent.Add(MakeMod(WeatherParent, Fire, 1.2f));
        TestEqual(TEXT("parent-authored weather row matches child weather (rain)"),
                  FMythicWeatherCombatRules::Resolve(Parent, Rain, &FireHit).Multiplier, 1.2f);
        TestEqual(TEXT("parent-authored weather row matches child weather (snow)"),
                  FMythicWeatherCombatRules::Resolve(Parent, Snow, &FireHit).Multiplier, 1.2f);
    }

    {
        TArray<FMythicWeatherDamageMod> Stack;
        Stack.Add(MakeMod(Rain, Fire, 0.5f));
        Stack.Add(MakeMod(Rain, FGameplayTag(), 0.5f));
        TestEqual(TEXT("two matching rows multiply (0.5 * 0.5)"),
                  FMythicWeatherCombatRules::Resolve(Stack, Rain, &FireHit).Multiplier, 0.25f);

        TArray<FMythicWeatherDamageMod> Neg;
        Neg.Add(MakeMod(Rain, Fire, -2.0f));
        TestEqual(TEXT("pathological negative multiplier clamps to 0 (never sign-flips damage)"),
                  FMythicWeatherCombatRules::Resolve(Neg, Rain, &FireHit).Multiplier, 0.0f);
    }

    {
        TArray<FMythicWeatherDamageMod> BadRow;
        BadRow.Add(MakeMod(FGameplayTag(), Fire, 5.0f));
        TestEqual(TEXT("invalid-weather row never matches"),
                  FMythicWeatherCombatRules::Resolve(BadRow, Rain, &FireHit).Multiplier, 1.0f);
    }

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeatherCombatStatusBonusTest,
    "Mythic.Combat.WeatherCombat.StatusBonus",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherCombatStatusBonusTest::RunTest(const FString &Parameters) {
    const FGameplayTag Rain = Environment_Weather_Rain;
    const FGameplayTag Snow = Environment_Weather_Snow;
    const FGameplayTag Shock = GAS_DEBUFF_STUNNED;
    const FGameplayTag Slowed = GAS_DEBUFF_SLOWED;
    const FGameplayTag Frozen = GAS_DEBUFF_FROZEN;

    FGameplayTagContainer ShockHit;
    ShockHit.AddTag(Shock);

    {
        const TArray<FMythicWeatherDamageMod> Empty;
        TestFalse(TEXT("empty config → no status bonus"),
                  FMythicWeatherCombatRules::Resolve(Empty, Rain, &ShockHit).StatusBonus.IsValid());
    }

    TArray<FMythicWeatherDamageMod> Mods;
    Mods.Add(MakeMod(Rain, Shock, 1.25f, Slowed));
    Mods.Add(MakeMod(Snow, FGameplayTag(), 1.0f, Frozen));

    TestEqual(TEXT("rain + shock hit → bonus Slowed buildup"),
              FMythicWeatherCombatRules::Resolve(Mods, Rain, &ShockHit).StatusBonus, Slowed);
    TestEqual(TEXT("snow + shock hit → the snow-wide Frozen bonus"),
              FMythicWeatherCombatRules::Resolve(Mods, Snow, &ShockHit).StatusBonus, Frozen);

    {
        FGameplayTagContainer FireHit;
        FireHit.AddTag(GAS_DEBUFF_BURNING);
        TestFalse(TEXT("rain + fire hit → no bonus (no matching bonus row)"),
                  FMythicWeatherCombatRules::Resolve(Mods, Rain, &FireHit).StatusBonus.IsValid());
        TestFalse(TEXT("invalid weather → no bonus"),
                  FMythicWeatherCombatRules::Resolve(Mods, FGameplayTag(), &ShockHit).StatusBonus.IsValid());

        TArray<FMythicWeatherDamageMod> NoBonus;
        NoBonus.Add(MakeMod(Rain, Shock, 1.25f));
        TestFalse(TEXT("matching multiplier-only row carries no bonus"),
                  FMythicWeatherCombatRules::Resolve(NoBonus, Rain, &ShockHit).StatusBonus.IsValid());
    }

    {
        TArray<FMythicWeatherDamageMod> TwoBonuses;
        TwoBonuses.Add(MakeMod(Rain, Shock, 1.0f, Slowed));
        TwoBonuses.Add(MakeMod(Rain, Shock, 1.0f, Frozen));
        TestEqual(TEXT("first matching bonus row wins"),
                  FMythicWeatherCombatRules::Resolve(TwoBonuses, Rain, &ShockHit).StatusBonus, Slowed);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWeatherIntentParity, "Mythic.Arch.Combat.Weather.BorrowedInputs",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherIntentParity::RunTest(const FString &) {
    const auto &Mods = GetDefault<UMythicCombatSettings>()->WeatherCombat.Mods;
    if (!TestFalse(TEXT("the shipped weather table has rows"), Mods.IsEmpty())) return false;
    struct FIntent {
        FGameplayTag Tag;
        void (FMythicGameplayEffectContext::*Set)(bool);
    };
    const FIntent Intents[] = {
        {GAS_DEBUFF_BURNING, &FMythicGameplayEffectContext::SetBurn},
        {GAS_DEBUFF_BLEEDING, &FMythicGameplayEffectContext::SetBleed},
        {GAS_DEBUFF_POISONED, &FMythicGameplayEffectContext::SetPoison},
        {GAS_DEBUFF_FROZEN, &FMythicGameplayEffectContext::SetFreeze},
        {GAS_DEBUFF_STUNNED, &FMythicGameplayEffectContext::SetStun},
        {GAS_DEBUFF_SLOWED, &FMythicGameplayEffectContext::SetSlow}
    };
    const FGameplayTagContainer Facets(GAS_DEBUFF_BLEEDING);
    const FGameplayTag Parent = Intents[0].Tag.RequestDirectParent();
    const FMythicWeatherDamageMod Broad = MakeMod(Environment_Weather, Parent, Mods[0].Multiplier, GAS_DEBUFF_SLOWED);
    constexpr uint32 IntentCount = UE_ARRAY_COUNT(Intents);
    for (uint32 Mask = 0; Mask < (1u << IntentCount); ++Mask) {
        FMythicGameplayEffectContext Hit;
        FGameplayTagContainer Combined = Facets;
        for (uint32 Index = 0; Index < IntentCount; ++Index) {
            if (!(Mask & (1u << Index))) continue;
            (Hit.*Intents[Index].Set)(true);
            Combined.AddTag(Intents[Index].Tag);
        }
        const auto Group = FMythicWeatherCombatRules::Resolve(MakeArrayView(&Broad, 1), Environment_Weather_Rain, nullptr, &Hit);
        if (!TestEqual(TEXT("an intent matches its parent without any source tags"), Group.StatusBonus.IsValid(), Mask != 0)) return false;
        for (const auto &Row : Mods) {
            const auto CombinedResult = FMythicWeatherCombatRules::Resolve(Mods, Row.WeatherTag, &Combined);
            const auto Borrowed = FMythicWeatherCombatRules::Resolve(Mods, Row.WeatherTag, &Facets, &Hit);
            if (!TestEqual(TEXT("borrowed facets and rolls keep the multiplier"), Borrowed.Multiplier, CombinedResult.Multiplier)
                || !TestEqual(TEXT("the same status wins in table order"), Borrowed.StatusBonus, CombinedResult.StatusBonus)) return false;
        }
    }
    TestEqual(TEXT("weather leaves the attacker's tags intact"), Facets.Num(), 1);
    return true;
}
