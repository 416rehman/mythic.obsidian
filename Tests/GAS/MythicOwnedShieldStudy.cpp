#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/GAS/MythicPaymentStudy.h"
#include "Tests/GAS/MythicStatusStudy.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicShieldStudy {
using namespace MythicPaymentStudy;
using namespace MythicStatusStudy;

enum EGrant { Short, Long, Grants };
constexpr int32 Capacity = FBalance::Count;
constexpr int32 Supply = FImpactExecution::EffectCount;
constexpr int32 Restrict = Supply + 1;

struct FHit {
    float Amount;
    float Paid[Grants]{};
    float Health;
    float Shield;
    bool operator==(const FHit &) const = default;
};

struct FSubjectRow {
    UMythicAbilitySystemComponent *ASC = nullptr;
    FDelegateHandle Listener;
    FGuid Native[Grants];
    FEffectHandle Groups[Grants];
    FParticipant Target;
    FHit Gas{}, Mass{};
    float Strength[Grants];
    float Remaining[Grants];
    float ShieldLeft;
    bool bOrdered = true;

    void Receive(FGuid Id, float Amount, const FGameplayEffectContextHandle &) {
        const int32 Index = Id == Native[Short] ? Short : Long;
        bOrdered &= Id == Native[Index] && Amount > 0 && !Gas.Paid[Index] && (Index != Short || !Gas.Paid[Long]);
        Gas.Paid[Index] = Amount;
    }
};

struct FComparison {
    FImpactExecution Impact;
    FMassAbilityWorkspace Work;
    FGameplayTag Shield;
    TArray<FSubjectRow> Subjects;
    TArray<FModifierValue> Values;
    TArray<FModifierInput> Inputs;
    TArray<FEffectSpend> Paid;
    TStrongObjectPtr<UGameplayEffect> Fixed;
    TStrongObjectPtr<UClass> CapacityEffect;
    float Health = GetDefault<FLife>()->GetMaxHealth();
    float Reserve = Health / 8.f;
    float Duration = UMythicCombatSettings::Get().MaxOwnedShieldDurationSeconds;

    ~FComparison() {
        for (auto &Row : Subjects) if (Row.ASC) Row.ASC->OnOwnedShieldAbsorbed.Remove(Row.Listener);
    }

    FMassAbilityRows State(int32 I) {
        const int32 Width = Impact.Program.NumValues();
        const int32 Channels = Impact.Program.NumInputs();
        return {MakeArrayView(Values.GetData() + I * Width, Width), MakeArrayView(Inputs.GetData() + I * Channels, Channels)};
    }

