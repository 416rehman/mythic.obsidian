#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "MassAbilities/Captures.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicEffectStudy.h"

namespace MythicIntentStudy {
using namespace UE::MassAbilities;
using namespace MythicCombat;

struct FGasAction {
    FGameplayEffectSpecHandle Spec;
    FMythicGameplayEffectContext *Context = nullptr;

    bool Prepare(UAbilitySystemComponent &ASC, TSubclassOf<UGameplayEffect> Class) {
        Spec = ASC.MakeOutgoingSpec(Class, 1.f, ASC.MakeEffectContext());
        if (!Spec.IsValid()) return false;
        Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.Data->GetContext());
        return Context != nullptr;
    }
};

struct FTrial {
    enum EPath { Apply, Direct, Live, Batch, PathCount };
    MythicEffectStudy::FCohort Group;
    TConstArrayView<FMythicStatusProc> Procs;
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    TArray<FGasAction> Applied;
    TArray<FGasAction> DirectSpecs;
    TArray<FMythicGameplayEffectContext> LiveContexts;
    const UGameplayEffect *Effect = nullptr;
    TArray<FGameplayTag> Types;
    TArray<FModifierValue> Values;
    TArray<FMythicHitIntent> Results;
    TArray<FHitRollKey> Keys;
    FCapturePlan Plan;
    TArray<float> Arguments;
    int64 Rolls = 0;
    int64 Hits = 0;
    int64 Overrides = 0;

    bool Initialize(FAutomationTestBase &Test, int32 Count, int32 Held) {
        if (!Group.Create(Count, Held) || !Group.CheckRecipients(Test)) return false;
        const auto *Registry = Group.Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
        if (!Registry) return false;
        Procs = Registry->GetOnHit();
        if (Procs.IsEmpty() || Count > MAX_int32 / (Procs.Num() + 1)) return false;
        TArray<FGameplayAttribute> Attributes;
        Attributes.Add(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute());
        Types.Add(GAS_HIT_CRITICAL);
        for (const auto &Proc : Procs) {
            Attributes.Add(Proc.Chance.AttributeToCapture);
            Types.Add(Proc.Type);
        }
        TArray<FAttributeRead> Reads;
        for (int32 Slot = 0; Slot < Types.Num(); ++Slot) Reads.Add({EParticipant::Source, Slot, EReadTime::Live});
        FString Error;
        if (!Plan.Compile(Types.Num(), 0, Reads, Error)) return false;
        Arguments.SetNum(Types.Num());
        Results.SetNum(Count * Types.Num());
        Values.Reserve(Results.Num());
        const auto Class = MythicWeaponDamage::GetCalculationEffectClass();
        if (!Class) return false;
        LiveContexts.SetNum(Count);
        Effect = Class.GetDefaultObject();
        const FString Path = Class->GetPathName();
        for (int32 I = 0; I < Count; ++I) {
            auto *ASC = Group.Fixture.Combatant();
            Group.Components.Add(ASC);
            for (int32 Slot = 0; Slot < Types.Num(); ++Slot) {
                const float Raw = SoftCap * ((I + Slot) % Types.Num()) / (Types.Num() - 1) * 2.f;
                ASC->SetNumericAttributeBase(Attributes[Slot], Raw);
                Values.Add({Raw, Raw});
            }
            if (!Applied.AddDefaulted_GetRef().Prepare(*ASC, Class)
                || !DirectSpecs.AddDefaulted_GetRef().Prepare(*ASC, Class)) return false;
            Keys.Add({FGuid::NewDeterministicGuid(Path, I + 1), 0});
        }
        Test.AddInfo(FString::Printf(TEXT("IntentStudy recipients=%d held=%d slots=%d plan_bytes=%llu rows_bytes=%llu workspace_bytes=%llu"),
            Count, Held, Types.Num(), Plan.GetAllocatedSize(), Values.GetAllocatedSize() + Results.GetAllocatedSize()
            + Keys.GetAllocatedSize(), Arguments.GetAllocatedSize()));
        return true;
    }

    void Prepare(int32 Pass) {
        for (int32 I = 0; I < Keys.Num(); ++I) {
            Keys[I].HitIndex = Pass;
            const int32 Forced = (int64(I) + Pass) % (Types.Num() + 1);
            const bool bEnable = (I / (Types.Num() + 1) % 2) != (Pass % 2);
            for (auto *Context : {Applied[I].Context, DirectSpecs[I].Context, &LiveContexts[I]}) {
                Context->SourceRolls = Keys[I];
                Context->IntentOverrides.Reset();
                if (Types.IsValidIndex(Forced)) Context->SetIntent(Types[Forced], bEnable);
            }
            for (int32 Slot = 0; Slot < Types.Num(); ++Slot) {
                auto &Intent = Results[I * Types.Num() + Slot];
                Intent.bOverridden = Forced == Slot;
                if (Intent.bOverridden) Intent.bEnabled = bEnable;
            }
        }
    }

