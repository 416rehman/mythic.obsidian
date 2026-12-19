#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Async/ParallelFor.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "MassAbilities/Captures.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "ProfilingDebugging/TagTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/MassAbilityEventStudy.h"

namespace MythicIntentStudy {
using namespace UE::MassAbilities;
using namespace MythicCombat;

const FTransformFragment *FindPose(const MythicEffectStudy::FMassSubjects &Group, const MythicEffectStudy::FSubject &Subject) {
    const auto View = FMassEntityView::TryMakeView(*Group.Manager, Subject.Entity);
    if (!View.IsValid()) return nullptr;
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity || Identity->GetEntityId() != Subject.Id) return nullptr;
    return View.GetFragmentDataPtr<FTransformFragment>();
}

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
    TArray<FGameplayAttribute> Attributes;
    TArray<FGameplayTag> Types;
    TArray<FModifierValue> Values;
    TArray<FMythicHitIntent> Results;
    TArray<FHitRollKey> Keys;
    FCapturePlan Plan;
    TArray<float> Arguments;
    int64 Rolls = 0;
    int64 Hits = 0;
    int64 Overrides = 0;

    bool Load(FAutomationTestBase &Test, int32 &Repeats, int32 Extra = 0) {
        const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
        int32 Count = Slots + 1, Available = 0;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
        if (Count < 1 || Count > MAX_int32 - Slots - Extra || Available < 0 || Available > Slots || Repeats < 1) return false;
        return Initialize(Test, Count + Extra, Slots - Available);
    }

    bool Initialize(FAutomationTestBase &Test, int32 Count, int32 Held) {
        if (!Group.Create(Count, Held) || !Group.CheckRecipients(Test)) return false;
        const auto *Registry = Group.Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
        if (!Registry) return false;
        Procs = Registry->GetOnHit();
        if (Procs.IsEmpty() || Count > MAX_int32 / (Procs.Num() + 1)) return false;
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

    bool ReadSource(int32 Source) {
        const int32 Start = Source * Types.Num();
        const TAttributeRow<FMythicEntityId> Row{Group.Subjects[Source].Id, MakeArrayView(Values).Slice(Start, Types.Num())};
        TAttributeSnapshot<FMythicEntityId> Snapshot;
        return Plan.Capture(EParticipant::Source, Row, {}, Snapshot)
            && Plan.Resolve(Snapshot, {}, [&](FMythicEntityId) { return Row; }, Arguments);
    }

    bool Resolve(int32 Source, int32 I) {
        return ReadSource(Source) && UMythicDamageCalculation::ResolveCapturedIntents(Keys[I], Procs, Arguments, SoftCap,
                MakeArrayView(Results).Slice(I * Types.Num(), Types.Num()));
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

    bool CheckMissingStats(FAutomationTestBase &Test) {
        auto *Source = Group.Fixture.Combatant();
        Source->RemoveAllSpawnedAttributes();
        FMythicGameplayEffectContext Context;
        Context.SourceRolls = Keys[0];
        for (const auto Type : Types) Context.SetCalculatedIntent(Type, true);
        if (!UMythicDamageCalculation::ResolveLiveSource(*Source, Context, {}, Effect)
            || !Test.TestTrue(TEXT("No attribute sets means no rolled successes"), Context.HitIntents.IsEmpty())) return false;
        Context.SetIntent(Types[0], true);
        Context.SetIntent(Types[1], false);
        return UMythicDamageCalculation::ResolveLiveSource(*Source, Context, {}, Effect)
            && Test.TestEqual(TEXT("A guarantee still applies"), Context.HitIntents.Num(), 1)
            && Test.TestTrue(TEXT("Only the guaranteed result remains"), Context.HasIntent(Types[0]))
            && Test.TestTrue(TEXT("Prevention is still explicit"), Context.IntentOverrides.HasTagExact(Types[1]));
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
                        case Batch: {
                            const int32 Index = Pass % 2 ? Count - 1 - I : I;
                            if (!Resolve(Index, Index)) return false;
                            break;
                        }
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

struct FSweep : FTrial {
    enum ESweep { GearOnly, Native, Compiled, Shared, Parallel, ActionGAS, NumPaths };

    struct FRange {
        FMythicImpactRules Contact;
        bool bComplete = false;
    };

    const FGuid BladeId{1, 0, 0, 0};
    const FGuid RuneId{2, 0, 0, 0};
    const FGuid WardId{3, 0, 0, 0};
    const float Range = UMythicDecisionSettings::Get().SupportSpacing;
    TUniquePtr<FAbilityLoadout> Kit;
    FMassAbilityWorkspace Work;
    FMassAbilityContext Event;
    TArray<FRange> Ranges;
    TArray<FMythicHitIntent> SharedResults;
    TArray<FMythicHitIntent> ParallelResults;
    TArray<FMythicHitIntent> ActionResults;
    int64 Rear = 0;
    int64 Blocked = 0;
    int64 Protected = 0;
    int64 Checks = 0;

    bool Equip(FAutomationTestBase &Test) {
        auto *Blade = NewObject<UMassAbilitySet>();
        auto &Critical = Blade->Outcomes.AddDefaulted_GetRef();
        Critical.Outcome = Types[0];
        Critical.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_SKILL);
        Critical.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
        auto *Rune = NewObject<UMassAbilitySet>();
        auto &Proc = Rune->Outcomes.AddDefaulted_GetRef();
        Proc.Outcome = Types[1];
        Proc.Action = Critical.Action;
        Proc.Tests.Add({GAS_MEASURE_IMPACT_DISTANCE, EMassMeasureComparison::Above, {}, Range});
        auto *Ward = NewObject<UMassAbilitySet>();
        auto &Shield = Ward->Outcomes.AddDefaulted_GetRef();
        Shield.Owner = EMassOutcomeSide::Target;
        Shield.Decision = EMassOutcomeDecision::Prevent;
        Shield.Outcome = Types[0];
        auto *Protection = NewObject<UMassAbilityEffect>();
        auto &Spell = Protection->Effect;
        Spell.Lifetime = EMassEffectLifetime::Infinite;
        Spell.ApplicationTag = Types[1];
        Spell.Outcomes.Add(Shield);
        Spell.Outcomes.Last().Outcome = Types[1];
        Ward->Applications.Add(Protection);

        const FAbilitySetSource Slots[]{{BladeId, Blade}, {RuneId, Rune}, {WardId, Ward}};
        FText Error;
        Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), Slots, Error);
        if (!Kit) {
            Test.AddError(Error.ToString());
            return false;
        }
        Event.Action.AddTag(GAS_HIT_SKILL);
        const int32 Total = Keys.Num();
        auto &Effects = Kit->Effects;
        const int32 Definition = Effects.ApplicationDefinition(Spell.ApplicationTag);
        Kit->Reserve(Total, 0);
        Effects.Reserve(Total, Total);
        for (int32 I = 0; I < Total; ++I) {
            // Population sites can share a heading. Exercise the full circle independently of the attacker's position.
            auto &Pose = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[I].Entity).GetMutableTransform();
            Pose.SetRotation(FQuat(FVector::UpVector, UE_DOUBLE_TWO_PI * I / Total));
            const auto Owner = Participant(Group, I);
            if (I % 3 == 0 && !Kit->Give(Owner, WardId, {}, Work).IsValid()) return false;
            if (I % 4 == 1) {
                const auto Caster = Participant(Group, (I - 1) / 3 * 3);
                if (Effects.Apply({Definition, Caster, Owner, uint64(I)}, {}) != EEffectResult::Applied) return false;
            }
        }
        FAbilityStep Step;
        while (true) {
            const auto Next = Step.Next(FTimespan::Zero(), Kit->Actions, Effects);
            if (Next == EAbilityStep::Done) return true;
            FGameplayTag Signal;
            if (Next != EAbilityStep::Effect || !Effects.Resolve(Step.Effect, {}, {}, [](int32, float &) { return true; }, Signal)
                || Signal.IsValid()) return false;
        }
    }

    const FTransform &Frame(int32 Index) const {
        return Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[Index].Entity).GetTransform();
    }

    bool ReadAction(int32 From) {
        const auto &ASC = *Group.Components[From];
        if (!UMythicDamageCalculation::CanResolveSourceDirectly(ASC, Effect)) return false;
        FMythicAbilityActionSource Snapshot;
        GetDefault<UMythicDamageCalculation>()->CaptureActionAttributes(&ASC, Snapshot);
        // ResolveLiveSource evaluates this self-applied calculation against the source's own tags on both sides.
        const auto &Tags = ASC.GetOwnedGameplayTags();
        for (int32 Slot = 0; Slot < Attributes.Num(); ++Slot) {
            if (!Snapshot.EvaluateStat(Attributes[Slot], Tags, &Tags, Arguments[Slot])) return false;
        }
        return true;
    }

    TArray<FMythicHitIntent> &OutputFor(ESweep Path) {
        if (Path == Shared) return SharedResults;
        if (Path == Parallel) return ParallelResults;
        if (Path == ActionGAS) return ActionResults;
        return Results;
    }

    bool Sweep(int32 From, ESweep Path, bool bReverse) {
#if UE_MEMORY_TAGS_TRACE_ENABLED
        static const FName MemoryTags[]{
            TEXT("MythicSweepRules"), TEXT("MythicSweepGAS"), TEXT("MythicSweepMass"), TEXT("MythicSweepShared"),
            TEXT("MythicSweepWorkers"), TEXT("MythicSweepActionGAS")
        };
        static_assert(UE_ARRAY_COUNT(MemoryTags) == NumPaths);
        static const FName Schedule(TEXT("MythicSweepSchedule"));
        UE_MEMSCOPE(Path == Parallel ? Schedule : MemoryTags[Path]);
#endif
        const auto Source = Participant(Group, From);
        const auto *Attacker = FindPose(Group, Group.Subjects[From]);
        if (!Attacker) return false;
        const auto Origin = Attacker->GetTransform().GetLocation();
        const int32 Count = Keys.Num() - 1;
        const int32 Parts = Path == Parallel ? Ranges.Num() : 1;
        if ((Path == Shared || Path == Parallel) && !ReadSource(From)) return false;
        if (Path == ActionGAS && !ReadAction(From)) return false;
        auto &Output = OutputFor(Path);

        // All contacts see one instant. Damage and callbacks wait until every decision is ready.
        const auto Process = [&](int32 Part) {
            // Task threads need the same attribution as the thread that launched them.
            UE_MEMSCOPE(MemoryTags[Path]);
            auto &RangeWork = Ranges[Part];
            auto &Contact = RangeWork.Contact;
            RangeWork.bComplete = false;
            const int32 End = int32(int64(Part + 1) * Count / Parts);
            for (int32 Row = int32(int64(Part) * Count / Parts); Row < End; ++Row) {
                const int32 Position = bReverse ? Count - Row - 1 : Row;
                const int32 I = Position < From ? Position : Position + 1;
                const auto *Defender = FindPose(Group, Group.Subjects[I]);
                if (!Defender || !Contact.Evaluate(*Kit, Source, Participant(Group, I), Event, Origin, Defender->GetTransform())) return;
                if (Path == Native) {
                    auto &Context = LiveContexts[I];
                    Context.SourceRolls = Keys[I];
                    Context.IntentOverrides.Reset();
                    for (const auto &[Type, Choice] : Contact.Decisions.All()) Context.SetIntent(Type, Choice.Guaranteed());
                    if (!UMythicDamageCalculation::ResolveLiveSource(*Group.Components[From], Context, {}, Effect)) return;
                } else if (Path != GearOnly) {
                    auto Out = MakeArrayView(Output).Slice(I * Types.Num(), Types.Num());
                    for (int32 J = 0; J < Types.Num(); ++J) Out[J] = Contact.Intent(Types[J]);
                    if (Path == Compiled) {
                        if (!Resolve(From, I)) return;
                    } else if (!UMythicDamageCalculation::ResolveCapturedIntents(Keys[I], Procs, Arguments, SoftCap, Out)) {
                        return;
                    }
                }
            }
            RangeWork.bComplete = true;
        };
        if (Parts == 1) Process(0);
        else {
            const auto Processing = Group.Manager->NewProcessingScope();
            ParallelFor(TEXT("MythicImpactRecipients"), Parts, 1, Process);
        }
        for (int32 I = 0; I < Parts; ++I) if (!Ranges[I].bComplete) return false;
        return true;
    }

    bool Check(FAutomationTestBase &Test, int32 From, bool bEquipped) {
        for (int32 I = 0; I < Keys.Num(); ++I) {
            if (I == From) continue;
            const auto Delta = Frame(From).GetLocation() - Frame(I).GetLocation();
            const bool bBehind = Delta.Dot(Frame(I).GetRotation().GetForwardVector()) < 0.;
            const bool bFar = float(Delta.Length()) > Range;
            const bool bWard = I % 3 == 0;
            const bool bProtected = I % 4 == 1;
            if (bProtected) ++Protected;
            if (bEquipped && bBehind) {
                if (bWard) ++Blocked;
                else ++Rear;
            }
            const auto &Context = LiveContexts[I];
            const FHitRolls RollsForHit(Keys[I]);
            for (int32 J = 0; J < Types.Num(); ++J) {
                const bool bPrevent = (J == 0 && bWard) || (J == 1 && bProtected);
                const bool bGuarantee = (J == 0 && bEquipped && bBehind) || (J == 1 && bFar);
                const bool bOverride = bGuarantee || bPrevent;
                const float Sample = J ? RollsForHit.Branch(Procs[J - 1].RollId).Roll(ERollLane::StatusProc)
                    : RollsForHit.Roll(ERollLane::CriticalHit);
                const float Chance = DiminishProbability(Values[From * Types.Num() + J].Current, SoftCap);
                const bool bExpected = !bPrevent && (bGuarantee || RollSucceeds(Chance, Sample));
                const int32 Index = I * Types.Num() + J;
                const auto &Intent = Results[Index];
                const auto &Cached = SharedResults[Index];
                const auto &Split = ParallelResults[Index];
                const auto &Action = ActionResults[Index];
                if (Intent.bOverridden != bOverride || Intent.bEnabled != bExpected
                    || Cached.bOverridden != bOverride || Cached.bEnabled != bExpected
                    || Split.bOverridden != bOverride || Split.bEnabled != bExpected
                    || Action.bOverridden != bOverride || Action.bEnabled != bExpected
                    || Context.IntentOverrides.HasTagExact(Types[J]) != bOverride || Context.HasIntent(Types[J]) != bExpected) {
                    Test.AddError(FString::Printf(TEXT("Sweep %d to %d, %s expected %d with override %d, GAS %d Mass %d shared %d parallel %d action %d"),
                        From, I, *Types[J].ToString(), bExpected, bOverride, Context.HasIntent(Types[J]), Intent.bEnabled,
                        Cached.bEnabled, Split.bEnabled, Action.bEnabled));
                    return false;
                }
                ++Checks;
            }
        }
        return true;
    }

    bool RunSweeps(FAutomationTestBase &Test, int32 Repeats) {
        using MythicAbilityStudy::FTimings;
        const int32 Count = Keys.Num() - 1;
        const int32 Held = Group.Living->NumActiveHusks();
        int32 Parts = 4;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyPartitions="), Parts);
        if (Parts < 1) return false;
        Ranges.SetNum(FMath::Min(Parts, Count));
        for (auto &Part : Ranges) Part.Contact.Decisions.Reserve(Types.Num());
        SharedResults.SetNum(Results.Num());
        ParallelResults.SetNum(Results.Num());
        ActionResults.SetNum(Results.Num());
        FTimings Times[NumPaths];
        const auto Path = Effect->GetPathName();
        SIZE_T Bytes = 0;
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            if (Pass == 1) {
                TRACE_BOOKMARK(TEXT("MythicSweepStart"));
            }
            const int32 From = int32((int64(Pass) + Count / 2) % Keys.Num());
            const auto Source = Participant(Group, From);
            const bool bEquipped = Pass % 3 != 1;
            const auto Rune = Kit->Give(Source, RuneId, {}, Work);
            const auto Blade = bEquipped ? Kit->Give(Source, BladeId, {}, Work) : FGrantHandle{};
            if (!Rune.IsValid() || bEquipped != Blade.IsValid()) return false;
            const auto Incident = FGuid::NewDeterministicGuid(Path, Pass + 1);
            for (int32 I = 0; I < Keys.Num(); ++I) Keys[I] = {Incident, uint32(I)};
            for (int32 Offset = 0; Offset < NumPaths; ++Offset) {
                const auto Index = ESweep((Pass % NumPaths + Offset) % NumPaths);
                const bool bReverse = (Pass % 2 == 0) == (Index == Compiled || Index == Parallel);
                if (!Times[Index].Sample([&] { return Sweep(From, Index, bReverse); })) return false;
                if (Index == ActionGAS) {
                    for (int32 Slot = 0; Slot < Arguments.Num(); ++Slot) {
                        if (Arguments[Slot] != Values[From * Types.Num() + Slot].Current) return false;
                    }
                }
            }
            if (!Check(Test, From, bEquipped) || !Kit->Revoke(Rune, Source, {}, Work)
                || (bEquipped && !Kit->Revoke(Blade, Source, {}, Work))) return false;
            const auto Current = Kit->GetBindingSize() + Kit->Effects.GetWorkingSize();
            if (Pass && Bytes != Current) return false;
            Bytes = Current;
        }
        if (Repeats > 1) {
            TRACE_BOOKMARK(TEXT("MythicSweepEnd"));
        }
        Times[GearOnly].Report(Test, TEXT("SweepRules"), Count);
        Times[Native].Report(Test, TEXT("SweepLiveGAS"), Count);
        Times[ActionGAS].Report(Test, TEXT("SweepActionGAS"), Count);
        Times[Compiled].Report(Test, TEXT("SweepMass"), Count);
        Times[Shared].Report(Test, TEXT("SweepShared"), Count);
        Times[Parallel].Report(Test, TEXT("SweepParallel"), Count);
        SIZE_T Scratch = Ranges.GetAllocatedSize();
        for (const auto &Part : Ranges) {
            Scratch += Part.Contact.Measurements.GetAllocatedSize() + Part.Contact.Decisions.All().GetAllocatedSize();
        }
        Test.AddInfo(FString::Printf(TEXT("SweepStudy contacts=%lld outcomes=%d checks=%lld rear=%lld blocked=%lld protected=%lld held=%d bytes=%llu parts=%d scratch=%llu output=%llu"),
            int64(Count) * Repeats, Types.Num(), Checks, Rear, Blocked, Protected, Held, Bytes, Ranges.Num(),
            uint64(Scratch), uint64(ParallelResults.GetAllocatedSize())));
        return Test.TestEqual(TEXT("All recipients and outcomes checked"), Checks, int64(Count) * Repeats * Types.Num())
            && Test.TestEqual(TEXT("Pool occupancy stayed fixed"), Group.Living->NumActiveHusks(), Held);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIntentStudy, "Mythic.GAS.MassExperiment.Intents",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIntentStudy::RunTest(const FString &) {
    MythicIntentStudy::FTrial Trial;
    int32 Repeats = 2;
    return TestTrue(TEXT("Load the authored source calculation"), Trial.Load(*this, Repeats))
        && TestTrue(TEXT("Resolve the same intents from Mass attributes"), Trial.Run(*this, Repeats))
        && Trial.CheckMissingStats(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEventBatch, "Mythic.GAS.MassExperiment.EventBatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEventBatch::RunTest(const FString &) {
    using namespace MythicEffectStudy;
    using MythicIntentStudy::FindPose;
    using UE::MassAbilities::Tests::FEventSample;
    int32 Count = 64;
    FParse::Value(FCommandLine::Get(), TEXT("AbilityEventCount="), Count);
    FCohort Group;
    const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
    if (Count < 1 || Count >= MAX_int32 - Held || !Group.Create(Count + 1, Held) || !Group.CheckRecipients(*this)) return false;
    const auto &From = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[Count].Entity).GetTransform();
    const FVector Origin = From.GetLocation();
    TArray<FEventSample> Inputs;
    Inputs.Reserve(Count);
    for (int32 I = 0; I < Count; ++I) {
        auto &Pose = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[I].Entity).GetMutableTransform();
        const FVector Delta = Pose.GetLocation() - Origin;
        Pose.SetRotation((I % 2 ? -Delta : Delta).ToOrientationQuat());
        Inputs.Add({Participant(Group, I), I % 2 ? 1.f : -1.f});
    }
    if (!TestNotNull(TEXT("The target supplies its own pose"), FindPose(Group, Group.Subjects[0]))) return false;
    auto Stale = Group.Subjects[0];
    Stale.Id = Group.Subjects[Count].Id;
    if (!TestNull(TEXT("A valid handle cannot lend its pose to another identity"), FindPose(Group, Stale))) return false;
    Stale = Group.Subjects[0];
    Stale.Entity.SerialNumber ^= 1;
    if (!TestNull(TEXT("A stale generation cannot supply facing"), FindPose(Group, Stale))) return false;

    const auto Read = [&](int32 I, FEventSample &Out) {
        const auto *Pose = FindPose(Group, Group.Subjects[I]);
        if (!Pose) return false;
        const auto &Frame = Pose->GetTransform();
        const auto Travel = (Frame.GetLocation() - Origin).GetSafeNormal();
        Out = {Participant(Group, I), MythicCombat::IncomingFacing(Travel, Frame.GetRotation().GetForwardVector())};
        return !Travel.IsZero();
    };
    const auto Processing = Group.Manager->NewProcessingScope();
    return TestTrue(TEXT("Prepared values and live Mass lookups agree"),
            UE::MassAbilities::Tests::MeasureEvents(*this, Participant(Group, Count), Inputs, Read))
        && TestEqual(TEXT("No new component needed"), Group.Living->NumActiveHusks(), Held);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOutcomeSweep, "Mythic.GAS.MassExperiment.OutcomeSweep",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOutcomeSweep::RunTest(const FString &) {
    MythicIntentStudy::FSweep Trial;
    int32 Repeats = 3;
    return TestTrue(TEXT("Identify the attacker and every recipient"), Trial.Load(*this, Repeats, 1))
        && TestTrue(TEXT("Equip the crowd and apply protection"), Trial.Equip(*this))
        && TestTrue(TEXT("Decide each contact in both orders"), Trial.RunSweeps(*this, Repeats));
}

#endif
