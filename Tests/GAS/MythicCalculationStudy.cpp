#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Algo/BinarySearch.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicGE_PrimaryGrowth.h"
#include "GAS/Executions/MythicMMC_PrimaryFromLevel.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GAS/MythicStatContribution.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "MassAbilities/Captures.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"

namespace MythicCalculationStudy {
using namespace UE::MassAbilities;
using MythicEffectStudy::FCohort;

bool LevelAtXp(float &Level, TConstArrayView<float> Args, TConstArrayView<float> Thresholds) {
    Level = FMath::Max(1, Algo::UpperBound(Thresholds, Args[0]));
    return true;
}

bool Growth(float &Amount, TConstArrayView<float> Args, TConstArrayView<float> ByLevel) {
    const int32 Index = int32(Args[0]) - 1;
    if (!ByLevel.IsValidIndex(Index)) return false;
    Amount = ByLevel[Index];
    return true;
}

bool Contribution(float &Factor, TConstArrayView<float> Args, TConstArrayView<float> Params) {
    float Sum = 0.f;
    int32 I = 0;
    for (float Value : Args) {
        Sum += FMythicStatContributionRules::ResolveBonus(Value, Params[I], Params[I + 1], Params[I + 2]);
        I += 3;
    }
    Factor = UMythicMMC_StatContribution::MakeMultiplicativeFactor(Sum);
    return true;
}

struct FAttributes {
    const FGameplayAttribute Xp = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    const FGameplayAttribute Strength = UMythicAttributeSet_Defense::GetStrengthAttribute();
    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();
    const FGameplayAttribute Health = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const FGameplayAttribute Power = UMythicAttributeSet_Offense::GetPowerAttribute();
    const UProficiencyDefinition *Combat = UProficiencyDefinition::FindByProgressAttribute(Xp);
    const UGameplayEffect *GrowthEffect = GetDefault<UMythicGE_PrimaryGrowth>();
    const UGameplayEffect *DerivedEffect = nullptr;
    TArray<FGameplayAttribute> Keys;
    TArray<FModifierInput> Inputs;
    TArray<const UGameplayEffect *> Providers;
    FModifierPlan Plan;
    int32 LevelSlot = INDEX_NONE;
    int32 StrengthSlot = INDEX_NONE;
    int32 XpSlot = INDEX_NONE;

