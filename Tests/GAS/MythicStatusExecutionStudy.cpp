#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Algo/Count.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Misc/ScopeExit.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicStatusStudy {
using namespace MythicEffectStudy;
using FLife = UMythicAttributeSet_Life;
using FDefense = UMythicAttributeSet_Defense;
using FOffense = UMythicAttributeSet_Offense;

struct FPulse {
    double At;
    int32 Slot;
};

struct FStatusReplay {
    static constexpr float Incoming = 1.25f;
    FCohort Group;
    UMythicClockSubsystem *Clock = nullptr;
    UMythicAbilitySystemComponent *Target = nullptr;
    TArray<const UMythicStatusEffectDefinition *> Kinds;
    TArray<UMythicAbilitySystemComponent *> Sources;
    TArray<FGameplayEffectSpec> Specs;
    FMythicCondition Expected;
    TArray<FPulse> Scheduled;
    int32 Delivered = 0;
    int32 Detached = 0;
    int32 Grants = 0;
    int32 Reactions = 0;
    int32 Consumed = 0;
    int32 Suppressed = 0;

    UMythicAbilitySystemComponent *Reference(int32 Subject) {
        auto *ASC = Group.Fixture.Combatant();
        auto *Actor = ASC->GetOwnerActor();
        auto *Life = NewObject<UMythicLifeComponent>(Actor);
        Actor->AddInstanceComponent(Life);
        Life->RegisterComponent();
        Life->BindEntityIdentity(Group.Subjects[Subject].Id);
        Life->InitializeWithAbilitySystem(ASC);
        ASC->bSuppressGameplayCues = true;
        return ASC;
    }