    bool Initialize(FCohort &Group, const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error) {
        const auto &Settings = UMythicCombatSettings::Get();
        const auto *Effect = Settings.FallDamageEffect.LoadSynchronous();
        const auto *Stat = Registry.FindStat(FDefense::GetMaxShieldAttribute());
        TArray<FMassAbilityParameter> Layout;
        TArray<FMassEffectSpec> Rules;
        CapacityEffect.Reset(Settings.RuneGuardMaxShieldEffect.LoadSynchronous());
        if (!Effect || !Stat || !CapacityEffect.IsValid()
            || !FImpactExecution::Describe(Registry, Layout, Rules, Error)) return false;
        Fixed.Reset(Effect->GetDefaultObject<UGameplayEffect>());
        Shield = Layout[FBalance::Shield].Key;
        Layout[FBalance::Health].Base = Health;
        Layout[FBalance::Shield].Base = Reserve;
        Layout[FBalance::Shield].Maximum = {EMassAbilityLimitMode::Value, 0.f, Stat->StatTag, true};
        Layout.Add({Stat->StatTag, Reserve});
        Rules.SetNum(Restrict + 1);
        auto &Rule = Rules[Supply];
        Rule.Lifetime = EMassEffectLifetime::Timed;
        Rule.Duration.Fixed = Duration;
        Rule.Modifiers = {{Shield, EMassAbilityOperation::AddFinal, 1.f, {}, 0, 0, true, true},
                          {Stat->StatTag, EMassAbilityOperation::AddBase, 1.f, {}, 0, 0, true}};
        auto &Penalty = Rules[Restrict];
        Penalty.Lifetime = EMassEffectLifetime::Infinite;
        Penalty.Modifiers = {{Stat->StatTag, EMassAbilityOperation::AddBase, 1.f, {}, 0, 0, true}};
        if (!Impact.Program.Compile(Layout, {}, Error, Rules) || !Impact.Effects.Compile(Rules, Error)) return false;
        const int32 Count = Group.Subjects.Num();
        Subjects.SetNum(Count);
        Values.SetNum(Count * Impact.Program.NumValues());
        Inputs.SetNum(Count * Impact.Program.NumInputs());
        Impact.Effects.Reserve(Grants * Count + 1, 1);
        Impact.Effects.ReserveCaptures(Restrict, 1);
        Impact.Effects.ReserveCaptures(Supply, Grants * Count);
        for (int32 I = 0; I < Count; ++I) {
            auto &Row = Subjects[I];
            Row.Target = Participant(Group, I);
            auto *ASC = Reference(Group, I);
            Row.ASC = ASC;
            ASC->SetNumericAttributeBase(FDefense::GetMaxShieldAttribute(), Reserve);
            ASC->SetNumericAttributeBase(FDefense::GetArmorAttribute(), 0.f);
            ASC->SetNumericAttributeBase(FDefense::GetIncomingDamageMultiplierAttribute(), 1.f);
            Row.Listener = ASC->OnOwnedShieldAbsorbed.AddRaw(&Row, &FSubjectRow::Receive);
        }
        return true;
    }

    bool ConsumeEvent(FTimespan Through, EEffectChange Expected, FParticipant Target, FMassAbilityRows Rows, FEffectHandle &Handle) {
        FEffectDelivery Event;
        FGameplayTag Signal;
        if (!Impact.Effects.Poll(Through, Event) || Event.Get().Change != Expected || Event.Get().Effect.Spec.Target != Target)
            return false;
        if (Expected == EEffectChange::Applied) Handle = Event.Get().Effect.Handle;
        return Handle == Event.Get().Effect.Handle
            && Impact.Effects.Resolve(Event, Rows, {}, [](int32, float &) { return true; }, Signal);
    }

