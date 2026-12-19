#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/NpcAffixes/MythicNpcAffixGranter.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "Algo/Reverse.h"
#include "Async/ParallelFor.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "MassAbilityLoadout.h"
#include "MassAbilitySet.h"
#include "Stats/MythicStatRegistry.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"

namespace MythicAffixStudy {
using namespace UE::MassAbilities;
using namespace MythicEffectStudy;

struct FOwner {
    FParticipant Subject;
    TArray<FModifierValue> Values;
    TArray<FModifierInput> Inputs;

    FMassAbilityRows Rows() { return {Values, Inputs}; }
};

struct FCopy {
    FMythicNpcAffixGrantHandles Native;
    FGrantHandle Player, Resident;
};

struct FSource {
    const FMythicNpcAffixDef* Definition;
    FGuid Key;
};

struct FPartition {
    TUniquePtr<FAbilityLoadout> Layout;
    FMassAbilityWorkspace Work;
    int64 Evaluated = 0;
    bool bComplete = false;
};

struct FProjection {
    TArray<FPartition> Parts;
    TArray<FModifierValue> Values;
    TArray<FModifierInput> Inputs;
    TArray<FGrantHandle> Handles;
    int64 Evaluated = 0;
    SIZE_T Reserved = 0;

    int32 Start(int32 Part, int32 Count) const { return int32(int64(Part) * Count / Parts.Num()); }

    FMassAbilityRows Rows(int32 Index) {
        const auto& Program = Parts[0].Layout->Program;
        return {MakeArrayView(Values).Slice(Index * Program.NumValues(), Program.NumValues()),
                MakeArrayView(Inputs).Slice(Index * Program.NumInputs(), Program.NumInputs())};
    }

    SIZE_T WorkingSize() const {
        SIZE_T Bytes = Values.GetAllocatedSize() + Inputs.GetAllocatedSize() + Handles.GetAllocatedSize()
            + Parts.GetAllocatedSize() + Parts.Num() * sizeof(FAbilityLoadout);
        for (const auto& Part : Parts) Bytes += Part.Layout->GetBindingSize() + Part.Work.GetAllocatedSize();
        return Bytes;
    }

    void Prepare(int32 Count, const FOwner& Initial) {
        Handles.SetNum(Count * 2);
        Values.Reserve(Count * Initial.Values.Num());
        Inputs.Reserve(Count * Initial.Inputs.Num());
        for (int32 I = 0; I < Count; ++I) {
            Values.Append(Initial.Values);
            Inputs.Append(Initial.Inputs);
        }
        for (int32 I = 0; I < Parts.Num(); ++I) {
            Parts[I].Layout->Reserve(2 * (Start(I + 1, Count) - Start(I, Count)), 0);
            Parts[I].Work.Reserve(Initial.Values.Num(), Initial.Inputs.Num());
        }
    }
};

struct FTrial {
    FAutomationTestBase& Test;
    const UMythicNpcAffixPool& Pool;
    UMythicAbilitySystemComponent& Reference;
    TArray<FSource> Sources;
    TArray<FIntPoint> Pairs;
    TArray<FGameplayAttribute> Attributes;
    TUniquePtr<FAbilityLoadout> Layout;
    FMassAbilityWorkspace Work;
    FOwner Player, Resident;
    int32 Comparisons = 0;
    int32 PeakUpdates = 0;

