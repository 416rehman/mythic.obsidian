#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicAbilityCost_Health.h"
#include "MassAbilityRuntime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/GAS/MythicStatusStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicHealthCostStudy {
using namespace UE::MassAbilities;
using namespace MythicStatusStudy;

enum ESlot { Health, Shield, Maximum, Price, Width };
constexpr int32 Attempts = 2;

struct FRecord {
    bool Admitted[Attempts]{};
    float Remaining[Attempts]{};

    bool operator==(const FRecord &) const = default;
};

struct FAccount {
    float Max;
    float Start;
    FRecord Expected;
};

struct FPayments {
    FMassAbilityProgram Program;
    FActionRuntime Actions{Program};
    FMassAbilityWorkspace Work;
    FMassAbilityContext Context;
    TArray<FModifierValue> Values;
    TArray<FModifierInput> Inputs;
    TArray<FGrantHandle> Grants;
    int32 Definition = INDEX_NONE;

    FMassAbilityRows Rows(int32 Index) {
        return {MakeArrayView(Values).Slice(Index * Width, Width), MakeArrayView(Inputs).Slice(Index, 1)};
    }

    bool Compile(const UMythicItemizationDataRegistrySubsystem &Registry, float Fraction, FText &Error) {
        FMassAbilityParameter Layout[Width];
        const UMythicStatDefinition *Stats[]{
            Registry.GetStatRegistry().FindBalance(FLife::GetMaxHealthAttribute()),
            Registry.GetStatRegistry().FindBalance(FDefense::GetMaxShieldAttribute()),
            Registry.FindStat(FLife::GetMaxHealthAttribute())
        };
        static_assert(UE_ARRAY_COUNT(Stats) == Price);
        for (int32 I = 0; I < Price; ++I) {
            const auto *Stat = Stats[I];
            if (!Stat) return false;
            Layout[I].Key = Stat->StatTag;
        }
        Layout[Price].Key = GAS_SETBYCALLER_GENERIC;
        FMassAbilityModifier Rule;
        Rule.Parameter = Layout[Price].Key;
        Rule.Contributions.Add({Layout[Maximum].Key, Fraction});
        const auto *Class = UMythicAbilityCost_Health::StaticClass();
        const FMassAbilitySourceView Sources[]{{FGuid::NewDeterministicGuid(Class->GetPathName()), Class->GetFName(), MakeArrayView(&Rule, 1)}};
        if (!Program.CompileViews(Layout, Sources, Error) || Program.NumInputs() != 1) return false;
        FMassAbilityActionSpec Ability;
        Ability.ConfirmationSeconds = float(FTimespan(1).GetTotalSeconds());
        Ability.Costs.Add({Layout[Health].Key, {Layout[Price].Key}, true});
        Context.Source.AddTag(GAS_BUFF_INVINCIBLE);
        Definition = Actions.Define(Ability, Error);
        return Definition != INDEX_NONE;
    }

    bool Grant(const FCohort &Group) {
        const int32 Count = Group.Subjects.Num();
        Values.SetNum(Count * Width);
        Inputs.SetNum(Count);
        Grants.Reserve(Count * Attempts);
        Actions.Reserve(Count * Attempts, Attempts, Attempts * Actions.MaxTimersPerRequest(Definition));
        for (int32 I = 0; I < Count; ++I) {
            if (!Program.Initialize(Rows(I), Context, Work)) return false;
            for (int32 Action = 0; Action < Attempts; ++Action) {
                const auto Id = Actions.Give(Participant(Group, I), Definition);
                if (!Id.IsValid()) return false;
                Grants.Add(Id);
            }
        }
        return true;
    }

    bool Reset(int32 Index, const FAccount &Account) {
        const auto State = Rows(Index);
        return Program.SetContext(State, Context, Work, Maximum, Account.Max)
            && Program.SetContext(State, Context, Work, Shield, Account.Max)
            && Program.SetContext(State, Context, Work, Health, Account.Start);
    }

