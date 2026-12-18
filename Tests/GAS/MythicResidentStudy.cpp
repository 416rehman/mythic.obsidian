#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "GameFramework/WorldSettings.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMemory.h"
#include "MassCommonFragments.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "TimerManager.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectArray.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicResidentStudy {
using namespace MythicEffectStudy;
using namespace MythicAbilityStudy;

struct FResidentMemory {
    int64 Allocated;
    int64 Process;
    int32 Objects;

    static FResidentMemory Read() {
        int64 Tracked = 0;
        LLM_IF_ENABLED(Tracked = FLowLevelMemTracker::Get().GetTotalTrackedMemory(ELLMTracker::Default));
        return {Tracked, int64(FPlatformMemory::GetStats().UsedPhysical),
            GUObjectArray.GetObjectArrayNumMinusAvailable()};
    }

    void Report(FAutomationTestBase &Test, const TCHAR *Phase, const FResidentMemory &Before) const {
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy phase=%s objects_delta=%d llm_delta=%lld process_delta=%lld"),
            Phase, Objects - Before.Objects, Allocated && Before.Allocated ? Allocated - Before.Allocated : -1,
            Process - Before.Process));
    }
};

struct FHostCounts {
    int32 TickCapable = 0;
    int32 RegisteredTicks = 0;
    int32 EnabledTicks = 0;
    int32 Components = 0;
    int32 Attributes = 0;
    int32 Grants = 0;
    int32 BoundEvents = 0;
    int32 BoundVitals = 0;

    bool Inspect(AMythicNpcHusk &Body) {
        if (!Body.HasActorBegunPlay() || Body.GetIsReplicated() || Body.PrimaryActorTick.IsTickFunctionRegistered()) return false;
        for (const auto *Part : Body.GetComponents()) {
            if (Part->GetIsReplicated()) return false;
            ++Components;
            TickCapable += Part->PrimaryComponentTick.bCanEverTick;
            if (Part->PrimaryComponentTick.IsTickFunctionRegistered()) {
                ++RegisteredTicks;
                if (Part->IsComponentTickEnabled()) ++EnabledTicks;
            }
        }
        auto &ASC = Body.Abilities();
        Attributes += ASC.GetSpawnedAttributes().Num();
        Grants += ASC.GetActivatableAbilities().Num();
        for (const auto &Entry : ASC.GenericGameplayEventCallbacks) BoundEvents += Entry.Value.IsBound();
        BoundVitals += ASC.GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetHealthAttribute()).IsBound();
        BoundVitals += ASC.GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).IsBound();
        return true;
    }

    void Report(FAutomationTestBase &Test) const {
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy components=%d can_tick=%d component_ticks=%d enabled=%d attribute_sets=%d grants=%d bound_event_tags=%d bound_vital_attributes=%d"),
            Components, TickCapable, RegisteredTicks, EnabledTicks, Attributes, Grants, BoundEvents, BoundVitals));
    }
};