    bool Prepare(int32 I, int32 Pass) {
        auto &Row = Subjects[I];
        auto *ASC = Row.ASC;
        auto Rows = State(I);
        if (!Impact.Program.Initialize(Rows, {}, Work)) return false;
        ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), Health);
        ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Reserve);
        const int64 Index = int64(I) + Pass;
        Row.Strength[Short] = Reserve * (1 + Index % 3);
        Row.Strength[Long] = Reserve * (1 + Index % 2);
        const float GrantsTotal = Row.Strength[Short] + Row.Strength[Long];
        const float Hits[]{Reserve / 2, Row.Strength[Short], GrantsTotal - Reserve / 2, GrantsTotal + Reserve / 2, GrantsTotal + Reserve * 2};
        Row.Gas = Row.Mass = {Hits[Index % UE_ARRAY_COUNT(Hits)]};

        // Reverse expiry order to catch payments that follow insertion order.
        for (int32 J : {Long, Short}) {
            const int32 From = J == Short ? (I + 1) % Subjects.Num() : I;
            const auto &Source = Subjects[From];
            const float Time = J == Short ? Duration / 2 : Duration;
            Row.Native[J] = ASC->GrantOwnedShield(Source.ASC->GetAvatarActor(), FGuid::NewGuid(), TEXT("Supply"), Row.Strength[J], Time);
            const FEffectRequest Request{Supply, Source.Target, Row.Target, uint64(J) + 1, 1, Row.Strength[J], Time};
            if (!Row.Native[J].IsValid() || Impact.Effects.Apply(Request, State(From).Values) != EEffectResult::Applied
                || !ConsumeEvent(Impact.Effects.GetTime(), EEffectChange::Applied, Row.Target, Rows, Row.Groups[J])) return false;
        }
        const float Total = GrantsTotal + Reserve;
        return ASC->GetNumericAttribute(FDefense::GetMaxShieldAttribute()) == Total && Rows.Values[Capacity].Current == Total
            && ASC->GetNumericAttribute(FDefense::GetShieldAttribute()) == Total && Rows.Values[FBalance::Shield].Current == Total;
    }

    bool NativeHit(int32 I) {
        auto &Row = Subjects[I];
        auto *Attacker = Subjects[(I + 1) % Subjects.Num()].ASC;
        auto Context = Attacker->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (!Hit) return false;
        Hit->DamageOrigin = GAS_HIT_SKILL;
        FGameplayEffectSpec Spec(Fixed.Get(), Context, 1.f);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Row.Gas.Amount);
        if (!Attacker->ApplyGameplayEffectSpecToTarget(Spec, Row.ASC).WasSuccessfullyApplied() || !Hit->ResolvedDamage.bAccepted) return false;
        Row.Gas.Health = Row.ASC->GetNumericAttribute(FLife::GetHealthAttribute());
        Row.Gas.Shield = Row.ASC->GetNumericAttribute(FDefense::GetShieldAttribute());
        return Row.bOrdered && Hit->ResolvedDamage.HealthLost == Health - Row.Gas.Health
            && Hit->ResolvedDamage.ShieldAbsorbed == Row.Gas.Amount - Hit->ResolvedDamage.HealthLost;
    }

    bool MassHit(int32 I, uint64 Incident) {
        auto &Row = Subjects[I];
        const auto Peer = Subjects[(I + 1) % Subjects.Num()].Target;
        const auto Rows = State(I);
        if (!Impact.Pay(Rows, Peer, Row.Target, Incident, true, Row.Mass.Amount, &Paid)) return false;
        for (int32 J = 0; J < Paid.Num(); ++J) {
            const auto &Receipt = Paid[J];
            if (J >= Grants || Receipt.Parameter != Shield || Receipt.Handle != Row.Groups[J] || Receipt.Context != uint64(J) + 1
                || Receipt.Source != (J == Short ? Peer : Row.Target) || Receipt.Amount <= 0
                || Receipt.Remaining != Row.Strength[J] - Receipt.Amount) return false;
            Row.Mass.Paid[J] = Receipt.Amount;
        }
        Row.Mass.Shield = Rows.Values[FBalance::Shield].Current;
        Row.Mass.Health = Rows.Values[FBalance::Health].Current;
        return true;
    }

    bool Settled(int32 I, int64 &Receipts, int64 &Wounded) {
        auto &Row = Subjects[I];
        FHit Due{Row.Gas.Amount};
        float Damage = Due.Amount;
        Due.Shield = Reserve;
        for (int32 J : {Short, Long}) {
            const float Spent = FMath::Min(Damage, Row.Strength[J]);
            Due.Paid[J] = Spent;
            Damage -= Spent;
            Receipts += Spent > 0.f;
            const float Left = Row.Strength[J] - Spent;
            Row.Remaining[J] = Left;
            Due.Shield += Left;
            if (Row.ASC->GetOwnedShieldRemaining(Row.Native[J]) != Left) return false;
        }
        Due.Shield -= FMath::Min(Reserve, Damage);
        Due.Health = Health - FMath::Max(0.f, Damage - Reserve);
        Row.ShieldLeft = Due.Shield;
        Wounded += Due.Health < Health;
        return Due == Row.Gas && Due == Row.Mass;
    }

    bool CapacityChange(int32 I, int64 &LostGrants, int64 &LostBoth) {
        auto &Row = Subjects[I];
        const auto Rows = State(I);
        const float Before = Reserve + Row.Strength[Short] + Row.Strength[Long];
        const float After = Row.ShieldLeft / (I % 4 < 2 ? 8.f : 2.f);
        auto *ASC = Row.ASC;
        auto Spec = ASC->MakeOutgoingSpec(CapacityEffect.Get(), 1.f, ASC->MakeEffectContext());
        if (!Spec.IsValid()) return false;
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, After - Before);
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, Duration);
        Spec.Data->SetDuration(UGameplayEffect::INFINITE_DURATION, true);
        const auto Native = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
        const FEffectRequest Request{Restrict, Row.Target, Row.Target, Grants + 1, 1, After - Before};
        auto &Effects = Impact.Effects;
        FEffectHandle Limit;
        if (!Native.IsValid() || Effects.Apply(Request, Rows.Values) != EEffectResult::Applied
            || !ConsumeEvent(Effects.GetTime(), EEffectChange::Applied, Row.Target, Rows, Limit)
            || !Effects.DiscardOverflow(Row.Target, Shield, Rows, {}, Paid)) return false;

        float Lost = FMath::Max(0.f, Row.Remaining[Short] + Row.Remaining[Long] - After);
        int32 Receipts = 0;
        for (int32 J : {Short, Long}) {
            const float Amount = FMath::Min(Lost, Row.Remaining[J]);
            Row.Remaining[J] -= Amount;
            Lost -= Amount;
            if (ASC->GetOwnedShieldRemaining(Row.Native[J]) != Row.Remaining[J]) return false;
            if (Amount == 0.f) continue;
            if (!Paid.IsValidIndex(Receipts)) return false;
            const auto &Receipt = Paid[Receipts++];
            if (Receipt.Handle != Row.Groups[J] || Receipt.Amount != Amount || Receipt.Remaining != Row.Remaining[J]) return false;
        }
        LostGrants += Receipts;
        LostBoth += Receipts == Grants;
        Row.ShieldLeft = After;
        const auto Matches = [&](float Expected) {
            return ASC->GetNumericAttribute(FDefense::GetMaxShieldAttribute()) == Expected && Rows.Values[Capacity].Current == Expected
                && ASC->GetNumericAttribute(FDefense::GetShieldAttribute()) == After && Rows.Values[FBalance::Shield].Current == After;
        };
        return Receipts == Paid.Num() && Matches(After) && ASC->RemoveActiveGameplayEffect(Native)
            && Effects.Remove(Limit) && ConsumeEvent(Effects.GetTime(), EEffectChange::Removed, Row.Target, Rows, Limit)
            && Matches(Before) && Row.bOrdered && Row.Gas == Row.Mass;
    }

    bool ProtectOne(FAutomationTestBase &Test) {
        const int32 Count = Subjects.Num();
        const auto &Target = Subjects[0];
        auto Rows = State(0);
        if (!Impact.Program.Initialize(Rows, {}, Work)) return false;
        auto *ASC = Target.ASC;
        ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), Health);
        ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Reserve);
        TArray<FGuid> Native;
        const int32 Limit = UMythicCombatSettings::Get().MaxOwnedShieldCount;
        for (const auto &Source : Subjects) {
            const auto Id = ASC->GrantOwnedShield(Source.ASC->GetAvatarActor(), FGuid::NewGuid(), TEXT("Share"), Reserve, Duration);
            if (Id.IsValid()) Native.Add(Id);
        }
        if (Native.Num() != FMath::Min(Count, Limit) || ASC->GetTotalOwnedShield() != Native.Num() * Reserve) return false;
        for (const auto &Id : Native) if (!ASC->RemoveOwnedShield(Id)) return false;
        if (ASC->GetNumericAttribute(FDefense::GetShieldAttribute()) != Reserve) return false;

        auto &Effects = Impact.Effects;
        Effects.Reserve(Count, Count);
        TArray<FEffectHandle> Handles;
        Handles.SetNum(Count);
        TArray<FEffectEvent> Changes;
        Changes.Reserve(Count);
        const auto Drain = [&](bool bTogether, EEffectChange Change) {
            if (!bTogether) {
                for (auto &Handle : Handles) {
                    if (!ConsumeEvent(Effects.GetTime(), Change, Target.Target, Rows, Handle)) return false;
                }
                return true;
            }
            FEffectDelivery First;
            if (!Effects.Poll(Effects.GetTime(), First) || !Effects.ResolveChanges(First, Rows, {}, Changes)
                || Changes.Num() != Count) return false;
            for (int32 I = 0; I < Count; ++I) {
                const auto &Event = Changes[I];
                if (Change != Event.Change || Event.Effect.Spec.Target != Target.Target
                    || Event.Effect.Spec.Source != Subjects[I].Target || Event.Effect.Spec.Context != uint64(I) + 1) return false;
                if (Change == EEffectChange::Applied) Handles[I] = Event.Effect.Handle;
                else if (Handles[I] != Event.Effect.Handle) return false;
            }
            return true;
        };

        const bool bBatchFirst = FParse::Param(FCommandLine::Get(), TEXT("MythicStudyBatchFirst"));
        for (bool bTogether : {bBatchFirst, !bBatchFirst}) {
            const double Begin = FPlatformTime::Seconds();
            for (int32 I = 0; I < Count; ++I) {
                const FEffectRequest Grant{Supply, Subjects[I].Target, Target.Target, uint64(I) + 1, 1, Reserve, Duration};
                if (Effects.Apply(Grant, State(I).Values) != EEffectResult::Applied) return false;
            }
            if (!Drain(bTogether, EEffectChange::Applied)) return false;
            const double Granted = FPlatformTime::Seconds();
            const float Total = Count * Reserve;
            if (Rows.Values[FBalance::Shield].Current != Reserve + Total
                || !Impact.Pay(Rows, Subjects.Last().Target, Target.Target, uint64(Count) + 1, true, Total, &Paid)
                || Paid.Num() != Count || Rows.Values[FBalance::Health].Current != Health
                || Rows.Values[FBalance::Shield].Current != Reserve) return false;
            const double Charged = FPlatformTime::Seconds();
            for (int32 I = 0; I < Count; ++I) {
                const auto &Receipt = Paid[I];
                if (Receipt.Handle != Handles[I] || Receipt.Source != Subjects[I].Target || Receipt.Context != uint64(I) + 1
                    || Receipt.Parameter != Shield || Receipt.Amount != Reserve || Receipt.Remaining != 0.f) return false;
            }
            const double Checked = FPlatformTime::Seconds();
            for (auto Handle : Handles) if (!Effects.Remove(Handle)) return false;
            if (!Drain(bTogether, EEffectChange::Removed)) return false;
            const double End = FPlatformTime::Seconds();
            Test.AddInfo(FString::Printf(TEXT("SingleShieldTarget offered=%d gas=%d mass=%d together=%d grant_ms=%.4f payment_ms=%.4f remove_ms=%.4f"),
                Count, Native.Num(), Paid.Num(), bTogether, (Granted - Begin) * 1000., (Charged - Granted) * 1000., (End - Checked) * 1000.));
            if (Effects.Num() || Rows.Values[Capacity].Current != Reserve || Rows.Values[FBalance::Shield].Current != Reserve) return false;
        }
        return true;
    }

    bool Withdraw(int32 I, bool bExpired) {
        auto &Row = Subjects[I];
        auto Rows = State(I);
        float ShieldLeft = Row.ShieldLeft;
        float Maximum = Reserve + Row.Strength[Short] + Row.Strength[Long];
        for (int32 J : {Short, Long}) {
            if (bExpired && J == Short) {
                if (Row.ASC->RemoveOwnedShield(Row.Native[J])
                    || !ConsumeEvent(FTimespan::FromSeconds(Duration * .75), EEffectChange::Expired, Row.Target, Rows, Row.Groups[J]))
                    return false;
            } else if (!Row.ASC->RemoveOwnedShield(Row.Native[J]) || !Impact.Effects.Remove(Row.Groups[J])
                || !ConsumeEvent(Impact.Effects.GetTime(), EEffectChange::Removed, Row.Target, Rows, Row.Groups[J])) return false;
            Maximum -= Row.Strength[J];
            ShieldLeft -= Row.Remaining[J];
            if (Row.ASC->GetNumericAttribute(FDefense::GetMaxShieldAttribute()) != Maximum || Rows.Values[Capacity].Current != Maximum
                || Row.ASC->GetNumericAttribute(FDefense::GetShieldAttribute()) != ShieldLeft
                || Rows.Values[FBalance::Shield].Current != ShieldLeft) return false;
        }
        return true;
    }
};