    bool Spend(FParticipant Owner, int32 Index, uint64 Input, FRecord &Out) {
        auto State = Rows(Index);
        FActionHandle Handles[Attempts];
        FActionEvent Event;
        const auto Read = [&](FActionHandle Handle, EActionStage Stage, EActionResult Result = EActionResult::Accepted) {
            return Actions.Poll(FTimespan::Zero(), Event) && Event.Handle == Handle && Event.Stage == Stage
                && Event.Source == Owner && Event.Target == Owner && Event.Result == Result;
        };
        for (int32 I = 0; I < Attempts; ++I) {
            const FActionRequest Request{Owner, Owner, Grants[Index * Attempts + I], Input};
            const auto Result = Actions.Request(Request, State, Context, Handles[I]);
            Out.Admitted[I] = Result == EActionResult::Accepted;
            if (Out.Admitted[I]) {
                if (!Read(Handles[I], EActionStage::Pending)) return false;
            } else if (Result != EActionResult::Cost) return false;
        }
        for (int32 I = 0; I < Attempts; ++I) {
            if (Out.Admitted[I]) {
                const auto Handle = Handles[I];
                const auto Result = Actions.Confirm(Owner, Handle, Owner, State, Context);
                if (Result == EActionResult::Accepted) {
                    if (!Read(Handle, EActionStage::Committed) || !Read(Handle, EActionStage::Ready)
                        || !Read(Handle, EActionStage::Completed)) return false;
                } else if (Result != EActionResult::Cost || !Read(Handle, EActionStage::Cancelled, Result)) return false;
            }
            Out.Remaining[I] = State.Values[Health].Current;
        }
        return !Actions.NumActive() && !Actions.NumTimers() && !Actions.Poll(FTimespan::Zero(), Event);
    }
};

struct FNative {
    TArray<FGameplayAbilityActorInfo> Owners;
    UMythicAbilityCost_Health *Payment = nullptr;

    void Initialize(FCohort &Group) {
        Payment = NewObject<UMythicAbilityCost_Health>(Group.Fixture.Game);
        Owners.SetNum(Group.Subjects.Num());
        for (int32 I = 0; I < Owners.Num(); ++I) {
            auto *ASC = Reference(Group, I);
            ASC->AddLooseGameplayTag(GAS_BUFF_INVINCIBLE);
            Owners[I].InitFromActor(ASC->GetOwnerActor(), ASC->GetAvatarActor(), ASC);
        }
    }

    void Reset(int32 Index, const FAccount &Account) const {
        auto *ASC = Owners[Index].AbilitySystemComponent.Get();
        ASC->SetNumericAttributeBase(FLife::GetMaxHealthAttribute(), Account.Max);
        UMythicAttributeSet_Life::SeedHealth(*ASC, Account.Start);
        ASC->SetNumericAttributeBase(FDefense::GetMaxShieldAttribute(), Account.Max);
        UMythicAttributeSet_Defense::SeedShield(*ASC, Account.Max);
    }

    void Spend(int32 Index, FRecord &Out) const {
        const auto &Info = Owners[Index];
        FMythicAbilityPayment Price;
        float Paid = 0.f;
        if (!Payment->AddTo(Price, nullptr, 1)) return;
        for (bool &Admitted : Out.Admitted) Admitted = Price.CanPay(Info);
        for (int32 I = 0; I < Attempts; ++I) {
            if (Out.Admitted[I]) Price.Pay(Info, nullptr, Paid);
            Out.Remaining[I] = Info.AbilitySystemComponent->GetSet<UMythicAttributeSet_Life>()->GetHealth();
        }
    }
};

