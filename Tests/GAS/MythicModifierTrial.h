#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityEffectRuntime.h"
#include "Stats/MythicStatDefinition.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "UObject/StrongObjectPtr.h"

namespace MythicEffectStudy {
inline constexpr auto PowerStack = TEXT("/Game/Mythic/GAS/Effects/Buffs/GE_Buff_Power_Stacking.GE_Buff_Power_Stacking_C");

struct FStatCohort : FCohort {
    TStrongObjectPtr<UGameInstance> Game{Fixture.Game};
    const double Deadline = FPlatformTime::Seconds() + 20.;

    FStatCohort() {
        if (Fixture.World) Fixture.World->SetShouldTick(false);
    }

    const UMythicItemizationDataRegistrySubsystem* Stats() const {
        const auto* Registry = Game.IsValid() ? Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
        return Registry && Registry->IsCoreSemanticReady() ? Registry : nullptr;
    }

    bool TimedOut(FAutomationTestBase& Test) const {
        if (Game.IsValid() && FPlatformTime::Seconds() < Deadline) return false;
        Test.AddError(TEXT("The stat registry did not load in time for the effect study."));
        return true;
    }
};

class FStatStudy final : public IAutomationLatentCommand {
    using FExercise = bool (*)(FAutomationTestBase&, FCohort&, const UMythicItemizationDataRegistrySubsystem&);
    FAutomationTestBase& Test;
    FExercise Exercise;
    FStatCohort Group;

public:
    FStatStudy(FAutomationTestBase& InTest, FExercise InExercise) : Test(InTest), Exercise(InExercise) {}

    virtual bool Update() override {
        const auto* Registry = Group.Stats();
        if (!Registry) return Group.TimedOut(Test);
        Test.TestTrue(TEXT("Compare shipped effect modifiers"), Exercise(Test, Group, *Registry));
        return true;
    }
};

inline bool HasSharedModifier(const UGameplayEffect& Effect) {
    return FMythicEffectProjection::Unsupported(Effect).IsEmpty();
}

struct FModifierTrial {
    const UGameplayEffect& Effect;
    const FGameplayModifierInfo& Modifier;
    float Magnitude;
    float Duration;
    bool bEventMagnitude = false;

    FGameplayEffectSpec MakeSpec(const FGameplayEffectContextHandle& Context) const {
        FGameplayEffectSpec Spec(&Effect, Context, 1.f);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Magnitude);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, Duration);
        return Spec;
    }

    FReceipt Read(const UAbilitySystemComponent& ASC, FActiveGameplayEffectHandle Handle) const {
        return {ASC.GetNumericAttribute(Modifier.Attribute), ASC.GetCurrentStackCount(Handle)};
    }

    void ApplyFullGas(FCohort& Group, UAbilitySystemComponent& Source) const {
        const FGameplayEffectSpec Spec = MakeSpec(Source.MakeEffectContext());
        for (int32 Index = 0; Index < Group.Components.Num(); ++Index) {
            auto* ASC = Group.Components[Index];
            Group.Handles[Index] = Source.ApplyGameplayEffectSpecToTarget(Spec, ASC);
            Group.Ledger[Index] = Read(*ASC, Group.Handles[Index]);
        }
    }

    void RemoveFullGas(FCohort& Group) const {
        for (int32 Index = 0; Index < Group.Components.Num(); ++Index) {
            auto* ASC = Group.Components[Index];
            ASC->RemoveActiveGameplayEffect(Group.Handles[Index]);
            Group.Ledger[Index] = Read(*ASC, Group.Handles[Index]);
        }
    }

    float Evaluate(float Base, float Evaluated) const {
        FAggregator Aggregate(Base);
        Aggregate.AddAggregatorMod(Evaluated, Modifier.ModifierOp, Modifier.EvaluationChannelSettings.GetEvaluationChannel(),
                                    &Modifier.SourceTags, &Modifier.TargetTags, false);
        return Aggregate.Evaluate(FAggregatorEvaluateParameters{});
    }

    void ApplyMass(FCohort& Group, bool bReuseSpec) const {
        FGameplayEffectSpec Spec;
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            if (!Group.Matches(Index)) continue;
            auto& EffectState = Group.Ledger[Index];
            if (!Spec.Def || !bReuseSpec) {
                Spec = MakeSpec({});
                Spec.CalculateModifierMagnitudes();
            }
            EffectState.Stacks = FMath::Min(Effect.GetStackLimitCount(), EffectState.Stacks + 1);
            Spec.SetStackCount(EffectState.Stacks);
            const float Value = Spec.GetModifierMagnitude(0);
            const float Base = Group.Subjects[Index].Base;
            EffectState.Current = bReuseSpec
                ? FAggregator::StaticExecModOnBaseValue(Base, Modifier.ModifierOp, Value)
                : Evaluate(Base, Value);
        }
    }

    static void RemoveMass(FCohort& Group) {
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            if (Group.Matches(Index)) Group.Ledger[Index] = {Group.Subjects[Index].Base, 0};
        }
    }
};

struct FSustainedTrial {
    static constexpr int32 Recipient = FMythicEffectProjection::Recipient;
    struct FRow {
        UE::MassAbilities::FModifierValue Values[FMythicEffectProjection::Slots];
        UE::MassAbilities::FModifierInput Input;
        UE::MassAbilities::FEffectHandle Handle;
        int32 Stacks = 0;

        FReceipt Receipt() const { return {Values[Recipient].Current, Stacks}; }
    };

