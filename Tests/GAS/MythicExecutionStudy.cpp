#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicCombatComponent.h"
#include "MassAbilities/Execution.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/Life/MythicCondition.h"
#include "Stats/MythicStatRules.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicExecutionStudy {
using namespace UE::MassAbilities;

/** What an instant change of this many stacks leaves, written out step by step. */
float Calculate(EMassAbilityOperation Op, float Base, float Amount, int32 Stacks) {
    const float Added = Amount * Stacks;
    const float Factor = 1.f + (Amount - 1.f) * Stacks;
    switch (Op) {
    case EMassAbilityOperation::AddBase:
    case EMassAbilityOperation::AddFinal: return Base + Added;
    case EMassAbilityOperation::MultiplyAdditive: return Base * Factor;
    case EMassAbilityOperation::DivideAdditive: return FMath::IsNearlyZero(Factor) ? Base : Base / Factor;
    case EMassAbilityOperation::MultiplyCompound: return Base * FMath::Pow(Amount, Stacks);
    default: return Amount;
    }
}

bool CompareOperations(FAutomationTestBase &Test) {
    constexpr EMassAbilityOperation Ops[] = {
        EMassAbilityOperation::AddBase, EMassAbilityOperation::MultiplyAdditive, EMassAbilityOperation::DivideAdditive,
        EMassAbilityOperation::Override, EMassAbilityOperation::MultiplyCompound, EMassAbilityOperation::AddFinal
    };
    if (!Test.TestEqual(TEXT("Every operation is compared"), int32(UE_ARRAY_COUNT(Ops)), StaticEnum<EMassAbilityOperation>()->NumEnums() - 1)) return false;
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;
    FString Error;
    if (!Plan.Compile(1, {}, Error)) return false;
    const float Base = FMythicStatRules::GetDefault(STAT_MAX_HEALTH);
    for (const auto Op : Ops) {
        for (float Amount : {-1.f, 0.f, UE_SMALL_NUMBER, .5f, 1.f, 1.2f}) {
            for (int32 Stacks : {1, 2, 5}) {
                const float Expected = Calculate(Op, Base, Amount, Stacks);
                const FExecutedModifier Output{0, static_cast<EModifierOp>(Op), Amount};
                FModifierValue Row[] = {{Base, Base}};
                if (!Execution.Apply(Plan, Row, {}, Work, MakeArrayView(&Output, 1), Stacks,
                        [](int32, float &) { return true; })
                    || !Test.TestEqual(TEXT("Instant modifier"), Row[0].Current, Expected)) return false;
            }
        }
    }
    return true;
}

struct FCondition {
    bool Eat(FAutomationTestBase &Test, UMythicCombatComponent &ASC) {
        const float Capacity = ASC.GetStat(STAT_MAX_NOURISHMENT);
        const float Portion = FMythicMetabolism::PredationMeal(Capacity);
        if (!(Portion > 0.f && Capacity > 0.f)) return false;
        FMythicSurvivalValues Needs;
        Needs.Nourishment.Maximum = Capacity;
        FMythicNeedLevels Result;
        if (!Needs.Adjust(0., {Portion}, Result)) return false;
        Test.TestEqual(TEXT("meal uses the recipient's capacity"), Result.Nourishment, FMath::Min(Portion, Capacity));
        Needs.Nourishment.Value = Capacity;
        return Needs.Adjust(0., {Portion}, Result) && Test.TestEqual(TEXT("another meal cannot overfill the gauge"), Result.Nourishment, Capacity);
    }

    static bool CheckDecay(FAutomationTestBase &Test) {
        const auto &Settings = *GetDefault<UMythicCombatSettings>();
        const float Decay = Settings.StatusBuildupDecayPerSecond;
        const float PerProc = Settings.StatusBuildupPerProc;
        if (Decay <= 0.f || PerProc <= 0.f) return false;
        FMythicStatusMeters Meters;
        const double Start = 100.;
        for (int32 I = 0; I < FMythicStatusMeters::Count; ++I) {
            const auto Meter = static_cast<EMythicStatusMeter>(I);
            const float Points = PerProc * I;
            Meters.Write(Meter, Points, Start, Decay, Settings.StatusBuildupThreshold);
            for (float Delta : {0.f, PerProc / Decay, Points * 2.f / Decay}) {
                const float Expected = UMythicCombatComponent::ComputeBuildupAfterDecay(Points, Decay, Delta);
                if (!Test.TestEqual(TEXT("player sample matches NPC decay"), Meters.Read(Meter, Start + Delta),
                                    Expected, UE_KINDA_SMALL_NUMBER)) return false;
            }
        }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicExecutionStudy, "Mythic.GAS.MassExperiment.Executions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicExecutionStudy::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    Fixture.World->InitializeActorsForPlay(FURL());
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    Clock->SetPaused(true);
    auto *ASC = Fixture.Combatant();
    ASC->SetStatBase(STAT_MAX_SHIELD,
        ASC->GetStat(STAT_MAX_HEALTH));

    MythicExecutionStudy::FCondition Condition;
    return TestTrue(TEXT("Stack arithmetic"), MythicExecutionStudy::CompareOperations(*this))
        && TestTrue(TEXT("Meal uses current maximum"), Condition.Eat(*this, *ASC))
        && TestTrue(TEXT("Buildup through a hitch"), Condition.CheckDecay(*this));
}

#endif
