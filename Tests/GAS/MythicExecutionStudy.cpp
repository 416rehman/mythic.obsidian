#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicBuildupExpiry.h"
#include "GAS/Effects/MythicRestoreCondition.h"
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
    TArray<FGameplayAttribute> Keys;
    TArray<FModifierValue> Values;
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;
    TArray<FExecutedModifier> Writes;

    bool Compile(const UAbilitySystemComponent &ASC) {
        Keys.Append(UMythicRestoreAttributes::WritableAttributes());
        for (const auto &Key : Keys) Values.Add({ASC.GetNumericAttributeBase(Key)});
        FString Error;
        return Plan.Compile(Keys.Num(), {}, Error) && Plan.Evaluate(Values, {}, Work);
    }

    bool Check(FAutomationTestBase &Test, const UAbilitySystemComponent &ASC) {
        if (!Execution.Apply(Plan, Values, {}, Work, Writes, 1, [&](int32 Slot, float &) { return Keys.IsValidIndex(Slot); })) return false;
        for (int32 I = 0; I < Keys.Num(); ++I) {
            if (!Test.TestEqual(Keys[I].GetName() + TEXT(" base"), Values[I].Base, ASC.GetNumericAttributeBase(Keys[I]))
                || !Test.TestEqual(Keys[I].GetName(), Values[I].Current, ASC.GetNumericAttribute(Keys[I]))) return false;
        }
        return true;
    }

    bool Restore(FAutomationTestBase &Test, UAbilitySystemComponent &ASC) {
        auto Spec = ASC.MakeOutgoingSpec(UMythicGE_RestoreCondition::StaticClass(), 1.f, ASC.MakeEffectContext());
        if (!Spec.IsValid()) return false;
        Writes.Reset();
        const float Amount = GetDefault<UMythicCombatSettings>()->StatusBuildupPerProc;
        const auto Gauges = UMythicAttributeSet_Defense::GetBuildupAttributes();
        for (int32 I = 0; I < Keys.Num(); ++I) {
            const int32 Gauge = Gauges.IndexOfByKey(Keys[I]);
            const float Value = Gauge != INDEX_NONE ? Amount * Gauge / Gauges.Num() : .5f;
            Spec.Data->SetSetByCallerMagnitude(Keys[I].GetUProperty()->GetFName(), Value);
            Writes.Add({I, EModifierOp::Override, Value});
        }
        return ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied() && Check(Test, ASC);
    }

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

    bool Expire(FAutomationTestBase &Test, UAbilitySystemComponent &ASC, UMythicClockSubsystem &Clock) {
        const auto Gauges = UMythicAttributeSet_Defense::GetBuildupAttributes();
        const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
        if (Gauges.Num() < 3 || Decay <= 0.f) return false;
        const double Start = Clock.GetWorldTime();
        TArray<double> Ends;
        for (const auto &Key : Gauges) {
            const int32 Slot = Keys.IndexOfByKey(Key);
            if (Slot == INDEX_NONE) return false;
            const float Amount = Values[Slot].Current;
            Ends.Add(Amount > 0.f ? Start + double(Amount) / Decay : 0.);
        }
        for (double Time : {Start, Ends[1], Ends.Last() + (Ends.Last() - Start)}) {
            Clock.Restore(Time);
            ASC.GetWorld()->Tick(LEVELTICK_All, 0.f);
            Writes.Reset();
            for (int32 I = 0; I < Ends.Num(); ++I) {
                if (!UMythicBuildupExpiry::IsDue(Ends[I], Clock.GetWorldTime())) continue;
                Writes.Add({Keys.IndexOfByKey(Gauges[I]), EModifierOp::Override, 0.f});
                Ends[I] = 0.;
            }
            if (!Check(Test, ASC)) return false;
        }
        return Test.TestTrue(TEXT("Every due gauge settled"), Writes.Num() == Gauges.Num() - 2);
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
        && TestTrue(TEXT("Restorable attributes"), Condition.Compile(*ASC))
        && TestTrue(TEXT("Full condition"), Condition.Restore(*this, *ASC))
        && TestTrue(TEXT("Meal uses current maximum"), Condition.Eat(*this, *ASC))
        && TestTrue(TEXT("Buildup through a hitch"), Condition.Expire(*this, *ASC, *Clock));
}

#endif
