#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "GAS/Combat/MythicCombatStats.h"

namespace {
FMythicPermanentStat MakeContribution(
    const FGuid RollGuid,
    const EMassAbilityOperation ModifierOp,
    const float Magnitude) {
    FMythicPermanentStat Result;
    Result.SourceGuid = RollGuid;
    Result.ModifierOp = ModifierOp;
    Result.Magnitude = Magnitude;
    return Result;
}

/** The formula every stat follows, one change at a time in the order they arrive. */
struct FWrittenOutStat {
    float Added = 0.f;
    float Factor = 1.f;
    float Divisor = 1.f;
    float Compound = 1.f;
    float Final = 0.f;
    TOptional<float> Replacement;

    void Add(EMassAbilityOperation Op, float Amount) {
        switch (Op) {
        case EMassAbilityOperation::AddBase: Added += Amount; break;
        case EMassAbilityOperation::MultiplyAdditive: Factor += Amount - 1.f; break;
        case EMassAbilityOperation::DivideAdditive: Divisor += Amount - 1.f; break;
        case EMassAbilityOperation::MultiplyCompound: Compound *= Amount; break;
        case EMassAbilityOperation::AddFinal: Final += Amount; break;
        case EMassAbilityOperation::Override: if (!Replacement) Replacement = Amount; break;
        }
    }

    float Read(float Base) const {
        if (Replacement) return *Replacement;
        return (Base + Added) * Factor / (FMath::IsNearlyZero(Divisor) ? 1.f : Divisor) * Compound + Final;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicModifierParity,
    "Mythic.GAS.MassExperiment.ModifierChannels",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicModifierParity::RunTest(const FString &) {
    const int32 LastOp = StaticEnum<EMassAbilityOperation>()->NumEnums() - 2;
    FRandomStream Random(173);
    TArray<FMythicPermanentStat> Rows;
    int32 Overrides = 0;
    int32 Compared = 0;
    for (int32 Count = 0; Count <= 64; ++Count) {
        for (int32 Pass = 0; Pass < 32; ++Pass) {
            const float Base = Random.FRandRange(-50.f, 500.f);
            FWrittenOutStat Reference;
            Rows.Reset();
            bool bOverride = false;
            for (int32 Index = 1; Index <= Count; ++Index) {
                auto Op = static_cast<EMassAbilityOperation>(Random.RandRange(0, LastOp));
                if (Op == EMassAbilityOperation::Override && Pass % 2 == 0) Op = EMassAbilityOperation::AddBase;
                bOverride |= Op == EMassAbilityOperation::Override;
                const float Value = Op == EMassAbilityOperation::DivideAdditive
                    ? Random.FRandRange(1.f, 3.f) : Random.FRandRange(-1.f, 2.f);
                Reference.Add(Op, Value);
                Rows.Add(MakeContribution(FGuid(Index, Pass, Count, 0), Op, Value));
            }
            const float Expected = Reference.Read(Base);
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
    AddInfo(FString::Printf(TEXT("ModifierStudy compared=%d overrides=%d"), Compared, Overrides));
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
        MakeContribution(H, EMassAbilityOperation::AddFinal, 3.0f),
        MakeContribution(D, EMassAbilityOperation::MultiplyAdditive, 1.2f),
        MakeContribution(A, EMassAbilityOperation::AddBase, 20.0f),
        MakeContribution(G, EMassAbilityOperation::MultiplyCompound, 0.8f),
        MakeContribution(E, EMassAbilityOperation::DivideAdditive, 2.0f),
        MakeContribution(B, EMassAbilityOperation::AddBase, 5.0f),
        MakeContribution(F, EMassAbilityOperation::DivideAdditive, 1.5f),
        MakeContribution(C, EMassAbilityOperation::MultiplyAdditive, 1.5f),
        MakeContribution(I, EMassAbilityOperation::MultiplyCompound, 1.1f),
    };

    float Composed = 0.0f;
    TestTrue(TEXT("all non-override channels compose"),
             FMythicPermanentStat::Compose(100.0f, Contributions, Composed));
    TestTrue(TEXT("composition matches ((base+add)*additive/divide*compound)+final"),
             FMath::IsNearlyEqual(Composed, 77.8f, UE_KINDA_SMALL_NUMBER));

    const TArray<FMythicPermanentStat> ZeroDivisor{
        MakeContribution(A, EMassAbilityOperation::DivideAdditive, 0.5f),
        MakeContribution(B, EMassAbilityOperation::DivideAdditive, 0.5f),
    };
    TestTrue(TEXT("near-zero additive divisor falls back to one"),
             FMythicPermanentStat::Compose(10.0f, ZeroDivisor, Composed));
    TestEqual(TEXT("one replaces the divisor for a near-zero divisor"), Composed, 10.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPermanentStatOverrideTest,
    "Mythic.Itemization.Affixes.PermanentStats.DeterministicOverride",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentStatOverrideTest::RunTest(const FString &Parameters) {
    const TArray<FMythicPermanentStat> Forward{
        MakeContribution(FGuid(2, 0, 0, 0), EMassAbilityOperation::Override, 222.0f),
        MakeContribution(FGuid(1, 0, 0, 0), EMassAbilityOperation::Override, 111.0f),
        MakeContribution(FGuid(3, 0, 0, 0), EMassAbilityOperation::AddFinal, 999.0f),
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