    bool Compile(const FMythicStatRegistry& Registry, FParticipant Npc, TArray<FPartition>& Workers) {
        auto* Profile = NewObject<UMassAbilityProfile>();
        TArray<FAbilitySetSource> Slots;
        FText Error;
        int32 Inputs = 0;
        int32 Empty = 0;
        const auto& Definitions = UMythicNpcAffixPool::Resolve(&Pool);
        for (const auto& Def : Definitions) {
            if (Def.GrantedAbility || !Def.AffixTag.IsValid()) return false;
            if (!Def.GrantedGE) {
                ++Empty;
                continue;
            }
            const auto& Effect = *Def.GrantedGE.GetDefaultObject();
            FMythicPassiveProjection Bonuses;
            // GAS uses the first qualifying override. Keep its precedence even if the two grants arrive in reverse order.
            if (!Bonuses.Translate(Effect, Registry, 1.f, Definitions.Num() - Sources.Num(), Error)) {
                Test.AddError(FString::Printf(TEXT("%s: %s"), *Def.AffixTag.ToString(), *Error.ToString()));
                return false;
            }
            if (Sources.IsEmpty()) {
                auto* Invalid = NewObject<UGameplayEffect>(GetTransientPackage(), Effect.GetClass());
                Invalid->Modifiers.Last().TargetTags.RequireTags.AddTag(Def.AffixTag);
                const auto Last = Bonuses.Modifiers.Last();
                if (!Test.TestTrue(TEXT("One unsupported modifier rejects the entire replacement"),
                        !Bonuses.Translate(*Invalid, Registry, 1.f, 0, Error) && !Error.IsEmpty()
                        && Bonuses.Modifiers.Num() == Effect.Modifiers.Num()
                        && Bonuses.Modifiers.Last().Priority == Last.Priority && Bonuses.Modifiers.Last().Parameter == Last.Parameter)) return false;
                if (!Test.TestFalse(TEXT("Passives need a positive level"), Bonuses.Translate(Effect, Registry, 0.f, 0, Error))) return false;
            }
            for (const auto& Parameter : Bonuses.Parameters) {
                if (Profile->Parameters.ContainsByPredicate([&](const auto& Row) { return Row.Key == Parameter.Key; })) continue;
                const auto* Stat = Registry.FindStat(Parameter.Key);
                if (!Stat || !Reference.HasAttributeSetForAttribute(Stat->Attribute)) {
                    Test.AddError(FString::Printf(TEXT("Missing source attribute for %s"), *Parameter.Key.ToString()));
                    return false;
                }
                Profile->Parameters.Add(Parameter);
                Attributes.Add(Stat->Attribute);
            }
            auto* Set = NewObject<UMassAbilitySet>();
            Set->Modifiers = NewObject<UMassAbilityRuleSet>(Set);
            Set->Modifiers->Modifiers = MoveTemp(Bonuses.Modifiers);
            Inputs += Set->Modifiers->Modifiers.Num();
            const FAbilitySetSource Slot{FGuid::NewDeterministicGuid(Def.AffixTag.ToString()), Set};
            Sources.Add({&Def, Slot.Id});
            Slots.Add(Slot);
        }
        Algo::Reverse(Slots);
        Layout = FAbilityLoadout::Compile(*Profile, Slots, Error);
        if (!Layout) {
            Test.AddError(Error.ToString());
            return false;
        }
        const double Begin = FPlatformTime::Seconds();
        for (auto& Worker : Workers) {
            Worker.Layout = FAbilityLoadout::Compile(*Profile, Slots, Error);
            if (!Worker.Layout) {
                Test.AddError(Error.ToString());
                return false;
            }
        }
        Test.AddInfo(FString::Printf(TEXT("AffixStudy partitions=%d compile_ms=%.6f"),
            Workers.Num(), (FPlatformTime::Seconds() - Begin) * 1000.));
        const auto& Program = Layout->Program;
        TMap<FGameplayTag, float> Bases;
        for (int32 I = 0; I < Attributes.Num(); ++I) {
            const auto Key = Profile->Parameters[I].Key;
            if (Program.FindValue(Key) != I) return false;
            Bases.Add(Key, Reference.GetNumericAttributeBase(Attributes[I]));
        }
        Player.Subject = {1, 1};
        Resident.Subject = Npc;
        for (auto* Owner : {&Player, &Resident}) {
            Owner->Values.SetNum(Program.NumValues());
            Owner->Inputs.SetNum(Program.NumInputs());
            if (!Layout->Initialize(Owner->Rows(), {}, Work, &Bases)) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("AffixStudy sources=%d empty=%d modifiers=%d stats=%d"),
            Slots.Num(), Empty, Inputs, Attributes.Num()));
        return Slots.Num() > 1 && Inputs == Program.NumInputs();
    }

    bool Check(const UMythicAbilitySystemComponent& ASC, TConstArrayView<FModifierValue> Values, int32 Subject,
               const TCHAR* Phase, int32 A, int32 B) {
        for (int32 I = 0; I < Attributes.Num(); ++I) {
            const float Base = ASC.GetNumericAttributeBase(Attributes[I]);
            const float Current = ASC.GetNumericAttribute(Attributes[I]);
            const auto& Value = Values[I];
            if (!FMath::IsNearlyEqual(Base, Value.Base) || !FMath::IsNearlyEqual(Current, Value.Current)) {
                Test.AddError(FString::Printf(TEXT("%s %d/%d subject %d %s GAS %g/%g projected %g/%g"),
                    Phase, A, B, Subject, *Attributes[I].GetName(), Base, Current, Value.Base, Value.Current));
                return false;
            }
        }
        return true;
    }