class FShieldComparison final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FStatCohort Group;
    FComparison Comparison;
    MythicAbilityStudy::FTimings NativeTimes, MassTimes;
    int32 Held = 0;
    int32 Count = 0;
    int32 Repeats = 3;
    int32 Pass = 0;
    int64 Receipts = 0;
    int64 Wounded = 0;
    int64 Limited = 0;
    int64 LostGrants = 0;
    int64 LostBoth = 0;
    SIZE_T Bytes = 0;
    uint64 LastFrame = 0;

    bool Start(const UMythicItemizationDataRegistrySubsystem &Registry) {
        Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
        Count = FMath::Max(Held + 1, 2);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
        if (Count < 2 || Count > MAX_int32 / (Capacity + 1) || Repeats < 1
            || !Group.Create(Count, Held) || !Group.Pin(Test, Held)) return false;
        auto *Clock = Group.Fixture.World->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock) return false;
        Clock->SetPaused(true);

        FText Error;
        if (!Comparison.Initialize(Group, Registry, Error)) {
            Test.AddError(FString::Printf(TEXT("Could not prepare shield payments. %s"), *Error.ToString()));
            return false;
        }
        return true;
    }

    bool Strike() {
        for (int32 I = 0; I < Count; ++I) {
            if (!Comparison.Prepare(I, Pass)) {
                Test.AddError(FString::Printf(TEXT("Grant failed on pass %d, subject %d"), Pass, I));
                return false;
            }
        }
        const bool bGasFirst = Pass % 2 == 0;
        for (bool bNative : {bGasFirst, !bGasFirst}) {
            auto &Times = bNative ? NativeTimes : MassTimes;
            if (!Times.Sample([&] {
                if (bNative) {
                    TRACE_CPUPROFILER_EVENT_SCOPE(MythicShieldStudy_GAS);
                    for (int32 I = 0; I < Count; ++I) if (!Comparison.NativeHit(I)) return false;
                } else {
                    TRACE_CPUPROFILER_EVENT_SCOPE(MythicShieldStudy_Mass);
                    for (int32 I = 0; I < Count; ++I) if (!Comparison.MassHit(I, uint64(Pass) * Count + I + 1)) return false;
                }
                return true;
            })) {
                Test.AddError(FString::Printf(TEXT("Bad shield payment or receipt on pass %d, native %d"), Pass, bNative));
                return false;
            }
        }
        for (int32 I = 0; I < Count; ++I) {
            if (Group.Matches(I) && !Group.Living->FindHusk(Group.Subjects[I].Entity) && Comparison.Settled(I, Receipts, Wounded)) continue;
            const auto &Row = Comparison.Subjects[I];
            Test.AddError(FString::Printf(TEXT("Shield mismatch for %d on pass %d, hit %.4f, paid GAS %.4f/%.4f Mass %.4f/%.4f, left GAS %.4f Mass %.4f"),
                I, Pass, Row.Gas.Amount, Row.Gas.Paid[Short], Row.Gas.Paid[Long], Row.Mass.Paid[Short], Row.Mass.Paid[Long],
                Row.Gas.Shield, Row.Mass.Shield));
            return false;
        }
        for (int32 I = 0; I < Count; ++I) {
            if ((int64(I) + Pass) % 2 || Comparison.Subjects[I].ShieldLeft <= 0.f) continue;
            if (!Comparison.CapacityChange(I, LostGrants, LostBoth)) {
                Test.AddError(FString::Printf(TEXT("Shield capacity mismatch on pass %d, subject %d"), Pass, I));
                return false;
            }
            ++Limited;
        }
        return true;
    }

    bool Withdraw(bool bExpire) {
        for (int32 I = 0; I < Count; ++I) {
            if (!Comparison.Withdraw(I, bExpire)) {
                Test.AddError(FString::Printf(TEXT("Shield removal mismatch on pass %d, subject %d, expiry %d"), Pass, I, bExpire));
                return false;
            }
        }
        const SIZE_T Current = Comparison.Impact.Effects.GetWorkingSize() + Comparison.Paid.GetAllocatedSize();
        if (!Test.TestEqual(TEXT("All shield grants retired"), Comparison.Impact.Effects.Num(), 0)) return false;
        if (Pass > 1 && Count >= 5 && !Test.TestEqual(TEXT("Payment storage stays constant after warmup"), Current, Bytes)) return false;
        Bytes = Current;
        return true;
    }

