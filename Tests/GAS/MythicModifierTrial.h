#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityEffectRuntime.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicStatRules.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "UObject/StrongObjectPtr.h"

namespace MythicEffectStudy {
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

/** A timed effect whose whole stack adds an amount its source gives. */
inline bool HasSharedModifier(const UMythicEffect& Effect) {
    return MythicEffectTranslation::UnsupportedBehavior(Effect).IsEmpty()
        && Effect.Lifetime == EMassEffectLifetime::Timed && Effect.Period == 0.f
        && Effect.Stacking == EMassEffectGrouping::Target && Effect.StackLimit > 0
        && Effect.Duration.GetSuppliedTag() == GAS_SETBYCALLER_DURATION && Effect.Modifiers.Num() == 1
        && Effect.Modifiers[0].Operation == EMassAbilityOperation::AddBase
        && Effect.Modifiers[0].Amount.GetSuppliedTag() == GAS_SETBYCALLER_GENERIC;
}

struct FModifierTrial {
    const UMythicEffect& Effect;
    float Magnitude;
    float Duration;
};

struct FSustainedTrial {
    enum { Recipient, Amount, Lifetime, Slots };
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
    FMassAbilityWorkspace Work;

    SIZE_T GetWorkingSize() const {
        return Runtime.GetWorkingSize() + Rows.GetAllocatedSize() + Work.GetAllocatedSize();
    }

    FMassAbilityRows View(FRow& Row) const {
        return {MakeArrayView(Row.Values, Program.NumValues()), MakeArrayView(&Row.Input, Program.NumInputs())};
    }

    bool Initialize(FText& Error, const FModifierTrial& Trial, int32 Count, int32 Grants, TFunctionRef<float(int32)> Base) {
        const auto& Effect = Trial.Effect;
        const auto* Rule = HasSharedModifier(Effect) ? FMythicStatRules::Get().Find(Effect.Modifiers[0].Stat) : nullptr;
        if (!Rule || Rule->LimitedBy.IsValid()) {
            Error = FText::FromString(TEXT("The effect needs one shared change to a stat that no other stat limits."));
            return false;
        }
        Caller = Effect.Modifiers[0].Amount.GetSuppliedTag();
        FMassAbilityStat Layout[Slots];
        Layout[Recipient] = {Rule->Stat, Rule->Default};
        if (Rule->Minimum > -MAX_flt) Layout[Recipient].Minimum = {EMassAbilityLimitMode::Fixed, Rule->Minimum};
        if (Rule->Maximum < MAX_flt) Layout[Recipient].Maximum = {EMassAbilityLimitMode::Fixed, Rule->Maximum};
        Layout[Amount] = {Caller, Trial.Magnitude};
        Layout[Lifetime] = {Effect.Duration.GetSuppliedTag(), Trial.Duration};
        FMassEffectSpec Buff;
        Buff.Lifetime = Effect.Lifetime;
        Buff.Duration.Value = Layout[Lifetime].Key;
        Buff.Group = Effect.Stacking;
        Buff.Limit = Effect.StackLimit;
        Buff.Overflow = Effect.Overflow;
        Buff.Reapply = Effect.Reapply;
        Buff.Expiry = Effect.Expiry;
        Buff.bScaleWithStacks = Effect.bScaleWithStacks;
        Buff.Modifiers.Add({Rule->Stat, EMassAbilityOperation::AddBase, 1.f, Caller});
        const auto Specs = MakeArrayView(&Buff, 1);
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
}
#endif