    bool Resolve(int32 I) {
        const int32 Start = I * Types.Num();
        const TAttributeRow<FMythicEntityId> Row{Group.Subjects[I].Id, MakeArrayView(Values).Slice(Start, Types.Num())};
        TAttributeSnapshot<FMythicEntityId> Snapshot;
        return Plan.Capture(EParticipant::Source, Row, {}, Snapshot)
            && Plan.Resolve(Snapshot, {}, [&](FMythicEntityId) { return Row; }, Arguments)
            && UMythicDamageCalculation::ResolveCapturedIntents(Keys[I], Procs, Arguments, SoftCap,
                MakeArrayView(Results).Slice(Start, Types.Num()));
    }

    bool Compare(FAutomationTestBase &Test, int32 I, int32 Pass) {
        const auto &Context = *Applied[I].Context;
        const auto &DirectContext = *DirectSpecs[I].Context;
        const auto &LiveContext = LiveContexts[I];
        if (!Group.Matches(I) || Context.SourceRolls != Keys[I]
            || DirectContext.SourceRolls != Keys[I] || LiveContext.SourceRolls != Keys[I]) return false;
        const FHitRolls Stream(Keys[I]);
        for (int32 Slot = 0; Slot < Types.Num(); ++Slot) {
            const int32 Index = I * Types.Num() + Slot;
            const auto Intent = Results[Index];
            const float Sample = Slot ? Stream.Branch(Procs[Slot - 1].RollId).Roll(ERollLane::StatusProc)
                : Stream.Roll(ERollLane::CriticalHit);
            const bool bForced = (int64(I) + Pass) % (Types.Num() + 1) == Slot;
            const bool bExpected = bForced ? (I / (Types.Num() + 1) % 2) != (Pass % 2)
                : RollSucceeds(DiminishProbability(Values[Index].Current, SoftCap), Sample);
            const bool bNative = Context.HasIntent(Types[Slot]);
            const bool bDirect = DirectContext.HasIntent(Types[Slot]);
            const bool bLive = LiveContext.HasIntent(Types[Slot]);
            const bool bMatches = bNative == bExpected && bLive == bExpected && bDirect == bExpected;
            if (!bMatches || Intent.bOverridden != bForced || Intent.bEnabled != bExpected) {
                Test.AddError(FString::Printf(TEXT("Source %d hit %d %s expected %d GAS %d direct %d live %d compiled %d"),
                    I, Pass, *Types[Slot].ToString(), bExpected, bNative, bDirect, bLive, Intent.bEnabled));
                return false;
            }
            if (bForced) ++Overrides;
            else {
                ++Rolls;
                if (bExpected) ++Hits;
            }
        }
        return true;
    }

    bool Run(FAutomationTestBase &Test, int32 Repeats) {
        const int32 Count = Group.Subjects.Num();
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            Prepare(Pass);
            double Ms[PathCount];
            for (int32 Run = 0; Run < PathCount; ++Run) {
                const int32 Path = (Pass % PathCount + Run) % PathCount;
                const double Start = FPlatformTime::Seconds();
                for (int32 I = 0; I < Count; ++I) {
                    switch (Path) {
                        case Apply:
                            if (!Group.Components[I]->ApplyGameplayEffectSpecToSelf(*Applied[I].Spec.Data).WasSuccessfullyApplied()) return false;
                            break;
                        case Direct:
                            if (!UMythicDamageCalculation::TryResolveSource(*Group.Components[I], DirectSpecs[I].Spec)) return false;
                            break;
                        case Live:
                            if (!UMythicDamageCalculation::ResolveLiveSource(*Group.Components[I], LiveContexts[I], {}, Effect)) return false;
                            break;
                        case Batch:
                            if (!Resolve(Pass % 2 ? Count - 1 - I : I)) return false;
                            break;
                    }
                }
                Ms[Path] = (FPlatformTime::Seconds() - Start) * 1000.;
            }
            for (int32 I = 0; I < Count; ++I) {
                if (!Compare(Test, I, Pass)) return false;
            }
            Test.AddInfo(FString::Printf(TEXT("IntentStudy pass=%d visits=%d gas_ms=%.5f direct_ms=%.5f live_ms=%.5f batch_ms=%.5f"),
                Pass, Results.Num(), Ms[Apply], Ms[Direct], Ms[Live], Ms[Batch]));
        }
        Test.AddInfo(FString::Printf(TEXT("IntentStudy checks=%lld rolls=%lld hits=%lld overrides=%lld"),
            Rolls + Overrides, Rolls, Hits, Overrides));
        return Test.TestEqual(TEXT("Every roll accounted for"), Rolls + Overrides, int64(Results.Num()) * Repeats);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIntentStudy, "Mythic.GAS.MassExperiment.Intents",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIntentStudy::RunTest(const FString &) {
    MythicIntentStudy::FTrial Trial;
    const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Trial.Group.Fixture.World->GetNetMode());
    int32 Count = Slots + 1, Available = 0, Repeats = 2;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    if (Count < 1 || Count > MAX_int32 - Slots || Available < 0 || Available > Slots || Repeats < 1) return false;
    return TestTrue(TEXT("Load the authored source calculation"), Trial.Initialize(*this, Count, Slots - Available))
        && TestTrue(TEXT("Resolve the same intents from Mass attributes"), Trial.Run(*this, Repeats));
}

#endif
