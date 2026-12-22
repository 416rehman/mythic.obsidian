#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GameplayEffectAggregator.h"

namespace {
FMythicPermanentStat MakeContribution(
    const FGuid RollGuid,
    const EGameplayModOp::Type ModifierOp,
    const float Magnitude) {
    FMythicPermanentStat Result;
    Result.SourceGuid = RollGuid;
    Result.ModifierOp = ModifierOp;
    Result.Magnitude = Magnitude;
    return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicModifierParity,
    "Mythic.GAS.MassExperiment.ModifierChannels",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicModifierParity::RunTest(const FString &) {
    const FGameplayTagRequirements Unconditional;
    FRandomStream Random(173);
    TArray<FMythicPermanentStat> Rows;
    int32 Overrides = 0;
    int32 Compared = 0;
    for (int32 Count = 0; Count <= 64; ++Count) {
        for (int32 Pass = 0; Pass < 32; ++Pass) {
            const float Base = Random.FRandRange(-50.f, 500.f);
            FAggregator Native(Base);
            Rows.Reset();
            bool bOverride = false;
            for (int32 Index = 1; Index <= Count; ++Index) {
                auto Op = static_cast<EGameplayModOp::Type>(Random.RandRange(0, EGameplayModOp::Max - 1));
                if (Op == EGameplayModOp::Override && Pass % 2 == 0) Op = EGameplayModOp::AddBase;
                bOverride |= Op == EGameplayModOp::Override;
                const float Value = Op == EGameplayModOp::DivideAdditive
                    ? Random.FRandRange(1.f, 3.f) : Random.FRandRange(-1.f, 2.f);
                Native.AddAggregatorMod(Value, Op, EGameplayModEvaluationChannel::Channel0, &Unconditional, &Unconditional, false);
                Rows.Add(MakeContribution(FGuid(Index, Pass, Count, 0), Op, Value));
            }
            const float Expected = Native.Evaluate(FAggregatorEvaluateParameters{});
            for (int32 I = Rows.Num() - 1; I > 0; --I) Rows.Swap(I, Random.RandRange(0, I));
            float Value = 0.f;
            if (!FMythicPermanentStat::Compose(Base, Rows, Value) || Value != Expected) {
                AddError(FString::Printf(TEXT("Modifiers n=%d pass=%d expected=%.9g result=%.9g"), Count, Pass, Expected, Value));
                return false;
            }
            Overrides += bOverride;
            ++Compared;
        }
    }
    AddInfo(FString::Printf(TEXT("ModifierStudy native=%d overrides=%d"), Compared, Overrides));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPermanentStatCompositionTest,
    "Mythic.Itemization.Affixes.PermanentStats.GASComposition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentStatCompositionTest::RunTest(const FString &Parameters) {
    const FGuid A(1, 0, 0, 0);
    const FGuid B(2, 0, 0, 0);
    const FGuid C(3, 0, 0, 0);
    const FGuid D(4, 0, 0, 0);
    const FGuid E(5, 0, 0, 0);
    const FGuid F(6, 0, 0, 0);
    const FGuid G(7, 0, 0, 0);
    const FGuid H(8, 0, 0, 0);
    const FGuid I(9, 0, 0, 0);

    const TArray<FMythicPermanentStat> Contributions{
        MakeContribution(H, EGameplayModOp::AddFinal, 3.0f),
        MakeContribution(D, EGameplayModOp::MultiplyAdditive, 1.2f),
        MakeContribution(A, EGameplayModOp::AddBase, 20.0f),
        MakeContribution(G, EGameplayModOp::MultiplyCompound, 0.8f),
        MakeContribution(E, EGameplayModOp::DivideAdditive, 2.0f),
        MakeContribution(B, EGameplayModOp::AddBase, 5.0f),
        MakeContribution(F, EGameplayModOp::DivideAdditive, 1.5f),
        MakeContribution(C, EGameplayModOp::MultiplyAdditive, 1.5f),
        MakeContribution(I, EGameplayModOp::MultiplyCompound, 1.1f),
    };

    float Composed = 0.0f;
    TestTrue(TEXT("all six non-override GAS channels compose"),
             FMythicPermanentStat::Compose(100.0f, Contributions, Composed));
    TestTrue(TEXT("composition matches ((base+add)*additive/divide*compound)+final"),
             FMath::IsNearlyEqual(Composed, 77.8f, UE_KINDA_SMALL_NUMBER));

    const TArray<FMythicPermanentStat> ZeroDivisor{
        MakeContribution(A, EGameplayModOp::DivideAdditive, 0.5f),
        MakeContribution(B, EGameplayModOp::DivideAdditive, 0.5f),
    };
    TestTrue(TEXT("near-zero additive divisor follows GAS fallback"),
             FMythicPermanentStat::Compose(10.0f, ZeroDivisor, Composed));
    TestEqual(TEXT("GAS substitutes one for a near-zero divisor"), Composed, 10.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPermanentStatOverrideTest,
    "Mythic.Itemization.Affixes.PermanentStats.DeterministicOverride",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentStatOverrideTest::RunTest(const FString &Parameters) {
    const TArray<FMythicPermanentStat> Forward{
        MakeContribution(FGuid(2, 0, 0, 0), EGameplayModOp::Override, 222.0f),
        MakeContribution(FGuid(1, 0, 0, 0), EGameplayModOp::Override, 111.0f),
        MakeContribution(FGuid(3, 0, 0, 0), EGameplayModOp::AddFinal, 999.0f),
    };
    TArray<FMythicPermanentStat> Reverse = Forward;
    Algo::Reverse(Reverse);

    float ForwardValue = 0.0f;
    float ReverseValue = 0.0f;
    TestTrue(TEXT("forward override composition succeeds"),
             FMythicPermanentStat::Compose(10.0f, Forward, ForwardValue));
    TestTrue(TEXT("reverse override composition succeeds"),
             FMythicPermanentStat::Compose(10.0f, Reverse, ReverseValue));
    TestEqual(TEXT("lexically first roll deterministically wins Override"), ForwardValue, 111.0f);
    TestEqual(TEXT("input order cannot change Override winner"), ReverseValue, ForwardValue);
    return true;
}

#endif