class FResidency final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    const int32 Count;
    const int32 Active;
    const int32 Repeats;
    const bool bCollect;
    TUniquePtr<FCohort> Group;
    TStrongObjectPtr<UGameInstance> KeepWorld;
    TArray<FSubject> Residents;
    TMap<AMythicNpcHusk *, uint64> Activations;
    FGameplayAttribute Modified;
    uint64 FirstFrame = 0;

    void Collect(const TCHAR *Phase) {
        if (!bCollect) return;
        const auto Start = FPlatformTime::Seconds();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy phase=%s gc_ms=%.5f"), Phase, (FPlatformTime::Seconds() - Start) * 1000.));
    }

    bool Acquire() {
        for (const auto &Subject : Residents) {
            auto *Body = Group->Living->ClaimHit(Subject.Entity, Subject.Id);
            if (!Body || Body->GetEntityId() != Subject.Id) return false;
        }
        return Group->Living->NumActiveHusks() == Count && Group->Living->NumHusks() == Count;
    }

    bool SampleTicks(const TCHAR *Label, int32 Expected) {
        FTimings Times;
        for (int32 I = 0; I < Repeats; ++I) {
            if (!Times.Sample([&] {
                Group->Fixture.World->Tick(LEVELTICK_All, 0.f);
                return Group->Living->NumActiveHusks() == Expected;
            })) return false;
        }
        Times.Report(Test, Label, Count);
        if (!Expected) return true;
        int32 Ticking = 0;
        for (const auto &Body : Activations) {
            if (!IsValid(Body.Key) || Body.Key->GetActivation() != Body.Value) return false;
            Ticking += Body.Key->Abilities().IsComponentTickEnabled();
        }
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy phase=%s ticking_after_dispatch=%d"), Label, Ticking));
        return true;
    }

    bool Service(const TCHAR *IdleName, const TCHAR *MotionName) {
        constexpr double StepCm = 10.;
        FTimings Idle, Motion;
        const double Start = UMythicClockSubsystem::Now(*Group->Fixture.World);
        const double Interval = GetDefault<UMythicCombatSettings>()->MovementSampleIntervalSeconds;
        for (int32 I = 0; I < Repeats; ++I) {
            const double Now = Start + (I + 1.) * Interval * 2.;
            const auto Run = [&] {
                Group->Living->ServiceHusks(*Group->Manager, Now);
                return Group->Living->NumActiveHusks() == Count;
            };
            const FVector Delta(I % 2 ? -StepCm : StepCm, 0., 0.);
            for (const auto &Subject : Residents) {
                auto &Transform = Group->Manager->GetFragmentDataChecked<FTransformFragment>(Subject.Entity);
                Transform.GetMutableTransform().AddToTranslation(Delta);
            }
            if (!Motion.Sample(Run) || !Idle.Sample(Run)) return false;
        }
        for (const auto &Subject : Residents) {
            auto *Body = Group->Living->FindHusk(Subject.Entity);
            const auto &Transform = Group->Manager->GetFragmentDataChecked<FTransformFragment>(Subject.Entity);
            if (!Body || !Body->GetActorTransform().Equals(Transform.GetTransform())) return false;
        }
        Idle.Report(Test, IdleName, Count);
        Motion.Report(Test, MotionName, Count);
        return true;
    }

    bool Exercise(const FModifierTrial &Trial) {
        auto &Source = *Group->Components[0];
        const FResidentMemory Before = FResidentMemory::Read();
        Trial.ApplyFullGas(*Group, Source);
        const FResidentMemory ActiveMemory = FResidentMemory::Read();
        FTiming Result;
        if (!Result.Compare(Test, *Group, Trial, 1)) return false;
        int32 Durations = 0;
        int32 Periods = 0;
        auto &Timers = Group->Fixture.World->GetTimerManager();
        for (int32 I = 0; I < Active; ++I) {
            const auto *Effect = Group->Components[I]->GetActiveGameplayEffect(Group->Handles[I]);
            if (!Effect) return false;
            Durations += Timers.TimerExists(Effect->DurationHandle);
            Periods += Timers.TimerExists(Effect->PeriodHandle);
        }
        ActiveMemory.Report(Test, TEXT("effects"), Before);
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy active=%d duration_timers=%d period_timers=%d"), Active, Durations, Periods));
        Collect(TEXT("effects"));
        if (!SampleTicks(TEXT("ResidentBuffedDispatch"), Count) || !Service(TEXT("ResidentActive"), TEXT("ResidentActiveMotion"))) return false;
        Trial.RemoveFullGas(*Group);
        if (!Result.Compare(Test, *Group, Trial, 0)) return false;
        for (int32 I = 0; I < Repeats; ++I) {
            for (int32 Pass = 0; Pass < 2; ++Pass) {
                if ((I + Pass) % 2 == 0) {
                    if (!Replay(Test, *Group, Trial, TEXT("ResidentGAS"), [&] { Trial.ApplyFullGas(*Group, Source); },
                            [&] { Trial.RemoveFullGas(*Group); })) return false;
                } else if (!Replay(Test, *Group, Trial, TEXT("ResidentRows"), [&] { Trial.ApplyMass(*Group, true); },
                            [&] { Trial.RemoveMass(*Group); })) return false;
            }
        }
        return true;
    }

    bool Start() {
        Group = MakeUnique<FCohort>();
        KeepWorld.Reset(Group->Fixture.Game);
        if (!Group->Create(Count, 0, true) || !Group->CheckRecipients(Test) || Group->Living->NumHusks()) return false;
        auto *Class = LoadClass<UGameplayEffect>(nullptr, PowerStack);
        if (!Class) return false;
        TStrongObjectPtr<UClass> KeepEffect(Class);
        const auto &Buff = *Class->GetDefaultObject<UGameplayEffect>();
        if (!HasSharedModifier(Buff)) return false;
        const FModifierTrial Trial{Buff, Buff.Modifiers[0], 2.5f, 60.f};
        Modified = Trial.Modifier.Attribute;
        Residents = MoveTemp(Group->Subjects);
        Group->Subjects.Append(Residents.GetData(), Active);
        Group->Ledger.SetNum(Active);
        Group->Handles.SetNum(Active);
        Group->Components.Reserve(Active);
        Activations.Reserve(Count);

        Group->Fixture.World->GetWorldSettings()->NotifyBeginPlay();
        if (!SampleTicks(TEXT("MassDispatch"), 0)) return false;
        Collect(TEXT("base"));
        const auto Before = FResidentMemory::Read();
        const auto Started = FPlatformTime::Seconds();
        if (!Acquire()) return false;
        const auto ProvisionMs = (FPlatformTime::Seconds() - Started) * 1000.;
        FResidentMemory::Read().Report(Test, TEXT("idle"), Before);
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy residents=%d active=%d provision_ms=%.6f"), Count, Active, ProvisionMs));
        FHostCounts Counts;
        for (int32 I = 0; I < Count; ++I) {
            auto *Body = Group->Living->FindHusk(Residents[I].Entity);
            if (!Body || !Counts.Inspect(*Body)) return false;
            Activations.Add(Body, Body->GetActivation());
            if (I < Active) {
                Group->Subjects[I].Base = Body->Abilities().GetNumericAttribute(Modified);
                Group->Components.Add(&Body->Abilities());
            }
        }
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy kind=%s"), *Group->Living->FindHusk(Residents[0].Entity)->GetKind().ToString()));
        Counts.Report(Test);
        if (Activations.Num() != Count) return false;
        Collect(TEXT("idle"));
        if (!SampleTicks(TEXT("ResidentDispatch"), Count)
            || !Service(TEXT("ResidentIdle"), TEXT("ResidentIdleMotion")) || !Exercise(Trial)) return false;
        for (const auto &Subject : Residents) Group->Living->CancelHuskRequest(Subject.Entity);
        FirstFrame = GFrameCounter;
        return true;
    }

    bool Reuse() {
        const auto Now = UMythicClockSubsystem::Now(*Group->Fixture.World);
        const auto Started = FPlatformTime::Seconds();
        Group->Living->ServiceHusks(*Group->Manager, Now);
        const auto Parked = FPlatformTime::Seconds();
        if (Group->Living->NumActiveHusks() != 0 || Group->Living->NumHusks() != Count || !Acquire()) return false;
        const auto Rebound = FPlatformTime::Seconds();
        int32 Reassigned = 0;
        for (int32 I = 0; I < Count; ++I) {
            auto *Body = Group->Living->FindHusk(Residents[I].Entity);
            const auto *Original = Activations.Find(Body);
            if (!Body || !Original || *Original >= Body->GetActivation()) return false;
            if (I < Active) {
                Reassigned += &Body->Abilities() != Group->Components[I];
                if (Group->Components[I]->GetActiveGameplayEffect(Group->Handles[I])
                    || Body->Abilities().GetNumericAttribute(Modified) != Group->Subjects[I].Base) return false;
            }
        }
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy reused=%d active_changed_host=%d retire_ms=%.6f rebind_ms=%.6f"),
            Count, Reassigned, (Parked - Started) * 1000., (Rebound - Parked) * 1000.));
        Collect(TEXT("reused"));
        return true;
    }