    bool Match(const TCHAR* Phase, int32 A, int32 B = INDEX_NONE) {
        for (const auto* Owner : {&Player, &Resident}) {
            if (!Check(Reference, Owner->Values, Owner->Subject.Number, Phase, A, B)) return false;
            Comparisons += Attributes.Num();
        }
        return true;
    }

    FGrantHandle Give(FOwner& Owner, int32 Index) {
        const auto Handle = Layout->Give(Owner.Subject, Sources[Index].Key, Owner.Rows(), Work);
        PeakUpdates = FMath::Max(PeakUpdates, Work.NumEvaluated());
        return Handle;
    }

    FMythicNpcAffixGrantHandles Grant(UMythicAbilitySystemComponent* ASC, int32 Index) const {
        const auto& Tag = Sources[Index].Definition->AffixTag;
        return FMythicNpcAffixGranter::Grant(ASC, MakeArrayView(&Tag, 1), &Pool);
    }

    bool Apply(int32 Index, FCopy& Out) {
        Out.Native = Grant(&Reference, Index);
        Out.Player = Give(Player, Index);
        return Out.Native.EffectHandles.Num() == 1 && Out.Player.IsValid();
    }

    bool Remove(FCopy& Copy) {
        FMythicNpcAffixGranter::Remove(&Reference, Copy.Native);
        return Layout->Revoke(Copy.Player, Player.Subject, Player.Rows(), Work)
            && Layout->Revoke(Copy.Resident, Resident.Subject, Resident.Rows(), Work);
    }

    bool Run() {
        int32 Excluded = 0;
        for (int32 A = 0; A < Sources.Num(); ++A) {
            FCopy Single;
            if (!Apply(A, Single)) return false;
            Single.Resident = Give(Resident, A);
            if (!Single.Resident.IsValid() || !Match(TEXT("Single"), A) || !Remove(Single) || !Match(TEXT("Reset"), A)) return false;
            for (int32 B = A + 1; B < Sources.Num(); ++B) {
                const FMythicNpcAffixDef Pair[]{*Sources[A].Definition, *Sources[B].Definition};
                FRandomStream Random(A);
                const auto Draw = FMythicNpcAffixSelector::Select(FMath::Max(Pair[0].MinTierInt, Pair[1].MinTierInt),
                    FMath::Max(Pair[0].MinDanger, Pair[1].MinDanger), Pair[0].BudgetCost + Pair[1].BudgetCost, Pair, Random);
                if (Draw.Num() < int32(UE_ARRAY_COUNT(Pair))) {
                    ++Excluded;
                    continue;
                }
                Pairs.Emplace(A, B);
                for (bool bFirst : {false, true}) {
                    FCopy Left, Right;
                    if (!Apply(A, Left) || !Apply(B, Right)) return false;
                    Right.Resident = Give(Resident, B);
                    Left.Resident = Give(Resident, A);
                    if (!Right.Resident.IsValid() || !Left.Resident.IsValid() || !Match(TEXT("Combined"), A, B)
                        || !Remove(bFirst ? Left : Right) || !Match(TEXT("Survivor"), A, B)
                        || !Remove(bFirst ? Right : Left) || !Match(TEXT("Neither"), A, B)) return false;
                }
            }
        }
        Test.AddInfo(FString::Printf(TEXT("AffixStudy pairs=%d excluded=%d checks=%d peak_recalculated=%d"),
            Pairs.Num(), Excluded, Comparisons, PeakUpdates));
        return !Pairs.IsEmpty();
    }
};

struct FBatch {
    struct FStep {
        int32 Slot[2];
        int32 RemoveFirst;

        int32 Changed(int32 Phase) const {
            if (Phase < 2) return Phase;
            return Phase == 2 ? RemoveFirst : 1 - RemoveFirst;
        }
    };