    FMassAbilityProgram Program;
    UE::MassAbilities::FEffectRuntime Runtime{Program};
    TArray<FRow> Rows;
    FRow Source;
    FGameplayTag Caller;
    FGameplayTag Maximum;
    FMassAbilityWorkspace Work;

    SIZE_T GetWorkingSize() const {
        return Runtime.GetWorkingSize() + Rows.GetAllocatedSize() + Work.GetAllocatedSize();
    }

    FMassAbilityRows View(FRow& Row) const {
        return {MakeArrayView(Row.Values, Program.NumValues()), MakeArrayView(&Row.Input, Program.NumInputs())};
    }

    bool Initialize(FText& Error, const UMythicItemizationDataRegistrySubsystem& Registry,
                    const FModifierTrial& Trial, int32 Count, int32 Grants, TFunctionRef<float(int32)> Base,
                    FGameplayTag ApplicationTag = {}) {
        FMythicEffectProjection Projection;
        if (!Projection.CompareValues(Trial.Effect, Registry.GetStatRegistry(), Trial.Magnitude, Trial.Duration,
                                      Error, ApplicationTag, Trial.bEventMagnitude)) return false;
        Caller = Projection.Values[FMythicEffectProjection::Amount].Key;
        Maximum = Projection.Values[FMythicEffectProjection::Capacity].Key;
        const auto Layout = Projection.Layout();
        const auto Specs = MakeArrayView(&Projection.Buff, 1);
        if (!Program.CompileViews(Layout, {}, Error, Specs) || Program.NumInputs() > 1 || !Runtime.Compile(Specs, Error)) return false;
        Runtime.Reserve(Grants, 1);
        Runtime.ReserveCaptures(0, Grants);
        Work.Reserve(Program.NumValues(), Program.NumInputs());
        if (!Program.Initialize(View(Source), {}, Work)) return false;
        Rows.Init(Source, Count);
        for (int32 I = 0; I < Rows.Num(); ++I) {
            if (!Program.SetBase(View(Rows[I]), Layout[Recipient].Key, Base(I), Work)) return false;
        }
        return true;
    }

    bool SetMagnitude(float Value) {
        return Program.SetBase(View(Source), Caller, Value, Work);
    }

    bool Resolve(FRow& Row, const UE::MassAbilities::FEffectDelivery& Event) {
        using namespace UE::MassAbilities;
        FGameplayTag Signal;
        if (!Runtime.Resolve(Event, View(Row), {}, [](int32, float&) { return true; }, Signal)) return false;
        const auto& Update = Event.Get();
        Row.Handle = Update.Effect.Handle;
        Row.Stacks -= Update.PreviousStacks;
        if (Update.Change != EEffectChange::Removed && Update.Change != EEffectChange::Expired) Row.Stacks += Update.Effect.Spec.Stacks;
        return true;
    }

    bool Resolve(FRow& Row, UE::MassAbilities::FParticipant Target, const UE::MassAbilities::FEffectRequest* Request = nullptr) {
        UE::MassAbilities::FEffectDelivery Event;
        if (!Runtime.Poll(Runtime.GetTime(), Event) || Event.Get().Effect.Spec.Target != Target) return false;
        if (Request && (Event.Get().Effect.Spec.Source != Request->Source || Event.Get().Effect.Spec.Context != Request->Context)) return false;
        return Resolve(Row, Event);
    }

    bool Grant(FRow& Row, const UE::MassAbilities::FEffectRequest& Request) {
        return Runtime.Apply(Request, View(Source).Values) == UE::MassAbilities::EEffectResult::Applied && Resolve(Row, Request.Target, &Request);
    }
};

struct FTiming {
    double ApplyMs = 0.;
    double RemoveMs = 0.;
    int64 Checks = 0;

    bool Compare(FAutomationTestBase& Test, const FCohort& Group, const FModifierTrial& Trial, int32 Round) {
        const int32 Expected = FMath::Min(Trial.Effect.GetStackLimitCount(), Round);
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            const FReceipt& Actual = Group.Ledger[Index];
            const float Value = Group.Subjects[Index].Base + Expected * Trial.Magnitude;
            if (Actual.Current != Value || Actual.Stacks != Expected) {
                Test.AddError(FString::Printf(TEXT("Subject %d round %d expected %g at %d stacks, got %g at %d"),
                    Index, Round, Value, Expected, Actual.Current, Actual.Stacks));
                return false;
            }
            ++Checks;
        }
        return true;
    }
};

template<typename ApplyType, typename RemoveType>
bool Replay(FAutomationTestBase& Test, FCohort& Group, const FModifierTrial& Trial, const TCHAR* Method,
            ApplyType&& Apply, RemoveType&& Remove) {
    FTiming Timing;
    const int32 Rounds = Trial.Effect.GetStackLimitCount() + 1;
    for (int32 Round = 1; Round <= Rounds; ++Round) {
        const double Start = FPlatformTime::Seconds();
        Apply();
        Timing.ApplyMs += (FPlatformTime::Seconds() - Start) * 1000.;
        if (!Timing.Compare(Test, Group, Trial, Round)) return false;
    }
    const double Start = FPlatformTime::Seconds();
    Remove();
    Timing.RemoveMs = (FPlatformTime::Seconds() - Start) * 1000.;
    if (!Timing.Compare(Test, Group, Trial, 0)) return false;
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=%s recipients=%d rounds=%d checked=%lld apply_ms=%.5f remove_ms=%.5f"),
        Method, Group.Subjects.Num(), Rounds, Timing.Checks, Timing.ApplyMs, Timing.RemoveMs));
    return true;
}
}
#endif
