
#include "Misc/AutomationTest.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Survival/SurvivalCore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "World/Survival/SurvivalTags.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivalRatesTest, "Mythic.GAS.Survival.RatesAreAttributes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivalRatesTest::RunTest(const FString &) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!Player || !Clock) return false;
    Clock->SetPaused(true);
    InitializeAbilityTestPlayer(Player, false);
    if (!InitializeAbilityTestAvatar(Player)) return false;
    auto *ASC = Player->GetMythicAbilitySystemComponent();
    const auto *Set = ASC->GetSet<UMythicAttributeSet_Survival>();
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    const auto &Values = UMythicValuesSettings::Get();
    const FSurvivalThresholds Thresholds(Values);
    if (!TestTrue(TEXT("the real player owns authored drain rates"), Set && Utility && Values.bSurvivalNeedsEnabled
        && Values.NourishmentDecayPerSecond > 0.f && Values.HydrationDecayPerSecond > 0.f
        && Set->GetNourishmentDecayRate() == Values.NourishmentDecayPerSecond && Set->GetHydrationDecayRate() == Values.HydrationDecayPerSecond)) return false;

    const auto Active = [&](const TSoftClassPtr<UGameplayEffect> &Effect) {
        FGameplayEffectQuery Query;
        Query.EffectDefinition = Effect.Get();
        return Effect.IsValid() && ASC->GetActiveEffects(Query).Num() == 1;
    };
    if (!TestTrue(TEXT("full nourishment applies the shipped Well Fed effect"), Active(Values.SurvivalWellFedEffect))) return false;
    const float FedRegen = Utility->GetStaminaRegenRate();
    const float Start = Set->GetNourishment();
    const float Rate = Set->GetNourishmentDecayRate();
    const float Step = Values.SurvivalTickInterval;
    const auto Elapse = [Clock](double Delta) { Clock->Restore(Clock->GetWorldTime() + Delta, true); };
    Elapse(Step);
    TestEqual(TEXT("a read integrates food without writing GAS"), Set->GetNourishment(), Start - Rate * Step, UE_KINDA_SMALL_NUMBER);
    auto *Body = UMythicLifeComponent::FindHealthComponent(ASC->GetAvatarActor());
    if (!Body) return false;
    TestEqual(TEXT("a read keeps the initial Mass sample intact"), Body->GetSurvivalValues().Nourishment.Value, Start);
    const auto Supply = [](FGameplayEffectSpec &Spec, const FGameplayAttribute &Gauge, float Value) {
        Spec.SetSetByCallerMagnitude(Gauge.GetUProperty()->GetFName(), Value);
    };
    FGameplayEffectSpec Half(GetDefault<UMythicGE_RestoreCondition>(), ASC->MakeEffectContext(), 1.f);
    Supply(Half, Set->GetNourishmentDecayRateAttribute(), Rate / 2.f);
    if (!ASC->ApplyGameplayEffectSpecToSelf(Half).WasSuccessfullyApplied()) return false;
    const float Mid = Set->GetNourishment();
    Elapse(Step);
    TestEqual(TEXT("changing the rate settles only the old segment"), Mid, Start - Rate * Step, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("a GE halving the drain halves subsequent hunger"), Set->GetNourishment(), Mid - Rate * Step / 2.f, UE_KINDA_SMALL_NUMBER);

    auto Meal = Set->GetLevels();
    Meal.Nourishment = Thresholds.WellFedExit * Set->GetMaxNourishment() + Set->GetNourishmentDecayRate() * Step;
    Meal.Hydration = Thresholds.DehydratedEnter * Set->GetMaxHydration() + Set->GetHydrationDecayRate() * Step;
    if (!Body->CommitNeeds(Meal)) return false;
    if (!TestTrue(TEXT("the effect survives inside its hysteresis band"), Active(Values.SurvivalWellFedEffect))) return false;

    auto Previous = Body->GetSurvivalValues();
    int32 Settlements = 0;
    const auto Handle = ASC->OnVitalRateChanged.AddLambda([&] {
        const auto &Current = Body->GetSurvivalValues();
        if (Current.Nourishment == Previous.Nourishment && Current.Hydration == Previous.Hydration) return;
        ++Settlements;
        TestEqual(TEXT("both drains settled together"), Current.Nourishment.WrittenAt, Current.Hydration.WrittenAt);
        Previous = Current;
    });
    ON_SCOPE_EXIT { ASC->OnVitalRateChanged.Remove(Handle); };
    Clock->Restore(Clock->GetWorldTime() + Step + Step);
    World->Tick(LEVELTICK_All, 0.f);
    Clock->SetPaused(true);
    TestEqual(TEXT("coincident crossings publish once"), Settlements, 1);
    TestTrue(TEXT("the authored thresholds change the active combat modifiers"),
        !Active(Values.SurvivalWellFedEffect) && Active(Values.SurvivalDehydratedEffect) && Utility->GetStaminaRegenRate() < FedRegen);
    Elapse(Step);
    const float BeforeDrink = Set->GetHydration();
    const float Drink = Set->GetMaxHydration() * Thresholds.DehydratedExit;
    if (!Body->AdjustNeeds({0.f, Drink})) return false;
    TestEqual(TEXT("a drink adds to the projected water value"), Set->GetHydration(), BeforeDrink + Drink, UE_KINDA_SMALL_NUMBER);
    TestFalse(TEXT("rehydration clears the actual Dehydrated effect"), Active(Values.SurvivalDehydratedEffect));
    const auto BeforeInvalid = Body->GetSurvivalValues();
    TestFalse(TEXT("a bad wetness change rejects the entire drink"),
              Body->AdjustNeeds({0.f, Drink, 0.f, std::numeric_limits<float>::quiet_NaN()}));
    TestTrue(TEXT("failed drinking cannot grant water"), Body->GetSurvivalValues() == BeforeInvalid);
    ASC->AddLooseGameplayTag(TAG_Status_Warm);
    const float Warmth = Set->GetWarmth();
    Elapse(Step);
    const float Heated = FMath::Min(Warmth + Step * Values.WarmSourceWarmthPerSecond, Set->GetMaxWarmth());
    TestEqual(TEXT("the real heat tag changes the exposure segment"), Set->GetWarmth(), Heated, UE_KINDA_SMALL_NUMBER);
    ASC->RemoveLooseGameplayTag(TAG_Status_Warm);
    TestEqual(TEXT("leaving a warm source keeps accrued heat"), Set->GetWarmth(), Heated, UE_KINDA_SMALL_NUMBER);
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSurvivalTest,
    "Mythic.World.Survival",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivalTest::RunTest(const FString &Parameters) {
    using Core = FMythicSurvivalCore;

    {
        const FSurvivalThresholds T;
        const auto &Values = UMythicValuesSettings::Get();
        const float FedExit = T.NextDrainBoundary(true, Values.NourishmentCapacity, Values.NourishmentCapacity);
        const float Starving = T.NextDrainBoundary(true, FedExit, Values.NourishmentCapacity);
        const float Parched = T.NextDrainBoundary(false, Values.HydrationCapacity, Values.HydrationCapacity);
        TestFalse(TEXT("the first food edge clears Well Fed"), Core::ResolveHighBand(true, FedExit / Values.NourishmentCapacity,
            T.WellFedEnter, T.WellFedExit));
        TestTrue(TEXT("the next food edge enters Starving"), Core::ResolveLowBand(false, Starving / Values.NourishmentCapacity,
            T.StarvingEnter, T.StarvingExit));
        TestTrue(TEXT("the water edge enters Dehydrated"), Core::ResolveLowBand(false, Parched / Values.HydrationCapacity,
            T.DehydratedEnter, T.DehydratedExit));
        const float SafeHyd = 0.5f, SafeWarm = 0.5f, Dry = 0.0f;

        uint8 M = Core::ResolveStatus(0.17f, SafeHyd, SafeWarm, Dry, T, ESSB_None);
        TestFalse(TEXT("starving: 0.17 from inactive → not starving"), (M & ESSB_Starving) != 0);

        M = Core::ResolveStatus(0.14f, SafeHyd, SafeWarm, Dry, T, ESSB_None);
        TestTrue(TEXT("starving: 0.14 → starving"), (M & ESSB_Starving) != 0);

        M = Core::ResolveStatus(0.17f, SafeHyd, SafeWarm, Dry, T, ESSB_Starving);
        TestTrue(TEXT("starving: 0.17 from active → stays starving (sticky band)"), (M & ESSB_Starving) != 0);

        M = Core::ResolveStatus(0.21f, SafeHyd, SafeWarm, Dry, T, ESSB_Starving);
        TestFalse(TEXT("starving: 0.21 → clears"), (M & ESSB_Starving) != 0);

        {
            uint8 Prev = ESSB_None;
            const float BandVals[] = {0.16f, 0.19f, 0.16f, 0.18f, 0.17f};
            for (float V : BandVals) {
                const uint8 Now = Core::ResolveStatus(V, SafeHyd, SafeWarm, Dry, T, Prev);
                TestEqual(TEXT("starving: no flicker inside dead-band"), (Now & ESSB_Starving), (Prev & ESSB_Starving));
                Prev = Now;
            }
        }

        M = Core::ResolveStatus(0.90f, SafeHyd, SafeWarm, Dry, T, ESSB_None);
        TestTrue(TEXT("wellfed: 0.90 → well fed"), (M & ESSB_WellFed) != 0);
        M = Core::ResolveStatus(0.82f, SafeHyd, SafeWarm, Dry, T, ESSB_WellFed);
        TestTrue(TEXT("wellfed: 0.82 from active → stays (sticky)"), (M & ESSB_WellFed) != 0);
        M = Core::ResolveStatus(0.79f, SafeHyd, SafeWarm, Dry, T, ESSB_WellFed);
        TestFalse(TEXT("wellfed: 0.79 → clears"), (M & ESSB_WellFed) != 0);

        M = Core::ResolveStatus(0.5f, 0.10f, SafeWarm, Dry, T, ESSB_None);
        TestTrue(TEXT("dehydrated: 0.10 → dehydrated"), (M & ESSB_Dehydrated) != 0);
        M = Core::ResolveStatus(0.5f, 0.25f, SafeWarm, Dry, T, ESSB_Dehydrated);
        TestFalse(TEXT("dehydrated: 0.25 → clears"), (M & ESSB_Dehydrated) != 0);
    }

    {
        FSurvivalThresholds T;

        uint8 M = Core::ResolveStatus(0.5f, 0.5f, 0.28f, 0.0f, T, ESSB_None);
        TestFalse(TEXT("cold: 0.28 warmth dry → not cold"), (M & ESSB_Cold) != 0);

        M = Core::ResolveStatus(0.5f, 0.5f, 0.28f, 1.0f, T, ESSB_None);
        TestTrue(TEXT("cold: 0.28 warmth soaked → cold (aggravated)"), (M & ESSB_Cold) != 0);

        M = Core::ResolveStatus(0.5f, 0.5f, 0.10f, 0.0f, T, ESSB_None);
        TestTrue(TEXT("cold: 0.10 warmth → cold"), (M & ESSB_Cold) != 0);
        M = Core::ResolveStatus(1.f, 1.f, 1.f, 0.f, T, ESSB_None);
        TestTrue(TEXT("full warmth exceeds the authored heat threshold"), (M & ESSB_Overheated) != 0);
    }

    {
        const FWarmthWetnessRates Rates;
        const float Wetness = Rates.MaxWetness;
        const float Warmth = Rates.NeutralWarmth;
        const auto Fire = Core::Exposure(true, false, true, true, Warmth, Wetness, Rates);
        TestEqual(TEXT("a heat source overrides snow"), Fire.Warmth, Rates.WarmSourceWarmthPerSecond);
        TestEqual(TEXT("a heat source dries wet clothing"), Fire.Wetness, -Rates.DryingPerSecond);
        const auto Dry = Core::Exposure(false, false, true, false, Warmth, 0.f, Rates);
        const auto Wet = Core::Exposure(false, false, true, false, Warmth, Wetness, Rates);
        TestEqual(TEXT("wet chill adds to the cold drain"), Wet.Warmth, Dry.Warmth - Rates.WetChillWarmthPerSecond);
        const auto Rain = Core::Exposure(false, false, false, true, Warmth, 0.f, Rates);
        TestEqual(TEXT("rain wets at the authored rate"), Rain.Wetness, Rates.WettingPerSecond);
        const auto Shelter = Core::Exposure(false, true, true, true, 0.f, Wetness, Rates);
        TestTrue(TEXT("shelter dries and recovers toward neutral"),
            Shelter.Wetness == -Rates.DryingPerSecond && Shelter.Warmth == Rates.PassiveWarmthRegenPerSecond
            && Shelter.Goal == Rates.NeutralWarmth);
        const auto Saturated = Core::Exposure(false, false, true, true, 0.f, Wetness, Rates);
        TestTrue(TEXT("a saturated player at the warmth floor needs no wake"), Saturated.Warmth == 0.f && Saturated.Wetness == 0.f);
    }

    {
        TestTrue(TEXT("gate: enabled + set + alive → active"), Core::IsSurvivalActive(true, true, false));
        TestFalse(TEXT("gate: master OFF → inactive (today's behaviour)"), Core::IsSurvivalActive(false, true, false));
        TestFalse(TEXT("gate: no set → inactive"), Core::IsSurvivalActive(true, false, false));
        TestFalse(TEXT("gate: dead → inactive"), Core::IsSurvivalActive(true, true, true));
        TestFalse(TEXT("gate: all off → inactive"), Core::IsSurvivalActive(false, false, true));
    }

    return true;
}