bool Compare(FAutomationTestBase &Test, FCohort &Group, const UMythicItemizationDataRegistrySubsystem &Registry) {
    const auto &Settings = UMythicCombatSettings::Get();
    const float Fraction = Settings.DefaultHealthCostFraction;
    const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
    int32 Count = Held + 1;
    int32 Repeats = 3;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    if (Count < 1 || Count > MAX_int32 / Width || Repeats < 1 || !(Fraction > 0.f)
        || !Settings.HealthPaymentEffect() || !Group.Create(Count, Held) || !Group.Pin(Test, Held)) return false;
    auto *Clock = Group.Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    Clock->SetPaused(true);

    FPayments Batch;
    FText Error;
    if (!Batch.Compile(Registry, Fraction, Error) || !Batch.Grant(Group)) {
        Test.AddError(FString::Printf(TEXT("Could not grant both actions. %s"), *Error.ToString()));
        return false;
    }
    FNative Gas;
    Gas.Initialize(Group);
    TArray<FAccount> Accounts;
    TArray<FRecord> Results;
    Accounts.SetNum(Count);
    Results.SetNum(Count);
    MythicAbilityStudy::FTimings NativeTimes, ActionTimes;
    int64 Paid = 0;
    int64 Unaffordable = 0;
    int64 RefusedAtCommit = 0;
    const float BaseMax = GetDefault<FLife>()->GetMaxHealth();
    SIZE_T Bytes = 0;
    for (int32 Pass = 0; Pass < Repeats; ++Pass) {
        for (int32 I = 0; I < Count; ++I) {
            auto &Account = Accounts[I];
            Account.Max = BaseMax + Group.Subjects[(int64(I) + Pass) % Count].Base;
            const float PriceNow = Account.Max * Fraction;
            const float Limits[] = {PriceNow, FMath::Min(Account.Max, PriceNow * Attempts), Account.Max};
            Account.Start = Limits[(int64(I) + Pass) % UE_ARRAY_COUNT(Limits)];
            float Balance = Account.Start;
            for (int32 J = 0; J < Attempts; ++J) {
                Account.Expected.Admitted[J] = Account.Start > PriceNow;
                if (Balance > PriceNow) {
                    Balance -= PriceNow;
                    ++Paid;
                } else if (Account.Expected.Admitted[J]) ++RefusedAtCommit;
                else ++Unaffordable;
                Account.Expected.Remaining[J] = Balance;
            }
            Gas.Reset(I, Account);
            if (!Batch.Reset(I, Account) || Batch.Rows(I).Values[Price].Current != PriceNow) return false;
        }
        const bool bGasFirst = Pass % 2 == 0;
        for (bool bNative : {bGasFirst, !bGasFirst}) {
            auto &Times = bNative ? NativeTimes : ActionTimes;
            if (!Times.Sample([&] {
                    if (bNative) {
                        TRACE_CPUPROFILER_EVENT_SCOPE(MythicHealthCost_GAS);
                        for (int32 I = 0; I < Count; ++I) Gas.Spend(I, Results[I]);
                    } else {
                        TRACE_CPUPROFILER_EVENT_SCOPE(MythicHealthCost_Actions);
                        for (int32 I = 0; I < Count; ++I) {
                            if (!Batch.Spend(Participant(Group, I), I, uint64(Pass) + 1, Results[I])) return false;
                        }
                    }
                    return true;
                })) return false;
            for (int32 I = 0; I < Count; ++I) {
                const auto &Account = Accounts[I];
                const float Left = bNative ? Gas.Owners[I].AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>()->GetShield()
                    : Batch.Rows(I).Values[Shield].Current;
                if (!Group.Matches(I) || Group.Living->FindHusk(Group.Subjects[I].Entity)
                    || Results[I] != Account.Expected || Left != Account.Max) {
                    Test.AddError(FString::Printf(TEXT("Health cost mismatch. Native %d pass %d subject %d, expected %.6f/%.6f, got %.6f/%.6f, shield %.6f"),
                        bNative, Pass, I, Account.Expected.Remaining[0], Account.Expected.Remaining[1],
                        Results[I].Remaining[0], Results[I].Remaining[1], Left));
                    return false;
                }
            }
        }
        const SIZE_T Current = Batch.Actions.GetWorkingSize() + Batch.Work.GetAllocatedSize();
        if (Pass && Current != Bytes) return false;
        Bytes = Current;
    }
    NativeTimes.Report(Test, TEXT("HealthPaymentGAS"), Count);
    ActionTimes.Report(Test, TEXT("HealthPaymentActions"), Count);
    Test.AddInfo(FString::Printf(TEXT("HealthCostStudy subjects=%d held=%d paid=%lld rejected=%lld commit_refusals=%lld work_bytes=%llu rows_bytes=%llu"),
        Count, Held, Paid, Unaffordable, RefusedAtCommit, Bytes, Batch.Values.GetAllocatedSize() + Batch.Inputs.GetAllocatedSize() + Batch.Grants.GetAllocatedSize()));
    if (Count >= 3 && Fraction * Attempts < 1.f && (!Paid || !Unaffordable || !RefusedAtCommit)) return false;
    return Group.Living->NumActiveHusks() == Held && Paid + Unaffordable + RefusedAtCommit == int64(Count) * Attempts * Repeats;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHealthCostStudy, "Mythic.GAS.MassExperiment.HealthCost",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHealthCostStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicHealthCostStudy::Compare));
    return true;
}

#endif
