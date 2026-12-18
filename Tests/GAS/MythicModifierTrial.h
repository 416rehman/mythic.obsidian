#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "GameplayEffectComponent.h"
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
    if (Effect.Modifiers.Num() != 1 || !Effect.Executions.IsEmpty() || Effect.FindComponent<UGameplayEffectComponent>()
        || Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || Effect.Period.GetValueAtLevel(1.f) != 0.f
        || Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
        || Effect.DurationMagnitude.GetSetByCallerFloat().DataTag != GAS_SETBYCALLER_DURATION) return false;
    const auto& Mod = Effect.Modifiers[0];
    const auto Stacking = Effect.GetStackingType();
    return Mod.Attribute.IsValid() && Mod.Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet::StaticClass())
        && Mod.ModifierOp == EGameplayModOp::AddBase && Mod.SourceTags.IsEmpty() && Mod.TargetTags.IsEmpty()
        && Mod.ModifierMagnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller
        && Mod.ModifierMagnitude.GetSetByCallerFloat().DataTag == GAS_SETBYCALLER_GENERIC
        && (Stacking == EGameplayEffectStackingType::None || (Stacking == EGameplayEffectStackingType::AggregateByTarget
            && Effect.GetStackLimitCount() > 0 && !Effect.bDenyOverflowApplication));
}