    bool Compile(FAutomationTestBase &Test) {
        const auto *Kind = MythicNpcSpawner::GetKinds().RoleKind;
        if (!Test.TestNotNull(TEXT("Shared role kind"), Kind)
            || !Test.TestNotNull(TEXT("Combat proficiency"), Combat) || Combat->MaxLevel <= 1) return false;
        for (const auto &Class : Kind->Body.Effects) {
            const auto *Effect = Class ? Class->GetDefaultObject<UGameplayEffect>() : nullptr;
            if (!Effect || !Effect->Modifiers.ContainsByPredicate([](const FGameplayModifierInfo &Mod) {
                const auto Calc = Mod.ModifierMagnitude.GetCustomMagnitudeCalculationClass();
                return Calc && Calc->IsChildOf(UMythicMMC_StatContribution::StaticClass());
            })) continue;
            if (DerivedEffect) return false;
            DerivedEffect = Effect;
        }
        if (!Test.TestNotNull(TEXT("Authored derivation effect"), DerivedEffect)) return false;
        TArray<FModifierCalculation> Calculations;
        TArray<FModifierRule> Rules;
        XpSlot = Keys.Add(Xp);
        LevelSlot = Keys.AddDefaulted();
        const auto LevelId = FGuid::NewDeterministicGuid(Combat->GetPathName());
        auto &Level = Calculations.AddDefaulted_GetRef();
        Level.Compute = LevelAtXp;
        Level.Reads.Add(XpSlot);
        for (int32 L = 1; L <= Combat->MaxLevel; ++L) {
            Level.Parameters.Add(UProficiencyDefinition::CalcCumulativeXPForLevel(L, Combat));
        }
        Rules.Add({LevelId, 0, LevelSlot, INDEX_NONE, 0, 0, EModifierOp::Override, 0});
        Providers.Add(nullptr);
        for (const auto *Effect : {GrowthEffect, DerivedEffect}) {
            const auto Source = FGuid::NewDeterministicGuid(Effect->GetPathName());
            for (int32 Index = 0; Index < Effect->Modifiers.Num(); ++Index) {
                const auto &Mod = Effect->Modifiers[Index];
                const auto Class = Mod.ModifierMagnitude.GetCustomMagnitudeCalculationClass();
                if (!Test.TestTrue(TEXT("Custom magnitude"), !!Class)) return false;
                const auto *Base = Class->GetDefaultObject();
                const int32 Slot = Keys.AddUnique(Mod.Attribute);
                auto &Calc = Calculations.AddDefaulted_GetRef();
                EModifierOp Op;
                if (const auto *Primary = Cast<UMythicMMC_PrimaryFromLevel>(Base)) {
                    if (Mod.ModifierOp != EGameplayModOp::Additive) return false;
                    Calc.Compute = Growth;
                    Calc.Reads.Add(LevelSlot);
                    for (int32 L = 1; L <= Combat->MaxLevel; ++L) Calc.Parameters.Add(Primary->GrowthAtLevel(L));
                    Op = EModifierOp::AddBase;
                } else if (const auto *Derived = Cast<UMythicMMC_StatContribution>(Base)) {
                    if (Mod.ModifierOp != EGameplayModOp::MultiplyAdditive || Derived->GetTargetAttribute() != Mod.Attribute) return false;
                    Calc.Compute = Contribution;
                    for (const auto &Row : GetDefault<UMythicCombatSettings>()->StatContributions.Contributions) {
                        if (Row.TargetAttribute != Mod.Attribute || !FMythicStatContributionRules::IsRowLive(Row)) continue;
                        Calc.Reads.Add(Keys.AddUnique(Row.SourceStat));
                        Calc.Parameters.Append({Row.PerPoint, Row.SoftCapBonus, Row.CeilingBonus});
                    }
                    if (!Test.TestFalse(TEXT("Live contribution rows"), Calc.Reads.IsEmpty())) return false;
                    Op = EModifierOp::MultiplyAdditive;
                } else {
                    Test.AddError(FString::Printf(TEXT("Untranslated calculation %s"), *Class->GetPathName()));
                    return false;
                }
                Rules.Add({Source, Index, Slot, INDEX_NONE, 0, 0, Op, Calculations.Num() - 1});
                Providers.Add(Effect);
            }
        }
        StrengthSlot = Keys.IndexOfByKey(Strength);
        Inputs.SetNum(Rules.Num());
        FString Error;
        if (!Plan.Compile(Keys.Num(), Rules, Error, nullptr, Calculations)) {
            Test.AddError(Error);
            return false;
        }
        return StrengthSlot != INDEX_NONE && Keys.Contains(Armor) && Keys.Contains(Health) && Keys.Contains(Power);
    }
};

struct FTrial {
    FAttributes Layout;
    FCohort Group;
    FModifierWorkspace Work;
    TArray<FModifierValue> Storage;
    TArray<FActiveGameplayEffectHandle> Growth;
    TArray<FActiveGameplayEffectHandle> Derived;
    int64 Checks = 0;

    TArrayView<FModifierValue> Values(int32 Index) {
        return MakeArrayView(Storage).Slice(Index * Layout.Keys.Num(), Layout.Keys.Num());
    }

    bool Check(FAutomationTestBase &Test, int32 Index) {
        if (!Group.Matches(Index)) return false;
        const auto Row = Values(Index);
        const auto *ASC = Group.Components[Index];
        for (int32 Slot = 0; Slot < Row.Num(); ++Slot) {
            const auto &Key = Layout.Keys[Slot];
            const float Expected = Slot == Layout.LevelSlot
                ? float(UProficiencyDefinition::CalcLevelAtXP(ASC->GetNumericAttribute(Layout.Xp), Layout.Combat))
                : ASC->GetNumericAttribute(Key);
            if (!FMath::IsNearlyEqual(Expected, Row[Slot].Current)) {
                Test.AddError(FString::Printf(TEXT("Subject %d, %s with base %.9g at XP %.9g expected %.9g got %.9g"),
                    Index, Slot == Layout.LevelSlot ? TEXT("Level") : *Key.GetName(), Row[Slot].Base,
                    Row[Layout.XpSlot].Current, Expected, Row[Slot].Current));
                return false;
            }
            ++Checks;
        }
        return true;
    }

