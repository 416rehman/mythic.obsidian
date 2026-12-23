#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GameplayEffectAggregator.h"
#include "MassAbilities/Execution.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicExecutionStudy {
using namespace UE::MassAbilities;

bool CompareOperations(FAutomationTestBase &Test) {
    constexpr EGameplayModOp::Type Ops[] = {
        EGameplayModOp::AddBase, EGameplayModOp::MultiplyAdditive, EGameplayModOp::DivideAdditive,
        EGameplayModOp::Override, EGameplayModOp::MultiplyCompound, EGameplayModOp::AddFinal
    };
    static_assert(UE_ARRAY_COUNT(Ops) == EGameplayModOp::Max);
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;
    FString Error;
    if (!Plan.Compile(1, {}, Error)) return false;
    const float Base = GetDefault<UMythicAttributeSet_Life>()->GetMaxHealth();
    for (const auto Op : Ops) {
        for (float Amount : {-1.f, 0.f, UE_SMALL_NUMBER, .5f, 1.f, 1.2f}) {
            for (int32 Stacks : {1, 2, 5}) {
                const float Magnitude = Stacks == 1 ? Amount
                    : GameplayEffectUtilities::ComputeStackedModifierMagnitude(Amount, Stacks, Op);
                const float Expected = FAggregator::StaticExecModOnBaseValue(Base, Op, Magnitude);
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
    bool Eat(FAutomationTestBase &Test, UAbilitySystemComponent &ASC) {
        const float Capacity = ASC.GetSet<UMythicAttributeSet_Survival>()->GetMaxNourishment();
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
                const float Expected = UMythicAttributeSet_Defense::ComputeBuildupAfterDecay(Points, Decay, Delta);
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
    ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(ASC->GetOwnerActor()));
    ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Survival>(ASC->GetOwnerActor()));
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(),
        ASC->GetNumericAttribute(UMythicAttributeSet_Life::GetMaxHealthAttribute()));

    MythicExecutionStudy::FCondition Condition;
    return TestTrue(TEXT("Stack arithmetic"), MythicExecutionStudy::CompareOperations(*this))
        && TestTrue(TEXT("Meal uses current maximum"), Condition.Eat(*this, *ASC))
        && TestTrue(TEXT("Buildup through a hitch"), Condition.CheckDecay(*this));
}

#endif