public:
    explicit FShieldComparison(FAutomationTestBase &InTest) : Test(InTest) {}

    bool Update() override {
        if (!Pass) {
            const auto *Registry = Group.Stats();
            if (!Registry) return Group.TimedOut(Test);
            if (!Test.TestTrue(TEXT("Prepare both shield ledgers"), Start(*Registry))) return true;
        } else if (GFrameCounter == LastFrame) return false;

        if (Pass < Repeats) {
            LastFrame = GFrameCounter;
            UseStudyClock(*Group.Fixture.World, Comparison.Duration);
            if (!Test.TestTrue(TEXT("Check payment from each grant"), Strike())) return true;
            if (++Pass < Repeats && !Test.TestTrue(TEXT("Remove both grants"), Withdraw(false))) return true;
            return false;
        }

        // Unreal advances timers only once per frame.
        StepClock(*Group.Fixture.World, Comparison.Duration * .75f);
        if (!Test.TestTrue(TEXT("Expire the shorter grant before removing the other"), Withdraw(true))) return true;
        NativeTimes.Report(Test, TEXT("OwnedShieldGAS"), Count);
        MassTimes.Report(Test, TEXT("OwnedShieldMass"), Count);
        Test.AddInfo(FString::Printf(TEXT("OwnedShieldStudy subjects=%d held=%d hits=%lld receipts=%lld wounded=%lld expired=%d limited=%lld trimmed=%lld both=%lld work_bytes=%llu rows_bytes=%llu"),
            Count, Held, int64(Repeats) * Count, Receipts, Wounded, Count, Limited, LostGrants, LostBoth, Bytes, Comparison.Values.GetAllocatedSize() + Comparison.Inputs.GetAllocatedSize()));
        Test.TestTrue(TEXT("Each contributor can protect the same recipient and pay once"), Comparison.ProtectOne(Test));
        Test.TestEqual(TEXT("All temporary actors still belong to unrelated NPCs"), Group.Living->NumActiveHusks(), Held);
        if (Count >= 5) {
            Test.TestTrue(TEXT("Both suppliers paid and some hits reached health"), Wounded && Receipts > int64(Repeats) * Count);
            Test.TestTrue(TEXT("Lowering capacity removed ordinary and borrowed shield"), Limited && LostBoth);
        }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOwnedShieldStudy, "Mythic.GAS.MassExperiment.OwnedShields",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOwnedShieldStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicShieldStudy::FShieldComparison(*this));
    return true;
}

#endif