    bool Initialize(FAutomationTestBase &Test, int32 Count, int32 Held) {
        const double Start = FPlatformTime::Seconds();
        if (!Layout.Compile(Test) || Count > MAX_int32 / Layout.Keys.Num()) return false;
        const double CompileMs = (FPlatformTime::Seconds() - Start) * 1000.;
        if (!Test.TestTrue(TEXT("Create Mass subjects"), Group.Create(Count, Held)) || !Group.CheckRecipients(Test)) return false;
        const float Max = UProficiencyDefinition::CalcCumulativeXPForLevel(Layout.Combat->MaxLevel, Layout.Combat);
        Storage.SetNum(Count * Layout.Keys.Num());
        for (int32 Index = 0; Index < Count; ++Index) {
            auto *ASC = Group.Fixture.Combatant();
            Group.Components.Add(ASC);
            auto *Owner = ASC->GetOwnerActor();
            ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(Owner));
            ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Proficiencies>(Owner));
            ASC->SetNumericAttributeBase(UMythicAttributeSet_Proficiencies::GetCombatProficiencyMaxAttribute(), Max);
            const float Seed = Group.Subjects[Index].Base;
            ASC->SetNumericAttributeBase(Layout.Health, Seed);
            ASC->SetNumericAttributeBase(Layout.Armor, Seed);
            ASC->SetNumericAttributeBase(Layout.Strength, Seed);
            auto Row = Values(Index);
            for (int32 I = 0; I < Row.Num(); ++I) {
                if (I != Layout.LevelSlot) Row[I].Base = ASC->GetNumericAttributeBase(Layout.Keys[I]);
            }
            auto *Grantor = Index == Count - 1 ? Group.Components[0] : ASC;
            Growth.Add(ASC->ApplyGameplayEffectToSelf(Layout.GrowthEffect, 1.f, Grantor->MakeEffectContext()));
            Derived.Add(ASC->ApplyGameplayEffectToSelf(Layout.DerivedEffect, 1.f, ASC->MakeEffectContext()));
            if (!Growth.Last().IsValid() || !Derived.Last().IsValid() || !Layout.Plan.Evaluate(Row, Layout.Inputs, Work)
                || !Check(Test, Index)) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("CalcStudy recipients=%d held=%d levels=%d slots=%d rules=%d compile_ms=%.5f plan_bytes=%llu data_bytes=%llu workspace_bytes=%llu"),
            Count, Held, Layout.Combat->MaxLevel, Layout.Keys.Num(), Layout.Inputs.Num(), CompileMs, Layout.Plan.GetAllocatedSize(),
            Storage.GetAllocatedSize() + Layout.Inputs.GetAllocatedSize(), Work.GetAllocatedSize()));
        return true;
    }

    bool LevelUp(FAutomationTestBase &Test, int32 Index, int32 Level) {
        auto *ASC = Group.Components[Index];
        const float Xp = UProficiencyDefinition::CalcCumulativeXPForLevel(Level, Layout.Combat);
        ASC->SetNumericAttributeBase(Layout.Xp, Xp);
        auto Row = Values(Index);
        Row[Layout.XpSlot].Base = ASC->GetNumericAttribute(Layout.Xp);
        return Layout.Plan.Evaluate(Row, Layout.Inputs, Work, MakeArrayView(&Layout.XpSlot, 1))
            && Check(Test, Index);
    }

    bool Captures(FAutomationTestBase &Test) {
        const int32 Other = Group.Subjects.Num() - 1;
        const int32 Power = Layout.Keys.IndexOfByKey(Layout.Power);
        const int32 Armor = Layout.Keys.IndexOfByKey(Layout.Armor);
        const int32 Health = Layout.Keys.IndexOfByKey(Layout.Health);
        const FAttributeRead Reads[] = {
            {EParticipant::Source, Power, EReadTime::Snapshot},
            {EParticipant::Source, Power, EReadTime::Live},
            {EParticipant::Target, Health, EReadTime::Snapshot},
            {EParticipant::Target, Health, EReadTime::Live},
            {EParticipant::Target, Armor, EReadTime::Snapshot},
            {EParticipant::Target, Armor, EReadTime::Live}
        };
        FCapturePlan Plan;
        FString Error;
        if (!Plan.Compile(Layout.Keys.Num(), Layout.Keys.Num(), Reads, Error)) return false;
        TArray<FGameplayEffectAttributeCaptureSpec> Native;
        using ESide = EGameplayEffectAttributeCaptureSource;
        const auto MakeCapture = [&](int32 Subject, EParticipant Side, const FGameplayAttribute &Attribute) {
            for (bool bSnapshot : {true, false}) {
                const auto Role = Side == EParticipant::Source ? ESide::Source : ESide::Target;
                auto &Spec = Native.Emplace_GetRef(FGameplayEffectAttributeCaptureDefinition(Attribute, Role, bSnapshot));
                Group.Components[Subject]->CaptureAttributeForGameplayEffect(Spec);
            }
        };
        const auto Get = [&](int32 I) -> TAttributeRow<FMythicEntityId> {
            return {Group.Subjects[I].Id, Values(I)};
        };
        const auto Lookup = [&](FMythicEntityId Id) { return Get(Id == Group.Subjects[0].Id ? 0 : Other); };
        TAttributeSnapshot<FMythicEntityId> Cast, Hit;
        TArray<float> Launch, Impact;
        Launch.SetNum(Plan.NumSnapshots(EParticipant::Source));
        Impact.SetNum(Plan.NumSnapshots(EParticipant::Target));
        float Args[UE_ARRAY_COUNT(Reads)];
        MakeCapture(0, EParticipant::Source, Layout.Power);
        if (!Plan.Capture(EParticipant::Source, Get(0), Launch, Cast)) return false;
        if (!LevelUp(Test, 0, Layout.Combat->MaxLevel)) return false;
        MakeCapture(Other, EParticipant::Target, Layout.Health);
        MakeCapture(Other, EParticipant::Target, Layout.Armor);
        if (!Plan.Capture(EParticipant::Target, Get(Other), Impact, Hit)) return false;
        FAggregatorEvaluateParameters Evaluation;
        for (int32 L = 1; L <= Layout.Combat->MaxLevel; ++L) {
            if (!LevelUp(Test, Other, L) || !Plan.Resolve(Cast, Hit, Lookup, Args)) return false;
            for (int32 I = 0; I < Native.Num(); ++I) {
                float Actual = 0.f;
                if (!Native[I].AttemptCalculateAttributeMagnitude(Evaluation, Actual)
                    || !Test.TestEqual(TEXT("Captured values match GAS"), Args[I], Actual)) return false;
                ++Checks;
            }
        }
        return Test.TestNotEqual(TEXT("Power changed after launch"), Args[0], Args[1])
            && Test.TestNotEqual(TEXT("Maximum health changed after impact"), Args[2], Args[3]);
    }

    bool Measure(FAutomationTestBase &Test, int32 Repeats) {
        const auto Scratch = Work.GetAllocatedSize();
        const int32 Count = Group.Subjects.Num();
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            int64 Visits = 0;
            double NativeMs = 0., BatchMs = 0.;
            const auto Strength = [&](int32 Index) { return Group.Subjects[Index].Base + float(1 + Pass % 2); };
            for (int32 Run = 0; Run < 2; ++Run) {
                const double Start = FPlatformTime::Seconds();
                if ((Pass + Run) % 2) {
                    for (int32 I = 0; I < Count; ++I) Group.Components[I]->SetNumericAttributeBase(Layout.Strength, Strength(I));
                    NativeMs = (FPlatformTime::Seconds() - Start) * 1000.;
                } else {
                    for (int32 I = 0; I < Count; ++I) {
                        auto Row = Values(I);
                        Row[Layout.StrengthSlot].Base = Strength(I);
                        if (!Layout.Plan.Evaluate(Row, Layout.Inputs, Work, MakeArrayView(&Layout.StrengthSlot, 1))) return false;
                        Visits += Work.NumEvaluated();
                    }
                    BatchMs = (FPlatformTime::Seconds() - Start) * 1000.;
                }
            }
            for (int32 I = 0; I < Count; ++I) {
                if (!Check(Test, I)) return false;
            }
            Test.AddInfo(FString::Printf(TEXT("CalcStudy pass=%d visits=%lld gas_ms=%.5f batch_ms=%.5f"), Pass, Visits, NativeMs, BatchMs));
        }
        return Test.TestEqual(TEXT("No scratch growth during edits"), Work.GetAllocatedSize(), Scratch);
    }

    bool Remove(FAutomationTestBase &Test) {
        for (const auto *Effect : {Layout.GrowthEffect, Layout.DerivedEffect}) {
            const auto &Handles = Effect == Layout.GrowthEffect ? Growth : Derived;
            for (int32 I = 0; I < Layout.Inputs.Num(); ++I) {
                if (Layout.Providers[I] == Effect) Layout.Inputs[I].bPresent = false;
            }
            for (int32 I = 0; I < Group.Components.Num(); ++I) {
                auto *ASC = Group.Components[I];
                if (!ASC->RemoveActiveGameplayEffect(Handles[I])
                    || !Layout.Plan.Evaluate(Values(I), Layout.Inputs, Work) || !Check(Test, I)) return false;
            }
        }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCalculationStudy, "Mythic.GAS.MassExperiment.Calculations",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCalculationStudy::RunTest(const FString &) {
    MythicCalculationStudy::FTrial Trial;
    if (!Trial.Group.Fixture.World) return false;
    const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Trial.Group.Fixture.World->GetNetMode());
    int32 Count = FMath::Max(2, Slots + 1), Repeats = 1, Available = 0;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    if (Count < 2 || Count > MAX_int32 - Slots || Repeats < 1 || Available < 0 || Available > Slots) return false;
    if (!TestTrue(TEXT("Create reference effects and compiled attributes"), Trial.Initialize(*this, Count, Slots - Available))
        || !TestTrue(TEXT("Compare live and snapshot reads"), Trial.Captures(*this))
        || !TestTrue(TEXT("Edit Strength across all subjects"), Trial.Measure(*this, Repeats))
        || !TestTrue(TEXT("Revoke each independent effect"), Trial.Remove(*this))) return false;
    AddInfo(FString::Printf(TEXT("CalcStudy checks=%lld"), Trial.Checks));
    return TestEqual(TEXT("Mass evaluation acquired no husks"), Trial.Group.Living->NumActiveHusks(), Slots - Available);
}

#endif
