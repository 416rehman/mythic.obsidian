#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityEffectRuntime.h"
#include "Stats/MythicStatDefinition.h"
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

inline bool HasSharedModifier(const UGameplayEffect& Effect) {
    return FMythicEffectProjection::Unsupported(Effect).IsEmpty();
}

struct FModifierTrial {
    const UGameplayEffect& Effect;
    const FGameplayModifierInfo& Modifier;
    float Magnitude;
    float Duration;
    bool bEventMagnitude = false;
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
}
#endif