    bool Start(bool bBorrow = false) {
        if (!Group.Create(3, 0, bBorrow)) return false;
        Group.Fixture.World->SetShouldTick(false);
        Clock = Group.Fixture.World->GetSubsystem<UMythicClockSubsystem>();
        auto *Registry = Group.Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
        if (!Clock || !Registry) return false;
        Clock->SetPaused(true);
        for (const auto *Status : Registry->GetAllStatuses()) {
            const auto *GE = Status->EffectToApply.GetDefaultObject();
            if (!GE || GE->Period.GetValueAtLevel(1.f) <= 0.f) continue;
            if (GE->GetStackingType() != EGameplayEffectStackingType::AggregateBySource
                || GE->StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::NeverReset
                || GE->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack
                || GE->bFactorInStackCount || GE->bExecutePeriodicEffectOnApplication) return false;
            Kinds.Add(Status);
        }
        Kinds.Sort([](const auto &A, const auto &B) { return A.StatusType.ToString() < B.StatusType.ToString(); });
        if (Kinds.IsEmpty()) return false;
        if (bBorrow) {
            const auto &Sender = Group.Subjects[0];
            auto *Husk = Group.Living->ClaimHit(Sender.Entity, Sender.Id);
            if (!Husk) return false;
            Sources.Add(&Husk->Abilities());
        } else {
            Sources = {Reference(0), Reference(1)};
        }
        Target = Reference(2);
        Expected.Subject = Group.Subjects[2].Id;
        Expected.WrittenAt = Clock->GetWorldTime();
        Expected.MaxHealth = Expected.Health.Value = 10000.f;
        Expected.MaxShield = Expected.Shield.Value = 7.f;
        Target->SetNumericAttributeBase(FLife::GetMaxHealthAttribute(), Expected.MaxHealth);
        Target->SetNumericAttributeBase(FLife::GetHealthAttribute(), Expected.Health.Value);
        Target->SetNumericAttributeBase(FDefense::GetMaxShieldAttribute(), Expected.MaxShield);
        Target->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Expected.Shield.Value);
        Target->SetNumericAttributeBase(FDefense::GetIncomingDamageMultiplierAttribute(), Incoming);
        return true;
    }

    bool ApplyLive(FAutomationTestBase &Test, UMythicAbilitySystemComponent &Sender,
                   const UMythicStatusEffectDefinition &Status, float Duration, const MythicCombat::FHitRollKey &Key,
                   const FMythicStatusReaction *Reaction) {
        auto *Actor = Sender.GetOwnerActor();
        auto Input = Sender.MakeEffectContext();
        auto *Origin = FMythicGameplayEffectContext::ExtractEffectContext(Input);
        if (!Origin) return false;
        Origin->SourceActivationId = Key.IncidentId;
        Origin->SourceRolls = Key;
        TArray<FGameplayTag> Received;
        TMap<FGameplayTag, FDelegateHandle> Listeners;
        const auto Observe = [&](FGameplayTag Tag) {
            if (!Tag.IsValid() || Listeners.Contains(Tag)) return;
            Listeners.Add(Tag, Target->GenericGameplayEventCallbacks.FindOrAdd(Tag).AddLambda(
                [&](const FGameplayEventData *Event) { Received.Add(Event->EventTag); }));
        };
        Observe(TAG_Event_ApplyStatus);
        for (const auto &Rule : Status.Reactions) Observe(Rule.ReactionEventTag);
        ON_SCOPE_EXIT {
            for (const auto &Pair : Listeners) Target->GenericGameplayEventCallbacks.FindChecked(Pair.Key).Remove(Pair.Value);
        };
        if (!UMythicStatusRegistry::ApplyStatusEffect(Target, &Status, Actor, Actor, Duration, Input)) return false;
        TArray<FGameplayTag> Events;
        if (Reaction && Reaction->ReactionEventTag.IsValid()) Events.Add(Reaction->ReactionEventTag);
        if (!Reaction || !Reaction->bSuppressStatusApplication) Events.Add(TAG_Event_ApplyStatus);
        if (Events != Received) {
            const auto Name = [](FGameplayTag Tag) { return Tag.ToString(); };
            Test.AddError(FString::Printf(TEXT("%s (%s) grant %d received [%s] expected [%s] after [%s]"),
                *Status.StatusType.ToString(), *Status.GrantedStateTag.ToString(), Grants,
                *FString::JoinBy(Received, TEXT(", "), Name), *FString::JoinBy(Events, TEXT(", "), Name),
                *Target->GetOwnedGameplayTags().ToStringSimple()));
            return false;
        }
        return true;
    }

    void React(const FMythicStatusReaction &Reaction) {
        ++Reactions;
        if (!Reaction.bConsumeExistingStatus) return;
        for (int32 Slot = Expected.Statuses.Num() - 1; Slot >= 0; --Slot) {
            FGameplayTagContainer Tags;
            Specs[Slot].GetAllGrantedTags(Tags);
            if (Tags.HasTag(Reaction.RequiredTargetTag)) {
                Expected.Statuses.RemoveAt(Slot);
                Specs.RemoveAt(Slot);
                ++Consumed;
            }
        }
        for (int32 Slot = 0; Slot < Expected.Statuses.Num(); ++Slot) Expected.Statuses[Slot].PulseOrder = Slot;
    }

    bool Record(const FMythicEntityId &Id, const UMythicStatusEffectDefinition &Status, float Duration, double Elapsed,
                const MythicCombat::FHitRollKey &Key, const TSharedPtr<FMythicAbilityActionSource> &Data) {
        const auto *Effect = Status.EffectToApply.GetDefaultObject();
        auto Snapshot = MakeShared<FMythicAbilityActionSnapshot>();
        Snapshot->Source = Data;
        auto *Cause = new FMythicGameplayEffectContext();
        FGameplayEffectContextHandle Parent(Cause);
        Cause->ActionSnapshot = Snapshot;
        Cause->SourceRolls = Key;
        Cause->SourceActivationId = Key.IncidentId;
        auto *Child = new FMythicGameplayEffectContext();
        FGameplayEffectContextHandle Context(Child);
        Child->SetStatusDefinition(&Status);
        Context.AddSourceObject(&Status);
        Child->SourceRolls = Key;
        Child->SourceActivationId = Key.IncidentId;
        Child->DamageOrigin = GAS_HIT_PERIODIC;
        Child->StatusSource = Id;
        FGameplayEffectSpec Next(Effect, Context, 1.f);
        int32 Index = Expected.Statuses.IndexOfByPredicate([&](const FMythicStatusSpill &Row) {
            return Row.Source == Id && Row.Status == Status.StatusType;
        });
        const auto *Previous = Specs.IsValidIndex(Index) ? &Specs[Index] : nullptr;
        if (!UMythicStatusRegistry::ComposeMagnitudes(Next, Previous, Parent, Duration, nullptr)) return false;
        if (!Previous) {
            Index = Expected.Statuses.AddDefaulted();
            Specs.AddDefaulted();
        }
        auto &Row = Expected.Statuses[Index];
        Row.Source = Id;
        Row.Status = Status.StatusType;
        Row.GrantedState = Status.GrantedStateTag;
        Row.Activation = Key.IncidentId;
        Row.Rolls = Key;
        Row.Branch = Child->RollBranch;
        Row.PulseOrder = Index;
        Row.Incoming = Incoming;
        Row.Period = Next.GetPeriod();
        if (!Row.Stacks) Row.FirstPulse = Elapsed + Row.Period;
        ++Row.Stacks;
        if (Effect->GetStackLimitCount() > 0) Row.Stacks = FMath::Min(Row.Stacks, Effect->GetStackLimitCount());
        Next.SetStackCount(Row.Stacks);
        Row.Damage = Next.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
        Row.Remaining = Elapsed + Next.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, false, 0.f);
        Specs[Index] = MoveTemp(Next);
        return Row.Damage > 0.f && Row.Remaining > Row.FirstPulse;
    }

    bool Grant(FAutomationTestBase &Test, int32 SourceIndex, const UMythicStatusEffectDefinition &Status, float Duration, double Elapsed) {
        const auto &Id = Group.Subjects[SourceIndex].Id;
        auto *Sender = Sources[SourceIndex];
        const auto Action = FGuid(1, 2, 3, ++Grants);
        const MythicCombat::FHitRollKey Key{Action, static_cast<uint32>(SourceIndex)};
        const float Power = (SourceIndex + 1) * 12.f;
        Sender->SetNumericAttributeBase(FOffense::GetPowerAttribute(), Power);
        auto Data = MakeShared<FMythicAbilityActionSource>();
        Data->Stats.Add(FOffense::GetPowerAttribute(), Power);
        for (const auto &Attribute : UMythicStatusRegistry::ScalingAttributes()) {
            Data->Stats.Add(Attribute, Sender->GetNumericAttribute(Attribute));
        }
        FGameplayTagContainer State;
        for (const auto &Spec : Specs) Spec.GetAllGrantedTags(State);
        const auto *Reaction = Status.SelectReaction(State);
        if (!ApplyLive(Test, *Sender, Status, Duration, Key, Reaction)) return false;
        if (Reaction && Reaction->bSuppressStatusApplication) ++Suppressed;
        else if (!Record(Id, Status, Duration, Elapsed, Key, Data)) return false;
        if (Reaction) React(*Reaction);
        return true;
    }

    bool CheckGroups(FAutomationTestBase &Test, double Now) {
        TArray<FMythicStatusSpill> Actual;
        if (!Test.TestTrue(TEXT("Snapshot live effects"), UMythicStatusRegistry::CaptureGroups(*Target, Expected.WrittenAt + Now, Actual))) return false;
        if (!Test.TestEqual(TEXT("Surviving source groups"), Actual.Num(), Expected.Statuses.Num())) return false;
        for (const auto &Row : Expected.Statuses) {
            const auto *Live = Actual.FindByPredicate([&](const auto &Item) {
                return Item.Status == Row.Status && Item.Source == Row.Source;
            });
            if (!Test.TestNotNull(Row.Status.ToString(), Live)) return false;
            FGameplayTagContainer Granted;
            Specs[Row.PulseOrder].GetAllGrantedTags(Granted);
            if (!Test.TestTrue(TEXT("All status tags applied"), Target->HasAllMatchingGameplayTags(Granted))) return false;
            if (Live->Stacks != Row.Stacks || Live->Activation != Row.Activation || Live->Rolls != Row.Rolls
                || Live->Branch != Row.Branch || Live->PulseOrder != Row.PulseOrder || Live->bInhibited
                || !FMath::IsNearlyEqual(Live->Damage, Row.Damage) || !FMath::IsNearlyEqual(Live->Incoming, Row.Incoming)
                || !FMath::IsNearlyEqual(Live->Remaining, Row.Remaining - Now, UE_DOUBLE_KINDA_SMALL_NUMBER)
                || !FMath::IsNearlyEqual(Live->FirstPulse, Row.FirstPulse - Now, UE_DOUBLE_KINDA_SMALL_NUMBER)) {
                Test.AddError(FString::Printf(TEXT("%s group %d damage %g/%g incoming %g/%g copies %d/%d time %g/%g pulse %g/%g order %d"),
                    *Row.Status.ToString(), Row.PulseOrder, Live->Damage, Row.Damage, Live->Incoming, Row.Incoming, Live->Stacks,
                    Row.Stacks, Live->Remaining, Row.Remaining - Now, Live->FirstPulse, Row.FirstPulse - Now, Live->PulseOrder));
                return false;
            }
        }
        return true;
    }

    bool Arm(FAutomationTestBase &Test) {
        const auto &Definition = *Kinds[0];
        const float Period = Definition.EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f);
        if (!Grant(Test, 0, Definition, 3.25f * Period, 0.) || !CheckGroups(Test, 0.)) return false;
        const auto &Row = Expected.Statuses[0];
        Expected.Health.Value = 1.5f * Row.Damage * Row.Incoming;
        Expected.Shield.Value = 0.f;
        Target->SetNumericAttributeBase(FLife::GetHealthAttribute(), Expected.Health.Value);
        Target->SetNumericAttributeBase(FDefense::GetShieldAttribute(), Expected.Shield.Value);
        const auto Deadline = Expected.LethalDeadline();
        if (!Deadline || !Test.TestEqual(TEXT("Second pulse kills"), *Deadline, Expected.WrittenAt + 2. * Period)) return false;
        Clock->Restore(Expected.WrittenAt + Period, true);
        return Target->ExecuteDueStatusPulses() && !Target->HasMatchingGameplayTag(GAS_STATE_DEAD);
    }

    bool Finish(FAutomationTestBase &Test, bool bRemoveSource) {
        const bool bReused = Group.Living->FindHusk(Group.Subjects[1].Entity) != nullptr;
        const auto &Row = Expected.Statuses[0];
        const auto Deadline = Expected.LethalDeadline();
        if (!Deadline) return false;
        auto *Life = Target->GetOwnerActor()->FindComponentByClass<UMythicLifeComponent>();
        int32 Deaths = 0;
        int32 Kills = 0;
        FMythicDeathRecord Result;
        const auto Died = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
            Result = Death;
            ++Deaths;
        });
        auto &Events = Sources[0]->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL);
        const auto Killed = Events.AddLambda([&](const FGameplayEventData *) { ++Kills; });
        ON_SCOPE_EXIT {
            Life->OnDeathResolved.Remove(Died);
            if (IsValid(Sources[0])) Sources[0]->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).Remove(Killed);
        };
        if (bRemoveSource && !Sources[0]->GetOwnerActor()->Destroy()) return false;
        Clock->Restore(*Deadline, false);
        if (!Target->ExecuteDueStatusPulses()) return false;
        Clock->Restore(Expected.WrittenAt + Row.Remaining + Row.Period, false);
        Target->ExecuteDueStatusPulses();
        Test.AddInfo(FString::Printf(TEXT("EffectStudy method=fatal detached=%d reused=%d deaths=%d credit=%d events=%d victim=%d status=%d drift=%g hosts=%d"),
            bRemoveSource, bReused, Deaths, Result.KillerId == Row.Source, Kills, Result.VictimId == Expected.Subject,
            Result.Status == Row.Status, Result.WorldTime - *Deadline, Group.Living->NumActiveHusks()));
        return Test.TestEqual(TEXT("One death"), Deaths, 1)
            && Test.TestEqual(TEXT("Status cause"), Result.Status, Row.Status)
            && Test.TestTrue(TEXT("Authoritative victim"), Result.VictimId == Expected.Subject)
            && Test.TestTrue(TEXT("Authoritative source"), Result.KillerId == Row.Source)
            && Test.TestEqual(TEXT("Deadline"), Result.WorldTime, *Deadline, UE_DOUBLE_KINDA_SMALL_NUMBER)
            && Test.TestEqual(TEXT("Kill event delivered to a live source"), Kills, bRemoveSource || bReused ? 0 : 1);
    }

    bool Exercise(FAutomationTestBase &Test) {
        Clock->Restore(Expected.WrittenAt, true);
        double First = TNumericLimits<double>::Max();
        for (const auto *Definition : Kinds) {
            const float Period = Definition->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f);
            First = FMath::Min(First, static_cast<double>(Period));
            for (int32 Index = 0; Index < Sources.Num(); ++Index) {
                if (!Test.TestTrue(TEXT("Initial source"), Grant(Test, Index, *Definition, 3.25f * Period, 0.))) return false;
            }
        }
        if (!CheckGroups(Test, 0.)) return false;
        const double Offset = First * .375;
        Clock->Restore(Expected.WrittenAt + Offset, true);
        for (const auto *Definition : Kinds) {
            const auto *Effect = Definition->EffectToApply.GetDefaultObject();
            const float Duration = 4.25f * Effect->Period.GetValueAtLevel(1.f);
            for (int32 Index = 0; Index < Effect->GetStackLimitCount(); ++Index) {
                if (!Test.TestTrue(TEXT("Refresh"), Grant(Test, 0, *Definition, Duration, Offset))) return false;
            }
        }
        if (!CheckGroups(Test, Offset)) return false;
        double End = 0.;
        for (const auto &Row : Expected.Statuses) {
            for (double Due = Row.FirstPulse; Due <= Row.Remaining; Due += Row.Period) Scheduled.Add({Due, Row.PulseOrder});
            End = FMath::Max(End, Row.Remaining);
        }
        Scheduled.Sort([](const FPulse &A, const FPulse &B) { return A.At == B.At ? A.Slot < B.Slot : A.At < B.At; });
        bool bOrdered = true;
        const auto Hook = Target->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
            [&](UAbilitySystemComponent *, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
                if (!Scheduled.IsValidIndex(Delivered)) {
                    bOrdered = false;
                    return;
                }
                const auto &Row = Expected.Statuses[Scheduled[Delivered++].Slot];
                const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
                bOrdered &= Context && Context->StatusSource == Row.Source && Context->SourceActivationId == Row.Activation
                    && Context->GetStatusDefinition() && Context->GetStatusDefinition()->StatusType == Row.Status
                    && Context->ResolvedDamage.bAccepted && Context->SourceRolls == Row.Rolls;
                if (Context && Row.Source == Group.Subjects[0].Id && !Context->GetOriginalInstigator()) ++Detached;
            });
        ON_SCOPE_EXIT { Target->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(Hook); };
        const auto Advance = [&](double Delta) {
            Clock->Restore(Expected.WrittenAt + Delta, false);
            Target->ExecuteDueStatusPulses();
            const FMythicStatusProjection Projected(Expected, Delta);
            const float Life = Target->GetNumericAttribute(FLife::GetHealthAttribute());
            const float Shield = Target->GetNumericAttribute(FDefense::GetShieldAttribute());
            const int32 Due = Algo::CountIf(Scheduled, [&](const auto &Item) { return Item.At <= Delta; });
            const float Tolerance = UE_SMALL_NUMBER + FLT_EPSILON * Expected.MaxHealth * FMath::Max(1, Due);
            return Test.TestTrue(FString::Printf(TEXT("t=%g pulses %d/%d health %g/%g shield %g/%g order=%d"),
                Delta, Delivered, Due, Life, Projected.Health, Shield, Projected.Shield, bOrdered),
                bOrdered && Delivered == Due && FMath::IsNearlyEqual(Life, Projected.Health, Tolerance)
                && FMath::IsNearlyEqual(Shield, Projected.Shield, UE_KINDA_SMALL_NUMBER));
        };
        if (!Advance(First * 1.1)) return false;
        if (!Test.TestTrue(TEXT("Retire source"), Sources[0]->GetOwnerActor()->Destroy())) return false;
        if (!Advance(First * 3.1) || !Advance(End + First) || !Advance(End + First * 2.)) return false;
        FGameplayTagContainer Expired;
        for (const auto &Spec : Specs) Spec.GetAllGrantedTags(Expired);
        if (!Test.TestFalse(TEXT("All status tags expired"), Target->HasAnyMatchingGameplayTags(Expired))) return false;
        Test.AddInfo(FString::Printf(TEXT("EffectStudy method=status kinds=%d grants=%d reactions=%d consumed=%d suppressed=%d groups=%d pulses=%d detached=%d hosts=%d"),
            Kinds.Num(), Grants, Reactions, Consumed, Suppressed, Expected.Statuses.Num(), Delivered, Detached,
            Group.Living->NumActiveHusks()));
        return Test.TestTrue(TEXT("Damage retained attribution after its source left"), Detached > 0)
            && Test.TestEqual(TEXT("Mass comparison acquired no host"), Group.Living->NumActiveHusks(), 0);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassStatusReplay, "Mythic.GAS.MassExperiment.SourceStacks",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassStatusReplay::RunTest(const FString &) {
    MythicStatusStudy::FStatusReplay Trial;
    return TestTrue(TEXT("Periodic status definitions and identities"), Trial.Start())
        && TestTrue(TEXT("Compare grants, ordered pulses and expiry"), Trial.Exercise(*this));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassStatusCredit, "Mythic.GAS.MassExperiment.SourceCredit",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassStatusCredit::RunTest(const FString &) {
    bool bPassed = true;
    for (bool bRemove : {false, true}) {
        MythicStatusStudy::FStatusReplay Trial;
        bPassed &= TestTrue(TEXT("Compare lethal outcome"), Trial.Start() && Trial.Arm(*this) && Trial.Finish(*this, bRemove));
    }
    return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassStatusReuse, "Mythic.Arch.GAS.SourceOutlivesLease",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassStatusReuse::RunTest(const FString &) {
    auto Trial = MakeShared<MythicStatusStudy::FStatusReplay>();
    if (!TestTrue(TEXT("Source leases a host and applies a status"), Trial->Start(true) && Trial->Arm(*this))) return false;
    Trial->Group.Living->CancelHuskRequest(Trial->Group.Subjects[0].Entity);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Trial, Claimed = GFrameCounter] {
        if (GFrameCounter == Claimed) return false;
        auto &Group = Trial->Group;
        Group.Living->ServiceHusks(*Group.Manager, Trial->Clock->GetWorldTime());
        if (!TestNull(TEXT("Original host released"), Group.Living->FindHusk(Group.Subjects[0].Entity))) return true;
        const auto &Borrower = Group.Subjects[1];
        auto *Reused = Group.Living->ClaimHit(Borrower.Entity, Borrower.Id);
        if (!TestTrue(TEXT("Same ASC now belongs to someone else"), Reused && &Reused->Abilities() == Trial->Sources[0]
            && Reused->GetEntityId() == Borrower.Id)) return true;
        TestTrue(TEXT("Delayed kill belongs to the original source"), Trial->Finish(*this, false));
        TestNull(TEXT("Credit did not claim a host"), Group.Living->FindHusk(Group.Subjects[0].Entity));
        return true;
    }));
    return true;
}

#endif