    FTrial& Trial;
    FCohort& Group;
    FAbilityCombatFixture Native;
    TArray<FStep> Steps;
    TArray<FMythicNpcAffixGrantHandles> Grants;
    FProjection Serial, Workers;
    int64 Comparisons = 0;

    bool Prepare() {
        const int32 Count = Group.Subjects.Num();
        const auto& Program = Trial.Layout->Program;
        if (Count > MAX_int32 / FMath::Max3(2, Program.NumInputs(), Program.NumValues())) return false;
        Serial.Parts.AddDefaulted_GetRef().Layout = MoveTemp(Trial.Layout);
        Serial.Prepare(Count, Trial.Player);
        Workers.Prepare(Count, Trial.Player);
        Steps.SetNum(Count);
        Grants.SetNum(Count * 2);
        Group.Components.Reserve(Count);
        for (int32 I = 0; I < Count; ++I) {
            auto* ASC = Native.Combatant();
            Group.Components.Add(ASC);
            for (int32 Stat = 0; Stat < Trial.Attributes.Num(); ++Stat) {
                const auto& Attribute = Trial.Attributes[Stat];
                if (!ASC->HasAttributeSetForAttribute(Attribute)) {
                    ASC->AddAttributeSetSubobject(NewObject<UAttributeSet>(ASC->GetOwnerActor(), Attribute.GetAttributeSetClass()));
                }
                ASC->SetNumericAttributeBase(Attribute, Trial.Player.Values[Stat].Base);
            }
            if (Group.Living->FindHusk(Group.Subjects[I].Entity)) return false;
        }
        return Compare(-1);
    }

    bool StepNative(int32 Phase) {
        for (int32 I = 0; I < Steps.Num(); ++I) {
            if (!Group.Matches(I)) return false;
            const auto& Step = Steps[I];
            const int32 Changed = Step.Changed(Phase);
            auto* ASC = Group.Components[I];
            if (Phase < 2) {
                auto& Grant = Grants[2 * I + Changed];
                Grant = Trial.Grant(ASC, Step.Slot[Changed]);
                if (Grant.EffectHandles.Num() != 1) return false;
            } else {
                FMythicNpcAffixGranter::Remove(ASC, Grants[2 * I + Changed]);
            }
        }
        return true;
    }

    bool StepMass(int32 Phase, FProjection& Method) {
        // The world is paused. Each worker owns its grants and a disjoint range of rows.
        const auto Processing = Group.Manager->NewProcessingScope();
        const auto Process = [&](int32 Index) {
            auto& Part = Method.Parts[Index];
            const int32 End = Method.Start(Index + 1, Steps.Num());
            Part.bComplete = false;
            Part.Evaluated = 0;
            for (int32 I = Method.Start(Index, Steps.Num()); I < End; ++I) {
                if (!Group.Matches(I)) return;
                const auto& Step = Steps[I];
                const int32 Changed = Step.Changed(Phase);
                const auto Owner = Participant(Group, I);
                auto& Handle = Method.Handles[2 * I + Changed];
                if (Phase < 2) {
                    Handle = Part.Layout->Give(Owner, Trial.Sources[Step.Slot[Changed]].Key, Method.Rows(I), Part.Work);
                    if (!Handle.IsValid()) return;
                } else if (!Part.Layout->Revoke(Handle, Owner, Method.Rows(I), Part.Work)) {
                    return;
                }
                Part.Evaluated += Part.Work.NumEvaluated();
            }
            Part.bComplete = true;
        };
        if (Method.Parts.Num() == 1) Process(0);
        else ParallelFor(TEXT("MythicAffixRecipients"), Method.Parts.Num(), 1, Process);
        for (const auto& Part : Method.Parts) {
            if (!Part.bComplete) return false;
            Method.Evaluated += Part.Evaluated;
        }
        return true;
    }

    bool Compare(int32 Phase) {
        if (Serial.Evaluated != Workers.Evaluated) return false;
        for (int32 I = 0; I < Steps.Num(); ++I) {
            const auto& ASC = *Group.Components[I];
            if (!Trial.Check(ASC, Serial.Rows(I).Values, I, TEXT("Serial"), Phase, Steps.Num())
                || !Trial.Check(ASC, Workers.Rows(I).Values, I, TEXT("Workers"), Phase, Steps.Num())) return false;
            Comparisons += 2 * Trial.Attributes.Num();
        }
        return true;
    }