public:
    FResidency(FAutomationTestBase &InTest, int32 Total, int32 Recipients, int32 Trials)
        : Test(InTest), Count(Total), Active(Recipients), Repeats(Trials),
          bCollect(!GIsEditor && FParse::Param(FCommandLine::Get(), TEXT("MythicStudyGC"))) {}

    bool Update() override {
        if (Group && GFrameCounter == FirstFrame) return false;
        auto &Config = GetMutableDefault<UMythicPopulationSettings>()->HuskPool;
        auto Capacity = Config;
        Capacity.WarmHusksPerAttack = 0;
        Capacity.HostHuskLimit = Capacity.ServerHuskLimit = Capacity.HusksPerPlayer = Count;
        // Other worlds share these settings between latent steps.
        TGuardValue<FMythicHuskPoolConfig> ScopedCapacity(Config, Capacity);
        if (!Group) {
            if (Test.TestTrue(TEXT("One unreplicated host and matching effects for every resident"), Start())) return false;
        } else {
            Test.TestTrue(TEXT("Every host parks and returns with a fresh activation"), Reuse());
        }
        Group.Reset();
        KeepWorld.Reset();
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicResidentStudy, "Mythic.GAS.MassExperiment.ResidentHosts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicResidentStudy::RunTest(const FString &) {
    int32 Active = 1;
    int32 Repeats = 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Active);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    int32 Count = Active;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyResidents="), Count);
    if (Active <= 0 || Count < Active || Repeats <= 0) return false;
    ADD_LATENT_AUTOMATION_COMMAND(MythicResidentStudy::FResidency(*this, Count, Active, Repeats));
    return true;
}
#endif
