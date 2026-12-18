#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicBuildupExpiry.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GameplayEffectAggregator.h"
#include "MassAbilities/Execution.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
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
    struct FBound {
        const FMythicBoundedAttributePair *Pair = nullptr;
        int32 Maximum = INDEX_NONE;
    };

    TArray<FGameplayAttribute> Keys;
    TArray<FBound> Bounds;
    TArray<FModifierValue> Values;
    FModifierPlan Plan;
    FModifierWorkspace Work;
    FExecutionWorkspace Execution;
    TArray<FExecutedModifier> Writes;
    TArray<int32> Boundary;
    int32 RestoreCount = 0;

    bool Compile(const UAbilitySystemComponent &ASC) {
        Keys.Append(UMythicVitalBoundary::WritableAttributes(true));
        RestoreCount = Keys.Num();
        for (const auto &Key : UMythicVitalBoundary::WritableAttributes(false)) {
            const int32 Slot = Keys.IndexOfByKey(Key);
            if (Slot == INDEX_NONE) return false;
            Boundary.Add(Slot);
        }
        for (int32 I = 0; I < RestoreCount; ++I) {
            const auto *Set = Keys[I].GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
            auto &Bound = Bounds.AddDefaulted_GetRef();
            Bound.Pair = Set->FindBoundedPairByCurrent(Keys[I]);
            if (Bound.Pair) Bound.Maximum = Keys.AddUnique(Bound.Pair->MaximumAttribute);
        }
        for (const auto &Key : Keys) Values.Add({ASC.GetNumericAttributeBase(Key)});
        FString Error;
        return Plan.Compile(Keys.Num(), {}, Error) && Plan.Evaluate(Values, {}, Work);
    }

    bool Check(FAutomationTestBase &Test, const UAbilitySystemComponent &ASC) {
        if (!Execution.Apply(Plan, Values, {}, Work, Writes, 1, [&](int32 Slot, float &Base) {
            if (!Bounds.IsValidIndex(Slot)) return false;
            const auto &Bound = Bounds[Slot];
            if (Bound.Pair) Base = UMythicAttributeSet::ClampBaseValue(*Bound.Pair, Base, Values[Bound.Maximum].Current);
            return true;
        })) return false;
        for (int32 I = 0; I < Keys.Num(); ++I) {
            if (!Test.TestEqual(Keys[I].GetName() + TEXT(" base"), Values[I].Base, ASC.GetNumericAttributeBase(Keys[I]))
                || !Test.TestEqual(Keys[I].GetName(), Values[I].Current, ASC.GetNumericAttribute(Keys[I]))) return false;
        }
        return true;
    }

    bool Restore(FAutomationTestBase &Test, UAbilitySystemComponent &ASC, bool bRestore) {
        auto Spec = ASC.MakeOutgoingSpec(bRestore ? UMythicGE_RestoreCondition::StaticClass()
            : UMythicGE_VitalBoundary::StaticClass(), 1.f, ASC.MakeEffectContext());
        if (!Spec.IsValid()) return false;
        Writes.Reset();
        const float Amount = GetDefault<UMythicCombatSettings>()->StatusBuildupPerProc;
        const auto Gauges = UMythicAttributeSet_Defense::GetBuildupAttributes();
        for (int32 I = 0; I < Keys.Num(); ++I) {
            float Value = bRestore ? .5f : .25f;
            if (I < RestoreCount && Bounds[I].Pair) Value *= Values[Bounds[I].Maximum].Current;
            const int32 Gauge = Gauges.IndexOfByKey(Keys[I]);
            if (Gauge != INDEX_NONE) Value = bRestore ? Amount * Gauge / Gauges.Num() : Amount;
            Spec.Data->SetSetByCallerMagnitude(Keys[I].GetUProperty()->GetFName(), Value);
            if (bRestore ? I < RestoreCount : Boundary.Contains(I)) Writes.Add({I, EModifierOp::Override, Value});
        }
        return ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied() && Check(Test, ASC);
    }

    bool Eat(FAutomationTestBase &Test, UAbilitySystemComponent &ASC) {
        const int32 Food = Keys.IndexOfByKey(UMythicAttributeSet_Survival::GetNourishmentAttribute());
        if (!Bounds.IsValidIndex(Food) || !Bounds[Food].Pair) return false;
        const float Capacity = Values[Bounds[Food].Maximum].Current;
        const float Portion = UMythicValuesSettings::Get().PredationMealFraction * Capacity;
        if (!(Portion > 0.f && Capacity > 0.f)) return false;
        Writes.Reset();
        Writes.Add({Food, EModifierOp::AddBase, Portion});
        const int32 Meals = FMath::CeilToInt((Capacity - Values[Food].Current) / Portion) + 1;
        for (int32 I = 0; I < Meals; ++I) {
            if (!ASC.ApplyGameplayEffectToSelf(GetDefault<UMythicGE_PredationMeal>(), 1.f, ASC.MakeEffectContext()).WasSuccessfullyApplied()
                || !Check(Test, ASC)) return false;
        }
        return Test.TestEqual(TEXT("Another meal cannot overfill the gauge"), Values[Food].Base, Capacity);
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
        && TestTrue(TEXT("Bounded attributes"), Condition.Compile(*ASC))
        && TestTrue(TEXT("Full condition"), Condition.Restore(*this, *ASC, true))
        && TestTrue(TEXT("Vital boundary"), Condition.Restore(*this, *ASC, false))
        && TestTrue(TEXT("Meal uses current maximum"), Condition.Eat(*this, *ASC))
        && TestTrue(TEXT("Buildup through a hitch"), Condition.Expire(*this, *ASC, *Clock));
}

#endif