    bool Measure(int32 Pass) {
        for (int32 I = 0; I < Steps.Num(); ++I) {
            const int64 Draw = int64(I) + Pass;
            const auto& Pair = Trial.Pairs[Draw % Trial.Pairs.Num()];
            Steps[I] = {{Pair.X, Pair.Y}, int32((Draw / Trial.Pairs.Num()) % 2)};
        }
        // Compare each intermediate result before it can be hidden by the next grant or removal.
        double Gas[4]{}, Mass[4]{}, Split[4]{};
        Serial.Evaluated = Workers.Evaluated = 0;
        for (int32 Phase = 0; Phase < int32(UE_ARRAY_COUNT(Mass)); ++Phase) {
            for (int32 Lane = 0; Lane < 3; ++Lane) {
                const int32 Mode = (Pass % 3 + Lane) % 3;
                const double Start = FPlatformTime::Seconds();
                const bool bOk = Mode == 0 ? StepMass(Phase, Serial)
                    : Mode == 1 ? StepMass(Phase, Workers) : StepNative(Phase);
                if (!bOk) return false;
                (Mode == 0 ? Mass : Mode == 1 ? Split : Gas)[Phase] = (FPlatformTime::Seconds() - Start) * 1000.;
            }
            if (!Compare(Phase)) return false;
        }
        for (auto* Method : {&Serial, &Workers}) {
            const SIZE_T Size = Method->WorkingSize();
            if (Pass && Size != Method->Reserved) return false;
            Method->Reserved = Size;
        }
        Trial.Test.AddInfo(FString::Printf(TEXT("AffixBatch pass=%d subjects=%d gas_a=%.6f gas_b=%.6f gas_first=%.6f gas_last=%.6f ")
            TEXT("mass_a=%.6f mass_b=%.6f mass_first=%.6f mass_last=%.6f split_a=%.6f split_b=%.6f split_first=%.6f split_last=%.6f ")
            TEXT("checks=%lld evaluated=%lld parts=%d row_bytes=%llu split_bytes=%llu"),
            Pass, Steps.Num(), Gas[0], Gas[1], Gas[2], Gas[3], Mass[0], Mass[1], Mass[2], Mass[3],
            Split[0], Split[1], Split[2], Split[3], Comparisons, Serial.Evaluated, Workers.Parts.Num(),
            uint64(Serial.Reserved), uint64(Workers.Reserved)));
        return true;
    }
};

bool Compare(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Stats) {
    auto* World = Group.Fixture.World;
    const auto* Pool = LoadObject<UMythicNpcAffixPool>(nullptr, AffixPool);
    if (!World || !Pool) return false;
    const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(World->GetNetMode());
    int32 Count = Slots + 1, Passes = 3, Partitions = 4;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Passes);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyPartitions="), Partitions);
    if (Count < 1 || Count > MAX_int32 - Slots || Passes < 1 || Partitions < 1 || !Group.Create(Count, Slots)) return false;
    auto* Player = World->SpawnActor<AMythicPlayerState>();
    if (!Player) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto* Reference = Player->GetMythicAbilitySystemComponent();
    FTrial Trial{Test, *Pool, *Reference};
    const int32 Actors = World->GetActorCount();
    FBatch Batch{Trial, Group};
    Batch.Workers.Parts.SetNum(FMath::Min(Partitions, Count));
    if (!Trial.Compile(Stats.GetStatRegistry(), Participant(Group, 0), Batch.Workers.Parts)
        || !Trial.Run() || !Batch.Prepare()) return false;
    for (int32 Pass = 0; Pass < Passes; ++Pass) {
        if (!Batch.Measure(Pass)) return false;
    }
    return Test.TestTrue(TEXT("Same resident generation"), Group.Matches(0))
        && Test.TestNull(TEXT("Affix composition needs no resident ASC"), Group.Living->FindHusk(Group.Subjects[0].Entity))
        && Test.TestEqual(TEXT("Unchanged number of actors"), World->GetActorCount(), Actors)
        && Test.TestEqual(TEXT("Other residents keep their leases"), Group.Living->NumActiveHusks(), Slots);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassAffixStudy, "Mythic.GAS.MassExperiment.PassiveAffixes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassAffixStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicAffixStudy::Compare));
    return true;
}

#endif