inline UE::MassAbilities::FEffectPolicy LifetimeOf(const UGameplayEffect& Def) {
    using namespace UE::MassAbilities;
    FEffectPolicy Policy;
    switch (Def.DurationPolicy) {
    case EGameplayEffectDurationType::Instant: return Policy;
    case EGameplayEffectDurationType::Infinite: Policy.Lifetime = ELifetime::Infinite; break;
    case EGameplayEffectDurationType::HasDuration: Policy.Lifetime = ELifetime::Timed; break;
    }
    if (Def.Period.GetValueAtLevel(1.f) > 0.f) {
        Policy.bExecuteOnApply = Def.bExecutePeriodicEffectOnApplication;
        switch (Def.PeriodicInhibitionPolicy) {
        case EGameplayEffectPeriodInhibitionRemovedPolicy::NeverReset: break;
        case EGameplayEffectPeriodInhibitionRemovedPolicy::ResetPeriod: Policy.Resume = EResume::Restart; break;
        case EGameplayEffectPeriodInhibitionRemovedPolicy::ExecuteAndResetPeriod: Policy.Resume = EResume::Execute; break;
        }
    }
    if (Def.GetStackingType() == EGameplayEffectStackingType::None) return Policy;
    Policy.Group = Def.GetStackingType() == EGameplayEffectStackingType::AggregateBySource ? EGroupBy::Source : EGroupBy::Target;
    Policy.Limit = Def.GetStackLimitCount();
    if (Def.bDenyOverflowApplication) Policy.Overflow = Def.bClearStackOnOverflow ? EOverflow::Clear : EOverflow::Deny;
    Policy.bResetPeriod = Def.StackPeriodResetPolicy == EGameplayEffectStackingPeriodPolicy::ResetOnSuccessfulApplication;
    if (Policy.Lifetime == ELifetime::Timed) {
        switch (Def.StackDurationRefreshPolicy) {
        case EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication: break;
        case EGameplayEffectStackingDurationPolicy::NeverRefresh: Policy.Reapply = EReapply::Keep; break;
        case EGameplayEffectStackingDurationPolicy::ExtendDuration: Policy.Reapply = EReapply::Extend; break;
        }
        switch (Def.GetStackExpirationPolicy()) {
        case EGameplayEffectStackingExpirationPolicy::ClearEntireStack: break;
        case EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration: Policy.Expiry = EExpiry::LoseStack; break;
        case EGameplayEffectStackingExpirationPolicy::RefreshDuration: Policy.Expiry = EExpiry::Renew; break;
        }
    }
    return Policy;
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
    enum EValue { Recipient, Amount, Lifetime, Capacity, Slots };
    struct FRow {
        UE::MassAbilities::FModifierValue Values[Slots];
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

    static FMassAbilityLimit Fixed(float Value, bool bDiscard) {
        return {EMassAbilityLimitMode::Fixed, Value, {}, bDiscard};
    }

    bool BindLimits(const UMythicItemizationDataRegistrySubsystem& Registry, const FGameplayAttribute& Attribute,
                    FMassAbilityParameter (&Values)[Slots], FText& Error) {
        const auto* Set = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
        auto& Stat = Values[Recipient];
        if (const auto* Pair = Set->FindBoundedPairByCurrent(Attribute)) {
            const auto* Cap = Registry.FindStat(Pair->MaximumAttribute);
            if (!Cap) {
                Error = FText::FromString(FString::Printf(TEXT("No maximum stat for %s"), *Attribute.GetName()));
                return false;
            }
            Maximum = Cap->StatTag;
            Values[Capacity] = {Maximum, Pair->MaximumAttribute.GetNumericValue(Set)};
            Values[Capacity].Minimum = Fixed(Pair->MaximumFloor, true);
            Stat.Minimum = Fixed(Pair->CurrentFloor, true);
            Stat.Maximum = {EMassAbilityLimitMode::Value, 0.f, Maximum,
                Pair->BaseOverflowPolicy == EMythicAttributeBaseOverflowPolicy::Discard};
        } else if (const auto* Upper = Set->FindBoundedPairByMaximum(Attribute)) {
            Stat.Minimum = Fixed(Upper->MaximumFloor, true);
        } else if (const auto Limits = Set->GetFixedLimits(Attribute); Limits.Reason) {
            Stat.Minimum = Fixed(Limits.Minimum, Limits.bClampBase);
            if (Limits.Maximum < MAX_flt) Stat.Maximum = Fixed(Limits.Maximum, Limits.bClampBase);
        }
        return true;
    }

    bool Initialize(FText& Error, const UMythicItemizationDataRegistrySubsystem& Registry,
                    const FModifierTrial& Trial, int32 Count, int32 Grants, TFunctionRef<float(int32)> Base,
                    FGameplayTag ApplicationTag = {}) {
        const auto* Stat = Registry.FindStat(Trial.Modifier.Attribute);
        if (!Stat) {
            Error = FText::FromString(FString::Printf(TEXT("Missing stat for %s"), *Trial.Modifier.Attribute.GetName()));
            return false;
        }
        const auto Policy = LifetimeOf(Trial.Effect);
        FMassEffectSpec Buff;
        Buff.ApplicationTag = ApplicationTag;
        Buff.Lifetime = EMassEffectLifetime(Policy.Lifetime);
        Buff.Group = EMassEffectGrouping(Policy.Group);
        Buff.Limit = Policy.Limit;
        Buff.Overflow = EMassEffectOverflow(Policy.Overflow);
        Buff.Reapply = EMassEffectReapply(Policy.Reapply);
        Buff.Expiry = EMassEffectExpiry(Policy.Expiry);
        Buff.bResetPeriod = Policy.bResetPeriod;
        Buff.bScaleWithStacks = Trial.Effect.bFactorInStackCount;
        Buff.bExecuteOnApply = Policy.bExecuteOnApply;
        Buff.Resume = EMassEffectResume(Policy.Resume);
        Buff.Period.Fixed = Trial.Effect.Period.GetValueAtLevel(1.f);
        Buff.GrantedTags = Trial.Effect.GetGrantedTags();
        if (Trial.Modifier.ModifierOp != EGameplayModOp::AddBase
            || Trial.Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
            || Trial.Modifier.ModifierMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller) {
            Error = FText::FromString(TEXT("The effect needs one additive change with a caller amount and duration."));
            return false;
        }
        Buff.Duration.Value = Trial.Effect.DurationMagnitude.GetSetByCallerFloat().DataTag;
        Caller = Trial.Modifier.ModifierMagnitude.GetSetByCallerFloat().DataTag;
        if (!Caller.IsValid() || !Buff.Duration.Value.IsValid()) {
            Error = FText::FromString(TEXT("Both caller values need tags."));
            return false;
        }
        const FGameplayTag Capture = Trial.bEventMagnitude ? FGameplayTag{} : Caller;
        if (Buff.Period.Fixed > 0.f) {
            Buff.Outputs.Add({Stat->StatTag, EMassAbilityOperation::AddBase, 1.f, {}, Capture, Trial.bEventMagnitude});
        } else {
            auto& Change = Buff.Modifiers.Add_GetRef({Stat->StatTag, EMassAbilityOperation::AddBase, 1.f, Capture});
            Change.bScaleByEvent = Trial.bEventMagnitude;
        }
        FMassAbilityParameter Parameters[Slots]{{Stat->StatTag}, {Caller, Trial.Magnitude}, {Buff.Duration.Value, Trial.Duration}};
        if (!BindLimits(Registry, Trial.Modifier.Attribute, Parameters, Error)) return false;
        const auto Layout = MakeArrayView(Parameters, Maximum.IsValid() ? int32(Slots) : int32(Capacity));
        const auto Specs = MakeArrayView(&Buff, 1);
        if (!Program.CompileViews(Layout, {}, Error, Specs) || Program.NumInputs() > 1 || !Runtime.Compile(Specs, Error)) return false;
        Runtime.Reserve(Grants, 1);
        Runtime.ReserveCaptures(0, Grants);
        Work.Reserve(Program.NumValues(), Program.NumInputs());
        if (!Program.Initialize(View(Source), {}, Work)) return false;
        Rows.Init(Source, Count);
        for (int32 I = 0; I < Rows.Num(); ++I) {
            if (!Program.SetBase(View(Rows[I]), Stat->StatTag, Base(I), Work)) return false;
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
