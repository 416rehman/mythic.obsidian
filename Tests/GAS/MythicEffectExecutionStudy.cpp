#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "GameplayEffectComponents/TargetTagRequirementsGameplayEffectComponent.h"
#include "MassAbilityLoadout.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityCheckpoint.h"
#include "MassAbilityEffectRuntime.h"
#include "MassAbilityReactionRuntime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"

namespace MythicEffectStudy {
struct FBuffAudit {
    struct FSample {
        float Amount;
        float AtLimit = 0.f;
    };

    const UMythicItemizationDataRegistrySubsystem& Registry;
    int32 Stages = 0;
    int32 NeedsClamp = 0;
    int32 Refreshed = 0;
    int32 Deferred = 0;

    bool Exercise(FAutomationTestBase& Test, UMythicAbilitySystemComponent& Reference, const UGameplayEffect& Effect,
                  FSample& Initial, const FSample* Refresh = nullptr) {
        float Amount = Initial.Amount;
        const auto& Modifier = Effect.Modifiers[0];
        const auto& Attribute = Modifier.Attribute;
        const auto* Template = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
        const float Default = Attribute.GetNumericValue(Template);
        const bool bCombine = Effect.GetStackingType() == EGameplayEffectStackingType::AggregateByTarget;
        const int32 Rounds = bCombine ? Effect.GetStackLimitCount() + 1 : 2;
        const FModifierTrial Trial{Effect, Modifier, Amount, 60.f};
        auto Native = Trial.MakeSpec(Reference.MakeEffectContext());
        using namespace UE::MassAbilities;
        FSustainedTrial Candidate;
        FText Error;
        if (!Candidate.Initialize(Error, Registry, Trial, 1, Rounds, [Default](int32) { return Default; })) {
            Test.AddError(Error.ToString());
            return false;
        }
        FMythicEffectProjection Imported;
        if (!Imported.Translate(Effect, Registry.GetStatRegistry(), Amount, Trial.Duration, Error)) {
            Test.AddError(Error.ToString());
            return false;
        }
        const auto Key = Imported.Values[FMythicEffectProjection::Recipient].Key;
        const auto During = Imported.Preview(0.f);
        const auto Expired = Imported.Preview(Trial.Duration);
        const auto* Preview = During.Results.Find(Key);
        const auto* Restored = Expired.Results.Find(Key);
        if (!During.bValid || !Expired.bValid || !Preview || !Restored || !FMath::IsNearlyEqual(*Restored, Default)) {
            Test.AddError(FString::Printf(TEXT("Check the active and expired preview for %s. %s %s"),
                *Effect.GetName(), *During.Error.ToString(), *Expired.Error.ToString()));
            return false;
        }
        auto& Subject = Candidate.Rows[0];
        const FParticipant Target{2, 1};
        TArray<FEffectHandle> Projected;
        TArray<FActiveGameplayEffectHandle> Handles;
        const auto Matches = [&](int32 Count) {
            if (!Test.TestEqual(TEXT("Resolved copies"), Subject.Stacks, Count)) return false;
            const float Raw = Default + Amount * (!bCombine || Effect.bFactorInStackCount ? Count : FMath::Min(Count, 1));
            const float Current = Subject.Receipt().Current;
            const float Actual = Reference.GetNumericAttribute(Attribute);
            const int32 Stacks = bCombine && !Handles.IsEmpty() ? Reference.GetCurrentStackCount(Handles.Last()) : Handles.Num();
            ++Stages;
            if (!FMath::IsNearlyEqual(Raw, Actual)) ++NeedsClamp;
            if (Stacks == Count && FMath::IsNearlyEqual(Current, Actual) && Reference.GetNumericAttributeBase(Attribute) == Default
                && Subject.Values[FSustainedTrial::Recipient].Base == Default) return true;
            Test.AddError(FString::Printf(TEXT("%s magnitude=%g expected=%g at %d copies, got %g at %d"),
                *Effect.GetName(), Amount, Current, Count, Actual, Stacks));
            return false;
        };

        if (!Matches(0)) return false;
        const int32 Copies = bCombine ? Effect.GetStackLimitCount() : Rounds;
        for (int32 Round = 1; Round <= Rounds; ++Round) {
            const bool bReplace = Refresh && Round > Copies;
            if (bReplace) {
                Amount = Refresh->Amount;
                Native.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
                if (!Candidate.SetMagnitude(Amount)) return false;
            }
            const auto Handle = Reference.ApplyGameplayEffectSpecToSelf(Native);
            if (!Test.TestTrue(TEXT("A duration grant produced a valid handle"), Handle.IsValid())) return false;
            if (!Candidate.Grant(Subject, {0, {1, 1}, Target, uint64(Round)})) return false;
            if (!bCombine || Handles.IsEmpty()) {
                Handles.Add(Handle);
                Projected.Add(Subject.Handle);
            } else if (!Test.TestTrue(TEXT("Both aggregates retained their handles"),
                Handles[0] == Handle && Projected[0] == Subject.Handle)) return false;
            if (Round == 1 && !Test.TestTrue(TEXT("Editor preview agrees with the first live application"),
                    FMath::IsNearlyEqual(*Preview, Reference.GetNumericAttribute(Attribute)))) return false;
            if (bReplace) {
                const auto* Live = Reference.GetActiveGameplayEffect(Handle);
                const float Value = Reference.GetNumericAttribute(Attribute);
                const float Applied = Subject.Receipt().Current;
                const float Expected = Amount * (Effect.bFactorInStackCount ? Copies : 1);
                if (!Test.TestTrue(TEXT("The accepted refresh changes the spec at the same count"),
                        Live && Reference.GetCurrentStackCount(Handle) == Copies && Subject.Stacks == Copies
                        && FMath::IsNearlyEqual(Live->Spec.GetModifierMagnitude(0), Expected))
                    || !Test.TestEqual(TEXT("Mass uses the new per-stack amount immediately"), Applied, Refresh->AtLimit)
                    || !Test.TestEqual(TEXT("GAS retains the previous attribute until a stack changes"), Value, Initial.AtLimit)) return false;
                ++Refreshed;
                if (!FMath::IsNearlyEqual(Applied, Value)) ++Deferred;
                Test.AddInfo(FString::Printf(TEXT("StackRefresh %s stacks=%d from=%g to=%g GAS=%g Mass=%g"),
                    *Effect.GetName(), Copies, Initial.Amount, Amount, Value, Applied));
            } else {
                if (!Matches(FMath::Min(Round, Copies))) return false;
                if (Round == Copies) Initial.AtLimit = Subject.Receipt().Current;
            }
        }
        for (int32 Left = Copies - 1; Left >= 0; --Left) {
            Reference.RemoveActiveGameplayEffect(Handles.Last(), 1);
            if (!Candidate.Runtime.Remove(Projected.Last(), 1) || !Candidate.Resolve(Subject, Target)) return false;
            if (!bCombine || Left == 0) {
                Handles.Pop(EAllowShrinking::No);
                Projected.Pop(EAllowShrinking::No);
            }
            if (!Matches(Left)) return false;
        }
        return true;
    }
};

// A fact can reach the same grant by two routes. Another hit in the incident is a new cause.
struct FDelivery {
    MythicCombat::FHitRollKey Cause;
    int32 Grant;
    UE::MassAbilities::FParticipant Recipient;
    FGameplayTag Tag;
    UE::MassAbilities::FReactionCause Parent;
};

struct FLineageGrant : FMythicTriggerSpec {
    TSubclassOf<UGameplayEffect> EffectToApply;
    FGameplayTag MagnitudeParameter = GAS_SETBYCALLER_GENERIC;
    float Magnitude = 0.f;
};

bool ReplayRing(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Stats,
    TConstArrayView<FLineageGrant> Grants, FGuid Incident) {
    using namespace UE::MassAbilities;
    if (!Group.Create(Grants.Num(), 0) || !Group.CheckRecipients(Test)) return false;
    const auto& First = Grants[0];
    const auto& Buff = *First.EffectToApply.GetDefaultObject();
    const FModifierTrial Trial{Buff, Buff.Modifiers[0], First.Magnitude, First.Duration, true};
    FSustainedTrial Effects;
    FText Error;
    if (!Effects.Initialize(Error, Stats, Trial, Grants.Num(), Grants.Num(),
        [&](int32 Index) { return Group.Subjects[Index].Base; }, First.TriggerEvent)) {
        Test.AddError(Error.ToString());
        return false;
    }
    FReactionRuntime Runtime{Effects.Program};
    Runtime.Reserve(Grants.Num(), 1);
    FMassReactionSpec Rule;
    Rule.Listen = First.TriggerEvent;
    Rule.Response = First.TriggerEvent;
    Rule.Magnitude.Value = First.MagnitudeParameter;
    Rule.Duration.Value = First.DurationParameter;
    Rule.EveryNth = First.EveryNthEvent;
    Rule.Chance.Fixed = First.Chance;
    Rule.Cooldown.Fixed = First.InternalCooldown;
    const int32 Definition = Runtime.Define(Rule, Error);
    if (Definition == INDEX_NONE) {
        Test.AddError(Error.ToString());
        return false;
    }
    for (int32 Index = 0; Index < Grants.Num(); ++Index) {
        auto Row = Effects.View(Effects.Rows[Index]);
        if (!Effects.Program.SetBase(Row, Rule.Magnitude.Value, Grants[Index].Magnitude, Effects.Work)
            || !Runtime.Give(Participant(Group, Index), Incident, Definition).Handle.IsValid()) return false;
    }

    TArray<FDelivery> Pending;
    Pending.Add({{Incident, 0}, 0, Participant(Group, 0), First.TriggerEvent});
    Pending.Add({{Incident, 1}, 0, Participant(Group, 0), First.TriggerEvent});
    const int32 Causes = Pending.Num();
    FReactionBatch Batch;
    Batch.Reserve(Grants.Num() * Causes, Grants.Num() * Causes);
    const auto Bytes = Batch.GetAllocatedSize() + Runtime.GetWorkingSize();
    int32 Replays = 0;
    int32 Applied = 0;
    for (int32 Cursor = 0; Cursor < Pending.Num(); ++Cursor) {
        const FDelivery Step = Pending[Cursor];
        const int32 Index = Step.Grant;
        if (!Group.Matches(Index) || Participant(Group, Index) != Step.Recipient) return false;
        auto& Row = Effects.Rows[Index];
        const FReactionEvent Input{Step.Recipient, {}, Step.Tag, Step.Cause.HitIndex, FTimespan::Zero(), 0.f, Step.Parent};
        const auto Result = Runtime.Dispatch(Batch, Input, {}, Effects.View(Row).Values, {},
            [&](const FReactionGrant&, uint64) { return MythicCombat::FHitRolls(Step.Cause).Roll(MythicCombat::ERollLane::Trigger); },
            [&](const FReactionResponse& Response) {
                if (Response.Target != Step.Recipient || Response.Magnitude != Grants[Index].Magnitude
                    || Response.Duration != Grants[Index].Duration
                    || !Effects.Grant(Row, Effects.Runtime.RequestFor(Response, Response.Target, uint64(Applied) + 1))) return false;
                Group.Ledger[Index] = Row.Receipt();
                ++Applied;
                const int32 Next = (Index + 1) % Grants.Num();
                Pending.Add({Step.Cause, Next, Participant(Group, Next), Response.Tag, Response.Cause});
                return true;
            });
        if (Result == EDelivery::Replay) ++Replays;
        else if (Result != EDelivery::Applied) return false;
    }
    for (int32 Index = 0; Index < Grants.Num(); ++Index) {
        const auto& Receipt = Group.Ledger[Index];
        if (!Test.TestTrue(TEXT("Independent facts reach each identity once"), Receipt.Stacks == Causes
            && Receipt.Current == Group.Subjects[Index].Base + Causes * Grants[Index].Magnitude)) return false;
    }
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=ring grants=%d facts=%d applied=%d suppressed_replays=%d hosts=%d reaction_bytes=%llu"),
        Grants.Num(), Causes, Applied, Replays, Group.Living->NumActiveHusks(), uint64(Bytes)));
    return Test.TestEqual(TEXT("One replay per fact on return"), Replays, Causes)
        && Test.TestEqual(TEXT("Each admission produced an effect"), Applied, Batch.NumEvents())
        && Test.TestEqual(TEXT("Preallocated reaction storage"), Batch.GetAllocatedSize() + Runtime.GetWorkingSize(), Bytes)
        && Test.TestEqual(TEXT("No host used to evaluate the ring"), Group.Living->NumActiveHusks(), 0);
}

struct FTrackedTrial {
    UE::MassAbilities::FActiveEffects Active;
    TArray<UE::MassAbilities::FEffectHandle> Handles;
    UE::MassAbilities::FEffectSpec Request;

    SIZE_T GetWorkingSize() const {
        return Active.GetWorkingSize() + Handles.GetAllocatedSize();
    }

    bool Initialize(const FModifierTrial& Trial, int32 Count) {
        Active.Reserve(Count);
        Handles.SetNum(Count);
        Request.Definition = Active.Define(MythicEffectTranslation::LifetimeOf(Trial.Effect));
        Request.Source = {1, 1};
        Request.Duration = FTimespan::FromSeconds(Trial.Duration);
        return Request.Definition != INDEX_NONE;
    }

    void Apply(FCohort& Group, const FModifierTrial& Trial) {
        using namespace UE::MassAbilities;
        auto Shared = Trial.MakeSpec({});
        Shared.CalculateModifierMagnitudes();
        ++Request.Context;
        for (int32 Index = 0; Index < Handles.Num(); ++Index) {
            if (!Group.Matches(Index)) continue;
            Request.Target = Participant(Group, Index);
            FEffectEvent Event;
            if (Active.Apply(Request, Event) != EApplyResult::Accepted) {
                Group.Ledger[Index] = {};
                continue;
            }
            Handles[Index] = Event.Effect.Handle;
            const int32 Stacks = Event.Effect.Spec.Stacks;
            Shared.SetStackCount(Stacks);
            const float Base = Group.Subjects[Index].Base;
            const float Current = FAggregator::StaticExecModOnBaseValue(Base, Trial.Modifier.ModifierOp, Shared.GetModifierMagnitude(0));
            Group.Ledger[Index] = {Current, Stacks};
        }
    }

    void Remove(FCohort& Group) {
        for (int32 Index = 0; Index < Handles.Num(); ++Index) {
            UE::MassAbilities::FEffectEvent Event;
            if (Group.Matches(Index) && Active.Remove(Handles[Index], Event)
                && Event.Effect.Spec.Target == Participant(Group, Index) && Event.Effect.Spec.Context == Request.Context)
                Group.Ledger[Index] = {Group.Subjects[Index].Base, 0};
        }
    }
};

struct FPeriodicRow {
    FSustainedTrial Values;
    UE::MassAbilities::FActiveEffect Current;
    FGuid Activation;
    int32 Pulses = 0;

    float Health() const { return Values.Rows[0].Receipt().Current; }

    bool Resolve(UE::MassAbilities::EEffectChange Expected) {
        using namespace UE::MassAbilities;
        auto& Runtime = Values.Runtime;
        FEffectDelivery Event;
        if (!Runtime.Poll(Runtime.GetTime(), Event) || Event.Get().Change != Expected || !Values.Resolve(Values.Rows[0], Event))
            return false;
        Current = Event.Get().Effect;
        if (Expected == EEffectChange::Removed) Current = {};
        return true;
    }

    bool Advance(FTimespan Through) {
        using namespace UE::MassAbilities;
        FEffectDelivery Event;
        while (Values.Runtime.Poll(Through, Event)) {
            const auto& Update = Event.Get();
            if (Update.Effect.Handle != Current.Handle || Update.Effect.Spec.Source != Current.Spec.Source
                || Update.Effect.Spec.Context != Current.Spec.Context || Update.Effect.Spec.Stacks != Current.Spec.Stacks
                || !Values.Resolve(Values.Rows[0], Event)) return false;
            if (Update.Change == EEffectChange::Expired) Current = {};
            else if (Update.Change == EEffectChange::Executed && Update.Effect.Inhibition.IsActive()) ++Pulses;
            else return false;
        }
        return true;
    }

    bool Reload(const FCohort& Group, const UGameplayEffect& Definition) {
        using namespace UE::MassAbilities;
        const auto Before = Current;
        const auto Rule = FGuid::NewDeterministicGuid(Definition.GetPathName());
        FEffectReferences From;
        TMap<FMythicEntityId, FGuid> Addresses;
        if (!From.Define(0, Rule, 1) || !From.Context(Before.Spec.Context, Activation)) return false;
        for (int32 I = 0; I < Group.Subjects.Num(); ++I) {
            const auto Address = FGuid::NewGuid();
            if (!Group.Matches(I) || !From.Subject(Participant(Group, I), Address)) return false;
            Addresses.Add(Group.Subjects[I].Id, Address);
        }

        auto& Runtime = Values.Runtime;
        FMassEffectCheckpoint Saved;
        FText Error;
        if (!Runtime.WriteCheckpoint(From, Saved, Error) || Saved.Groups.Num() != 1
            || Saved.Groups[0].Captures.Num() != 1 || Saved.Groups[0].Context != Activation
            || !Runtime.Remove(Before.Handle) || !Resolve(EEffectChange::Removed)) return false;

        FEffectReferences To;
        const auto NewContext = Before.Spec.Context + 1;
        if (!To.Define(0, Rule, 1) || !To.Context(NewContext, Activation)) return false;
        for (int32 I = Group.Subjects.Num() - 1; I >= 0; --I) {
            const auto* Address = Addresses.Find(Group.Subjects[I].Id);
            if (!Address || !Group.Matches(I) || !To.Subject(Participant(Group, I), *Address)) return false;
        }
        if (!Runtime.ReadCheckpoint(To, Saved, Error) || !Resolve(EEffectChange::Restored)) return false;
        return Before.Handle != Current.Handle && Before.Spec.Source == Current.Spec.Source
            && Before.Spec.Target == Current.Spec.Target && Current.Spec.Context == NewContext
            && Before.Inhibition.bPaused == Current.Inhibition.bPaused;
    }
};

// A test world must not consume the timer manager's tick before the comparison steps it.
class FStackExpiryStudy final : public IAutomationLatentCommand {
    static constexpr float Interval = 1.f;
    static constexpr float Amount = 2.5f;

    FAutomationTestBase& Test;
    FStatCohort Group;
    FSustainedTrial Candidate;
    const float Initial;
    FActiveGameplayEffectHandle Handle;
    UMythicAbilitySystemComponent* Reference = nullptr;
    int32 Limit = 0;
    int32 Step = 0;
    float Base = 0.f;

    bool Start(const UMythicItemizationDataRegistrySubsystem& Stats) {
        using namespace UE::MassAbilities;
        auto* Class = LoadClass<UGameplayEffect>(nullptr, PowerStack);
        if (!Class || !Group.Create(3, 0)) return false;
        const auto& Def = *Class->GetDefaultObject<UGameplayEffect>();
        Limit = Def.GetStackLimitCount();
        if (!HasSharedModifier(Def) || Limit <= 0 || !Def.bFactorInStackCount
            || Def.GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::RemoveSingleStackAndRefreshDuration) return false;

        UseStudyClock(*Group.Fixture.World, 2.f * Interval);
        Reference = Group.Fixture.Combatant();
        Base = Reference->GetNumericAttribute(Def.Modifiers[0].Attribute);
        auto* First = Group.Fixture.Combatant();
        auto* Last = Group.Fixture.Combatant();
        const FModifierTrial Strong{Def, Def.Modifiers[0], Amount, Interval};
        FText Error;
        if (!Candidate.Initialize(Error, Stats, Strong, 1, 1, [this](int32) { return Base; })) {
            Test.AddError(Error.ToString());
            return false;
        }
        for (int32 I = 0; I <= Limit; ++I) {
            const bool bOverflow = I == Limit;
            auto* Source = bOverflow ? Last : First;
            const int32 Index = bOverflow ? 2 : 1;
            auto Context = Source->MakeEffectContext();
            auto* Data = FMythicGameplayEffectContext::ExtractEffectContext(Context);
            if (!Data) return false;
            Data->StatusSource = Group.Subjects[Index].Id;
            const FModifierTrial Trial{Def, Def.Modifiers[0], bOverflow ? Amount : Initial, Interval};
            Handle = Source->ApplyGameplayEffectSpecToTarget(Trial.MakeSpec(Context), Reference);
            if (!Handle.IsValid() || !Candidate.SetMagnitude(Trial.Magnitude)) return false;
            const FEffectRequest Request{0, Participant(Group, Index), Participant(Group, 0), uint64(I)};
            if (!Candidate.Grant(Candidate.Rows[0], Request)) return false;
        }
        return true;
    }

    bool Matches() {
        using namespace UE::MassAbilities;
        if (Step) {
            // Cross the timer boundary by one frame. The logical deadline stays exact.
            StepClock(*Group.Fixture.World, Interval + 1.f / 60.f);
            FEffectDelivery Event;
            const auto At = FTimespan::FromSeconds(Interval * Step);
            const auto Expected = Step == Limit ? EEffectChange::Expired : EEffectChange::Reduced;
            if (!Candidate.Runtime.Poll(At, Event)) return false;
            const auto& Update = Event.Get();
            if (Update.Change != Expected || Update.Time != At
                || Update.Effect.Spec.Source != Participant(Group, 2) || Update.Effect.Spec.Context != uint64(Limit)
                || Update.Effect.Spec.Target != Participant(Group, 0) || Update.PreviousStacks != Limit - Step + 1
                || !Candidate.Resolve(Candidate.Rows[0], Event) || Candidate.Runtime.Poll(At, Event)) return false;
        }

        const auto* Live = Reference->GetActiveGameplayEffect(Handle);
        const auto Receipt = Candidate.Rows[0].Receipt();
        const int32 Stacks = Receipt.Stacks;
        const float Projection = Receipt.Current;
        const auto* Credit = Live ? FMythicGameplayEffectContext::ExtractEffectContext(Live->Spec.GetContext()) : nullptr;
        const float Power = Reference->GetNumericAttribute(UMythicAttributeSet_Offense::GetPowerAttribute());
        const int32 Actual = Reference->GetCurrentStackCount(Handle);
        const bool bCredit = Stacks ? Credit && Credit->StatusSource == Group.Subjects[2].Id : !Live;
        const bool bCurrent = Group.Matches(0) && Group.Matches(2);
        const float Expected = Base + Stacks * Amount;
        // GAS changes the spec at overflow but refreshes its aggregator only when the count changes.
        const float Cached = Step ? Expected : Base + Stacks * Initial;
        const float Applied = Live ? Base + Live->Spec.GetModifierMagnitude(0) : Base;
        if (bCurrent && bCredit && Stacks == Limit - Step && Actual == Stacks && Projection == Expected
            && Applied == Expected && Power == Cached) {
            if (Step <= 1) Test.AddInfo(FString::Printf(TEXT("EffectStudy method=overflow initial=%g step=%d attribute=%g spec=%g projected=%g"),
                Initial, Step, Power, Applied, Projection));
            return true;
        }
        Test.AddError(FString::Printf(TEXT("Power %g/%g projected %g/%g spec %g stacks %d/%d step %d current %d credit %d"),
            Power, Cached, Projection, Expected, Applied, Actual, Stacks, Step, bCurrent, bCredit));
        return false;
    }

public:
    FStackExpiryStudy(FAutomationTestBase& InTest, bool bStronger) : Test(InTest), Initial(bStronger ? Amount / 2 : Amount) {}

    bool Update() override {
        if (!Step) {
            const auto* Registry = Group.Stats();
            if (!Registry) return Group.TimedOut(Test);
            if (!Test.TestTrue(TEXT("Power effect accepted a new source at overflow"), Start(*Registry))) return true;
        }
        if (!Test.TestTrue(FString::Printf(TEXT("Power, count, deadline and source at interval %d"), Step), Matches())) return true;
        if (Step++ < Limit) return false;
        Test.TestEqual(TEXT("No Mass host acquired"), Group.Living->NumActiveHusks(), 0);
        Test.AddInfo(FString::Printf(TEXT("EffectStudy method=decay stages=%d applications=%d"), Step, Limit + 1));
        return true;
    }
};

class FPeriodicStudy final : public IAutomationLatentCommand {
    enum class EStep { None, Pause, Load, Resume, Remove };
    struct FStep {
        float Time;
        int32 Source = 0;
        float Amount = 0.f;
        EStep Action = EStep::None;
    };

    // Times are multiples of the shipped period. One late frame crosses two pulses.
    static constexpr FStep Steps[] = {
        {0.f, 1, 1.f}, {.17f}, {1.07f}, {1.51f, 2, 2.f}, {1.78f}, {2.62f},
        {2.91f, 1, .5f}, {3.17f}, {3.35f, 2, 1.5f}, {3.7f, 0, 0, EStep::Load}, {6.10f}, {6.48f},
        {6.7f, 1, 2.f}, {6.83f}, {7.81f, 0, 0, EStep::Remove}, {9.56f},
        {10.1f, 2, 1.f}, {10.35f, 0, 0, EStep::Pause}, {11.37f, 0, 0, EStep::Load},
        {11.62f, 0, 0, EStep::Resume}, {11.9f}, {12.73f}, {13.29f}
    };

    FAutomationTestBase& Test;
    FStatCohort Group;
    FPeriodicRow Candidate;
    const UGameplayEffect* Effect = nullptr;
    UMythicAbilitySystemComponent* Reference = nullptr;
    TArray<UMythicAbilitySystemComponent*> Sources;
    FActiveGameplayEffectHandle Handle;
    FDelegateHandle Listener;
    double Interval = 0.;
    float Duration = 0.f;
    int32 Count = 0;
    int32 Frame = 0;
    bool bAttributed = true;

    bool Start(const UMythicItemizationDataRegistrySubsystem& Registry) {
        if (!Group.Create(3, 0)) return false;
        auto* Class = LoadClass<UGameplayEffect>(nullptr, PeriodicHeal);
        if (!Class) return false;
        Effect = Class->GetDefaultObject<UGameplayEffect>();
        Interval = Effect->Period.GetValueAtLevel(1.f);
        if (!(Interval > 0.) || Effect->Modifiers.Num() != 1 || Effect->GetGrantedTags().IsEmpty()
            || Effect->Modifiers[0].Attribute != UMythicAttributeSet_Life::GetHealingAttribute()
            || Effect->GetStackingType() != EGameplayEffectStackingType::AggregateByTarget
            || Effect->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack
            || Effect->StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::ResetOnSuccessfulApplication
            || Effect->StackDurationRefreshPolicy != EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication) return false;
        Duration = 3.f * Interval;
        const FModifierTrial Trial{*Effect, Effect->Modifiers[0], Steps[0].Amount, Duration};
        FText Error;
        if (!Candidate.Values.Initialize(Error, Registry, Trial, 1, 1, [](int32) { return 1.f; })) {
            Test.AddError(Error.ToString());
            return false;
        }
        Reference = Group.Fixture.Combatant();
        // A numeric reference has no presentation target for the particle cue.
        Reference->bSuppressGameplayCues = true;
        UMythicAttributeSet_Life::SeedHealth(*Reference, Candidate.Health());
        Sources = {Group.Fixture.Combatant(), Group.Fixture.Combatant()};
        Listener = Reference->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
            [this](UAbilitySystemComponent* Source, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Applied) {
                const auto* Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
                const int32 Index = Sources.IndexOfByKey(Source);
                const auto& Current = Candidate.Current.Spec;
                bAttributed &= Index != INDEX_NONE && Applied == Handle && Context && Group.Matches(Index + 1)
                    && Context->StatusSource == Group.Subjects[Index + 1].Id && Context->SourceActivationId == Candidate.Activation
                    && Participant(Group, Index + 1) == Current.Source && Spec.GetStackCount() == Current.Stacks;
                ++Count;
            });
        UseStudyClock(*Group.Fixture.World, 4.f * Interval);
        return true;
    }

    bool Step(const FStep& Item) {
        using namespace UE::MassAbilities;
        const double Time = Item.Time * Interval;
        if (Frame > 0) {
            const float Delta = Time - Steps[Frame - 1].Time * Interval;
            StepClock(*Group.Fixture.World, Delta);
            if (!Candidate.Advance(FTimespan::FromSeconds(Time))) return false;
        }
        if (!Matches()) return false;
        auto& Current = Candidate.Current;
        auto& Values = Candidate.Values;
        if (Item.Action == EStep::Remove) {
            if (!Reference->RemoveActiveGameplayEffect(Handle) || !Values.Runtime.Remove(Current.Handle)
                || !Candidate.Resolve(EEffectChange::Removed)) return false;
        } else if (Item.Action == EStep::Load) {
            if (!Candidate.Reload(Group, *Effect)) return false;
        } else if (Item.Action == EStep::Pause || Item.Action == EStep::Resume) {
            const bool bPause = Item.Action == EStep::Pause;
            Handle = Reference->SetActiveGameplayEffectInhibit(MoveTemp(Handle), bPause, false);
            if (!Handle.IsValid() || !Values.Runtime.Pause(Current.Handle, bPause)
                || !Candidate.Resolve(bPause ? EEffectChange::Inhibited : EEffectChange::Resumed)) return false;
        } else if (Item.Source > 0) {
            auto* Source = Sources[Item.Source - 1];
            auto Context = Source->MakeEffectContext();
            auto* Data = FMythicGameplayEffectContext::ExtractEffectContext(Context);
            if (!Data || !Group.Matches(Item.Source)) return false;
            Data->StatusSource = Group.Subjects[Item.Source].Id;
            Data->SourceActivationId = FGuid::NewGuid();
            const FEffectRequest Request{0, Participant(Group, Item.Source), Participant(Group, 0), uint64(Frame) + 1};
            const auto Expected = Current.Handle.IsValid() ? EEffectChange::Reapplied : EEffectChange::Applied;
            if (!Values.SetMagnitude(Item.Amount)
                || Values.Runtime.Apply(Request, Values.View(Values.Source).Values) != EEffectResult::Applied
                || !Candidate.Resolve(Expected) || Current.Spec.Source != Request.Source || Current.Spec.Context != Request.Context)
                return false;
            Candidate.Activation = Data->SourceActivationId;
            const FModifierTrial Trial{*Effect, Effect->Modifiers[0], Item.Amount, Duration};
            Handle = Source->ApplyGameplayEffectSpecToTarget(Trial.MakeSpec(Context), Reference);
            if (!Handle.IsValid()) return false;
        } else return true;
        return Matches();
    }

    bool Matches() {
        const float Health = Reference->GetSet<UMythicAttributeSet_Life>()->GetHealth();
        const int32 Stacks = Handle.IsValid() ? Reference->GetCurrentStackCount(Handle) : 0;
        const auto& Tags = Effect->GetGrantedTags();
        const int32 Projected = Candidate.Current.Handle.IsValid() ? Candidate.Current.Spec.Stacks : 0;
        const bool bGranted = Projected && Candidate.Current.Inhibition.IsActive();
        FGameplayTagContainer Granted;
        Candidate.Values.Runtime.AppendTags(Participant(Group, 0), Granted);
        const bool bTagsMatch = bGranted ? Granted.HasAllExact(Tags) && Reference->HasAllMatchingGameplayTags(Tags)
            : Granted.IsEmpty() && !Reference->HasAnyMatchingGameplayTags(Tags);
        if (Group.Matches(0) && bAttributed && bTagsMatch && Stacks == Projected && Count == Candidate.Pulses
            && FMath::IsNearlyEqual(Health, Candidate.Health())) return true;
        Test.AddError(FString::Printf(TEXT("Step %d, health=%g/%g pulses=%d/%d stacks=%d/%d tags=%d source=%d"),
            Frame, Health, Candidate.Health(), Count, Candidate.Pulses, Stacks, Projected, bTagsMatch, bAttributed));
        return false;
    }

public:
    explicit FPeriodicStudy(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (!Frame) {
            const auto* Registry = Group.Stats();
            if (!Registry) return Group.TimedOut(Test);
            if (!Test.TestTrue(TEXT("Shipped periodic effect and Mass identities"), Start(*Registry))) return true;
        }
        const bool bPassed = Test.TestTrue(TEXT("Periodic reference and scheduled result"), Step(Steps[Frame]));
        if (bPassed && ++Frame < UE_ARRAY_COUNT(Steps)) return false;
        Reference->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(Listener);
        if (bPassed) {
            Test.TestEqual(TEXT("No Mass host acquired"), Group.Living->NumActiveHusks(), 0);
            Test.AddInfo(FString::Printf(TEXT("EffectStudy method=periodic steps=%d pulses=%d health=%g immediate=%d"),
                Frame, Count, Candidate.Health(), Effect->bExecutePeriodicEffectOnApplication));
        }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassEffectStackTest, "Mythic.GAS.MassExperiment.StackedModifiers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace MythicEffectStudy {
struct FRecipientTrial {
    TArray<TUniquePtr<FSustainedTrial>> Parts;
    TArray<UE::MassAbilities::FParticipant> Targets;
    uint64 Context = 0;
    SIZE_T Reserved = 0;
    double ValidationMs = 0.;

    int32 Start(int32 Part, int32 Count) const { return int32(int64(Part) * Count / Parts.Num()); }

    SIZE_T GetWorkingSize() const {
        SIZE_T Total = Targets.GetAllocatedSize() + Parts.GetAllocatedSize();
        for (const auto& Part : Parts) Total += sizeof(FSustainedTrial) + Part->GetWorkingSize();
        return Total;
    }

    bool Initialize(FAutomationTestBase& Test, const UMythicItemizationDataRegistrySubsystem& Registry,
                    const FModifierTrial& Trial, const FCohort& Group, int32 Partitions, bool bValidateAhead) {
        const double Begin = FPlatformTime::Seconds();
        const int32 Count = Group.Subjects.Num();
        if (bValidateAhead) Targets.SetNum(Count);
        Parts.SetNum(FMath::Min(Partitions, Count));
        for (int32 I = 0; I < Parts.Num(); ++I) {
            const int32 First = Start(I, Count);
            const int32 Size = Start(I + 1, Count) - First;
            auto& Part = Parts[I];
            Part = MakeUnique<FSustainedTrial>();
            FText Error;
            if (!Part->Initialize(Error, Registry, Trial, Size, Size, [&](int32 J) { return Group.Subjects[First + J].Base; })) {
                Test.AddError(Error.ToString());
                return false;
            }
        }
        Reserved = GetWorkingSize();
        Test.AddInfo(FString::Printf(TEXT("EffectStudy partitions=%d prepared=%d working_bytes=%llu setup_ms=%.5f held=%d"),
            Parts.Num(), bValidateAhead, uint64(Reserved), (FPlatformTime::Seconds() - Begin) * 1000., Group.Living->NumActiveHusks()));
        return true;
    }

    bool Released() const {
        for (const auto& Part : Parts) if (Part->Runtime.Num()) return false;
        return GetWorkingSize() == Reserved;
    }

    void Run(FCohort& Group, bool bRemove) {
        using namespace UE::MassAbilities;
        // The test world is paused. No other processor writes identities during the synchronous read.
        const auto Processing = Group.Manager->NewProcessingScope();
        const int32 Count = Group.Subjects.Num();
        const auto Validate = [&](int32 Id) { return Group.Matches(Id) ? Participant(Group, Id) : FParticipant{}; };
        if (!Targets.IsEmpty()) {
            const double Begin = FPlatformTime::Seconds();
            for (int32 Id = 0; Id < Count; ++Id) Targets[Id] = Validate(Id);
            ValidationMs += (FPlatformTime::Seconds() - Begin) * 1000.;
        }
        const auto Process = [&](int32 Index) {
            const int32 First = Start(Index, Count);
            auto& Part = *Parts[Index];
            for (int32 I = 0; I < Part.Rows.Num(); ++I) {
                auto& Row = Part.Rows[I];
                const int32 Id = First + I;
                const auto Target = Targets.IsEmpty() ? Validate(Id) : Targets[Id];
                const bool bComplete = Target.IsValid() && (bRemove
                    ? Part.Runtime.Remove(Row.Handle) && Part.Resolve(Row, Target)
                    : Part.Grant(Row, {0, {1, 1}, Target, Context + Id + 1}));
                Group.Ledger[Id] = bComplete ? Row.Receipt() : FReceipt{};
            }
        };
        if (Parts.Num() == 1) Process(0);
        else ParallelFor(TEXT("MythicStackedRecipients"), Parts.Num(), 1, Process);
        if (!bRemove) Context += Count;
    }
};

TOptional<FModifierTrial> LoadStackTrial(FAutomationTestBase& Test) {
    auto* Class = LoadClass<UGameplayEffect>(nullptr, PowerStack);
    if (!Test.TestNotNull(TEXT("The shipped stacking buff loads"), Class)) return {};
    const UGameplayEffect& Def = *Class->GetDefaultObject<UGameplayEffect>();
    if (!Test.TestTrue(TEXT("Shared caller magnitude with target stacking"), HasSharedModifier(Def)
        && Def.GetStackingType() == EGameplayEffectStackingType::AggregateByTarget
        && Def.Modifiers[0].Attribute == UMythicAttributeSet_Offense::GetPowerAttribute())) return {};
    return FModifierTrial{Def, Def.Modifiers[0], 2.5f, 60.f};
}

bool CheckWorkerIdentities(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Registry) {
    const auto Trial = LoadStackTrial(Test);
    if (!Trial || !Group.Create(2, 0)) return false;
    auto& Pending = Group.Subjects[0];
    const auto Before = Pending;
    const auto Original = Participant(Group, 0);
    MythicNpcSpawner::ReleaseAgents(*Group.Manager, MakeArrayView(&Pending.Entity, 1));
    Group.Manager->DestroyEntity(Pending.Entity);
    const auto NewEntity = MythicTestIdentity::SpawnNpc(*Group.Living, MythicTestIdentity::GuardRole(),
        MythicTestIdentity::CivicFaction(*Group.Living));
    if (!Group.Manager->IsEntityActive(NewEntity)) return false;
    const auto NewId = Group.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(NewEntity).GetEntityId();
    if (NewId == Before.Id || NewEntity == Before.Entity) return false;

    for (bool bAhead : {true, false}) {
        FRecipientTrial Subjects;
        if (!Subjects.Initialize(Test, Registry, *Trial, Group, Group.Subjects.Num(), bAhead)) return false;
        const auto Try = [&](int32 Expected) {
            Subjects.Run(Group, false);
            const bool bMatched = Group.Ledger[0].Stacks == Expected && Group.Ledger[1].Stacks == 1;
            Subjects.Run(Group, true);
            return bMatched && Subjects.Released();
        };
        Pending = Before;
        if (!Test.TestTrue(TEXT("Discard the retired Mass handle"), Try(0))) return false;
        Pending.Entity = NewEntity;
        if (!Test.TestTrue(TEXT("The replacement cannot receive a command addressed to the old identity"), Try(0))) return false;
        Pending.Id = NewId;
        if (!Test.TestTrue(TEXT("A fresh command reaches both valid recipients"), Participant(Group, 0) != Original && Try(1))) return false;
    }
    Test.AddInfo(FString::Printf(TEXT("EffectStudy recycled_index=%d"), NewEntity.Index == Before.Entity.Index));
    return true;
}

bool CompareStacks(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Registry) {
    enum class EMethod { GAS, Batch, Aggregator, Tracked, Sustained, Workers, Combined, Count };
    constexpr int32 Methods = static_cast<int32>(EMethod::Count);
    if (!Test.TestNotNull(TEXT("Test world"), Group.Fixture.World)) return false;
    const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
    int32 Count = Slots + 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    int32 Available = Slots;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
    int32 Repeats = 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    if (Available < 0 || Available > Slots || Repeats <= 0 || Count <= 0 || Count > MAX_int32 - Slots) return false;
    const auto Loaded = LoadStackTrial(Test);
    if (!Loaded) return false;
    const auto& Trial = Loaded.GetValue();
    if (!Test.TestTrue(TEXT("Spawn Mass recipients and unrelated holders"), Group.Create(Count, Slots - Available))
        || !Test.TestEqual(TEXT("Requested occupancy"), Group.Living->NumActiveHusks(), Slots - Available)
        || !Group.CheckRecipients(Test) || !Group.Pin(Test, Slots)) return false;
    auto* Source = Group.Fixture.Combatant();
    const uint64 Before = FPlatformMemory::GetStats().UsedPhysical;
    const double Start = FPlatformTime::Seconds();
    Group.Provision(Trial.Modifier.Attribute);
    const double SetupMs = (FPlatformTime::Seconds() - Start) * 1000.;
    const int64 Delta = int64(FPlatformMemory::GetStats().UsedPhysical) - int64(Before);
    Test.AddInfo(FString::Printf(TEXT("EffectStudy actors=%d provision_ms=%.5f process_delta_bytes=%lld rows_bytes=%llu"),
        Count, SetupMs, Delta, Group.Ledger.GetAllocatedSize()));
    FTrackedTrial Tracked;
    if (!Tracked.Initialize(Trial, Count)) return false;
    const auto Storage = Tracked.GetWorkingSize();
    Test.AddInfo(FString::Printf(TEXT("EffectStudy active_bytes=%llu"), uint64(Storage)));
    int32 Partitions = FTaskGraphInterface::Get().GetNumWorkerThreads() + 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyPartitions="), Partitions);
    FRecipientTrial Serial;
    FRecipientTrial Workers;
    FRecipientTrial Combined;
    if (Partitions < 1 || !Serial.Initialize(Test, Registry, Trial, Group, 1, true)
        || !Workers.Initialize(Test, Registry, Trial, Group, Partitions, true)
        || !Combined.Initialize(Test, Registry, Trial, Group, Partitions, false)) return false;
    const auto RunCompiled = [&](FRecipientTrial& Subjects, const TCHAR* Name) {
        Subjects.ValidationMs = 0.;
        if (!Replay(Test, Group, Trial, Name, [&] { Subjects.Run(Group, false); }, [&] { Subjects.Run(Group, true); })) return false;
        if (!Subjects.Targets.IsEmpty()) {
            Test.AddInfo(FString::Printf(TEXT("EffectStudy method=%s validation_ms=%.5f"), Name, Subjects.ValidationMs));
        }
        return Test.TestTrue(TEXT("Every partition released its grants without growing the workspace"), Subjects.Released());
    };
    const auto Run = [&](EMethod Method) {
        if (Method == EMethod::GAS) {
            return Replay(Test, Group, Trial, TEXT("GAS"), [&] { Trial.ApplyFullGas(Group, *Source); },
                          [&] { Trial.RemoveFullGas(Group); });
        }
        if (Method == EMethod::Tracked) {
            return Replay(Test, Group, Trial, TEXT("Tracked"), [&] { Tracked.Apply(Group, Trial); },
                          [&] { Tracked.Remove(Group); })
                && Test.TestEqual(TEXT("All effects released"), Tracked.Active.Num(), 0)
                && Test.TestEqual(TEXT("No growth beyond reserved storage"),
                    Tracked.GetWorkingSize(), Storage);
        }
        if (Method == EMethod::Sustained) return RunCompiled(Serial, TEXT("Sustained"));
        if (Method == EMethod::Workers) return RunCompiled(Workers, TEXT("Workers"));
        if (Method == EMethod::Combined) return RunCompiled(Combined, TEXT("Combined"));
        const bool bShared = Method == EMethod::Batch;
        return Replay(Test, Group, Trial, bShared ? TEXT("Batch") : TEXT("Aggregator"),
                      [&] { Trial.ApplyMass(Group, bShared); }, [&] { Trial.RemoveMass(Group); });
    };
    for (int32 Pass = 0; Pass < Repeats; ++Pass) {
        for (int32 Offset = 0; Offset < Methods; ++Offset) {
            if (!Run(static_cast<EMethod>((Pass % Methods + Offset) % Methods))) return false;
        }
    }
    return true;
}
}

bool FMythicMassEffectStackTest::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicEffectStudy::CompareStacks));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassWorkerIdentity, "Mythic.GAS.MassExperiment.WorkerIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassWorkerIdentity::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicEffectStudy::CheckWorkerIdentities));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassLineageStudy, "Mythic.GAS.MassExperiment.Propagation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace MythicEffectStudy {
bool CompareLineage(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Stats) {
    FAbilityCombatFixture Fixture;
    auto* Buff = LoadClass<UGameplayEffect>(nullptr, PowerStack);
    if (!Buff) return false;

    const auto& Definition = *Buff->GetDefaultObject<UGameplayEffect>();
    int32 Length = Definition.GetStackLimitCount() + 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyHops="), Length);
    if (Length <= 0 || Definition.Modifiers.Num() != 1) return false;
    TArray<UMythicAbilitySystemComponent*> Listeners;
    TArray<FLineageGrant> Grants;
    TArray<TUniquePtr<FMythicTriggerState>> Rules;
    const auto Attribute = Definition.Modifiers[0].Attribute;
    for (int32 Index = 0; Index < Length; ++Index) {
        auto* Player = Fixture.World->SpawnActor<AMythicPlayerState>();
        InitializeAbilityTestPlayer(Player);
        auto* ASC = Player->GetMythicAbilitySystemComponent();
        auto &Clause = Grants.AddDefaulted_GetRef();
        Clause.TriggerEvent = GAS_EVENT_KILL;
        Clause.Target = EMythicTriggerTarget::Self;
        Clause.EffectToApply = Buff;
        Clause.Magnitude = Index + 1;
        Clause.DurationParameter = GAS_SETBYCALLER_DURATION;
        Clause.Duration = 60.f;
        auto &State = Rules.Add_GetRef(MakeUnique<FMythicTriggerState>());
        const FMythicTriggerSpec &Rule = Clause;
        if (!State->Bind(MakeArrayView(&Rule, 1), Buff->GetPathName(),
                [](FGameplayTag, float Amount) { return Amount; }, FGuid::NewGuid())) return false;
        Listeners.Add(ASC);
    }
    FGameplayEffectContextHandle Parent = Listeners[0]->MakeEffectContext();
    auto* Root = FMythicGameplayEffectContext::ExtractEffectContext(Parent);
    if (!Root) return false;
    const auto Activation = FGuid::NewGuid();
    Root->SourceActivationId = Activation;
    for (int32 Step = 0; Step <= Length; ++Step) {
        const int32 Index = Step % Length;
        auto* ASC = Listeners[Index];
        int32 Applications = 0;
        FGameplayEffectContextHandle Next;
        const auto Hook = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
            [&](UAbilitySystemComponent*, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle) {
                if (Spec.Def != &Definition) return;
                Next = Spec.GetContext();
                ++Applications;
            });
        const auto &Grant = Grants[Index];
        const auto *Prior = FMythicGameplayEffectContext::ExtractEffectContext(Parent);
        if (!Prior) return false;
        auto *Owner = ASC->GetAvatarActor();
        FMythicTriggerParty Wearer, Other;
        Wearer.ReadActor(*Owner);
        const auto &Empty = FGameplayTagContainer::EmptyContainer;
        const FMythicTriggerEvent Event{*Fixture.World, Grant.TriggerEvent, Empty, Wearer, Other,
            MythicCombat::ReserveHit(nullptr, Owner), Prior->RollBranch, false, Prior->GetReactions()};
        const float Before = ASC->GetNumericAttribute(Attribute);
        Rules[Index]->Fire(0, Grant, Event, [&](FMythicCombatQueryHit &Hit, float, uint32 Branch, float Duration,
                const FMythicReactionPath &Path) {
            if (Hit.Actor.Get() != Owner) return false;
            auto Context = ASC->MakeEffectContext();
            auto *Effect = FMythicGameplayEffectContext::ExtractEffectContext(Context);
            Effect->SourceActivationId = Prior->SourceActivationId;
            Effect->RollBranch = Branch;
            Effect->SetReactions(Path);
            auto Spec = ASC->MakeOutgoingSpec(Buff, 1.f, Context);
            Spec.Data->SetSetByCallerMagnitude(Grant.MagnitudeParameter, Grant.Magnitude);
            Spec.Data->SetSetByCallerMagnitude(Grant.DurationParameter, Duration);
            return ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied();
        });
        ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Hook);
        if (Step == Length) {
            if (!Test.TestEqual(TEXT("Returning to the first grant closes the loop"), Applications, 0)) return false;
            break;
        }
        const auto* Child = FMythicGameplayEffectContext::ExtractEffectContext(Next);
        if (!Test.TestTrue(TEXT("One application at each visited grant preserves lineage"), Applications == 1 && Child
                && Child->SourceActivationId == Activation && Child->GetReactions().Num() == Step + 1
                && ASC->GetNumericAttribute(Attribute) == Before + float(Index + 1))) return false;
        Parent = Next;
    }
    Test.AddInfo(FString::Printf(TEXT("Delivered %d linked effects and stopped on the first repeated grant"), Length));
    return ReplayRing(Test, Group, Stats, Grants, Activation);
}
}

bool FMythicMassLineageStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicEffectStudy::CompareLineage));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassBuffCatalogueStudy, "Mythic.GAS.MassExperiment.BuffCatalogue",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace MythicEffectStudy {
bool ReadEffectCatalogue(TArray<UClass*>& Out) {
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TSet<FTopLevelAssetPath> Effects;
    Registry.GetDerivedClassNames({UGameplayEffect::StaticClass()->GetClassPathName()}, {}, Effects);
    auto Ordered = Effects.Array();
    Ordered.Sort(FTopLevelAssetPathLexicalLess{});
    for (const auto& Path : Ordered) {
        const FString Name = Path.ToString();
        if (!Name.StartsWith(TEXT("/Game/Mythic/")) && !Name.StartsWith(TEXT("/Script/Mythic."))) continue;
        auto* Class = LoadClass<UGameplayEffect>(nullptr, *Name);
        if (!Class) return false;
        if (Class->GetAuthoritativeClass() != Class || Class->GetClassPathName() != Path) continue;
        Out.Add(Class);
    }
    return !Out.IsEmpty();
}

bool CompareBuffs(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Stats) {
    auto* Reference = Group.Fixture.Combatant();
    Reference->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(Reference->GetOwnerActor()));
    FBuffAudit Audit{Stats};
    int32 Converted = 0;
    int32 Review = 0;
    int32 ReviewStacks = 0;
    TArray<UClass*> Classes;
    if (!ReadEffectCatalogue(Classes)) return false;
    for (auto* Class : Classes) {
        const FString Name = Class->GetPathName();
        const auto& Effect = *Class->GetDefaultObject<UGameplayEffect>();
        FMythicEffectProjection Projected;
        FText Error;
        if (!Projected.Translate(Effect, Stats.GetStatRegistry(), 2.5f, 60.f, Error)) {
            if (Error.IsEmpty() || !Projected.Buff.Modifiers.IsEmpty()) return false;
            if (Effect.DurationPolicy != EGameplayEffectDurationType::Instant && !Effect.Modifiers.IsEmpty()
                && Effect.GetStackingType() != EGameplayEffectStackingType::None && Effect.GetStackLimitCount() > 0
                && !Effect.bDenyOverflowApplication) {
                ++ReviewStacks;
                Test.AddInfo(FString::Printf(TEXT("StackRefreshReview %s"), *Name));
            }
            Test.AddInfo(FString::Printf(TEXT("EffectReview %s %s"), *Name, *Error.ToString()));
            ++Review;
            continue;
        }
        if (!Converted) {
            auto* Changed = NewObject<UGameplayEffect>(GetTransientPackage(), Class);
            const auto Key = Projected.Values[FMythicEffectProjection::Recipient].Key;
            const auto Reject = [&]() {
                return !Projected.Translate(*Changed, Stats.GetStatRegistry(), 2.5f, 60.f, Error) && !Error.IsEmpty()
                    && Projected.Values[FMythicEffectProjection::Recipient].Key == Key
                    && Projected.Buff.Modifiers.Num() == 1 && Projected.Buff.Modifiers[0].Parameter == Key;
            };
            Changed->MaxDurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(1.f));
            if (!Test.TestTrue(TEXT("A duration cap needs review"), Reject())) return false;
            Changed->MaxDurationMagnitude = Effect.MaxDurationMagnitude;
            Changed->Modifiers[0].TargetTags.RequireTags.AddTag(GAS_SETBYCALLER_DURATION);
            if (!Test.TestTrue(TEXT("A conditional modifier cannot become unconditional"), Reject())) return false;
            Changed->Modifiers[0].TargetTags = {};
            Changed->OverflowEffects.Add(Class);
            if (!Test.TestTrue(TEXT("A chained overflow must keep its effect"), Reject())) return false;
            Changed->OverflowEffects.Reset();
            Changed->GameplayCues.AddDefaulted();
            if (!Test.TestTrue(TEXT("A cue needs a presentation binding"), Reject())) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("EffectConverted %s"), *Name));
        FBuffAudit::FSample Negative{-0.25f}, Weak{0.125f}, Strong{2.5f};
        for (auto* Sample : {&Negative, &Weak, &Strong}) {
            if (!Audit.Exercise(Test, *Reference, Effect, *Sample)) return false;
        }
        if (Effect.GetStackingType() == EGameplayEffectStackingType::AggregateByTarget
            && (!Audit.Exercise(Test, *Reference, Effect, Weak, &Strong)
                || !Audit.Exercise(Test, *Reference, Effect, Strong, &Weak))) return false;
        ++Converted;
    }
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=buffs classes=%d stages=%d differing_before_attribute_rules=%d review=%d"),
        Converted, Audit.Stages, Audit.NeedsClamp, Review));
    Test.AddInfo(FString::Printf(TEXT("StackRefreshStudy accepted=%d deferred=%d review=%d"),
        Audit.Refreshed, Audit.Deferred, ReviewStacks));
    return Test.TestTrue(TEXT("Compare converted effects, changed stacks and unsupported effects"),
        Converted > 0 && Review > 0 && Audit.NeedsClamp > 0 && Audit.Refreshed > 0 && Audit.Deferred > 0);
}
}

bool FMythicMassBuffCatalogueStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicEffectStudy::CompareBuffs));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassTagCatalogueStudy, "Mythic.GAS.MassExperiment.TagCatalogue",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace MythicEffectStudy::TagComparison {
using namespace UE::MassAbilities;

class FTrial final : public IAutomationLatentCommand {
    struct FPair {
        FActiveGameplayEffectHandle Reference;
        FEffectHandle Candidate;
        FTimespan Deadline;
    };

    FAutomationTestBase& Test;
    FStatCohort Group;
    FMassAbilityProgram Program;
    TUniquePtr<FAbilityLoadout> Gear;
    FEffectRuntime Runtime{Program, [this](FParticipant Owner, FGameplayTagContainer& Tags) {
        if (Gear) Gear->AppendTags(Owner, Tags);
    }};
    TArray<FModifierValue> Values;
    TArray<FTimespan> Deadlines;
    TMap<FGameplayTag, int32> Before;
    TArray<FPair> Pending;
    int32 Step = 0;
    int32 Observations = 0;
    int32 Protected = 0;
    uint64 Sequence = 0;

    bool Matches() {
        if (!Group.Matches(0)) return false;
        ++Observations;
        for (const auto& [Tag, Initial] : Before) {
            const int32 Native = Group.Components[0]->GetGameplayTagCount(Tag) - Initial;
            const int32 Count = Runtime.CountTag(Participant(Group, 0), Tag);
            if (Count != Native) {
                Test.AddError(FString::Printf(TEXT("%s contribution count %d, GAS %d at step %d"),
                    *Tag.ToString(), Count, Native, Step));
                return false;
            }
        }
        return true;
    }

    bool Settle(const FEffectDelivery& Event) {
        FGameplayTag Signal;
        return Runtime.Resolve(Event, {Values, {}}, {}, [](int32, float&) { return true; }, Signal) && !Signal.IsValid();
    }

    bool Apply(int32 Index, const UGameplayEffect& Effect, const FMythicTagProjection& Projection,
               int32 Source, TArray<FPair>& Pairs, bool bProtected = false) {
        auto* ASC = Group.Components[Source];
        auto* Target = Group.Components[0];
        auto Context = ASC->MakeEffectContext();
        auto* Info = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (!Info || !Group.Matches(Source)) return false;
        Info->StatusSource = Group.Subjects[Source].Id;
        FGameplayEffectSpec Native(&Effect, Context, 1.f);
        const auto& Input = Projection.Duration;
        if (Input.Key.IsValid()) Native.SetSetByCallerMagnitude(Input.Key, Input.Base);
        const auto Handle = ASC->ApplyGameplayEffectSpecToTarget(Native, Target);
        const auto* Live = Target->GetActiveGameplayEffect(Handle);

        const FEffectRequest Request{Index, Participant(Group, Source), Participant(Group, 0), ++Sequence};
        FEffectDelivery Event;
        const auto Result = Runtime.Apply(Request, Values);
        if (bProtected) {
            return !Handle.WasSuccessfullyApplied() && !Live && Result == EEffectResult::Target
                && !Runtime.Poll(FTimespan::Zero(), Event);
        }
        FTimespan Seconds;
        if (!Live || !FMassAbilityAmount::ReadTime(Live->Spec.GetDuration(), Seconds)
            || Result != EEffectResult::Applied || !Runtime.Poll(FTimespan::Zero(), Event)) return false;
        const auto& Current = Event.Get().Effect;
        const auto* Prior = Pairs.FindByPredicate([&](const auto& Pair) { return Pair.Reference == Handle; });
        if (Prior) {
            if (Prior->Candidate != Current.Handle) return false;
        } else {
            if (Pairs.ContainsByPredicate([&](const auto& Pair) { return Pair.Candidate == Current.Handle; })) return false;
            Pairs.Add({Handle, Current.Handle, Seconds});
        }
        return Current.Spec.Target == Request.Target && Current.Spec.Duration == Seconds
            && Current.Spec.Stacks == Live->Spec.GetStackCount() && Settle(Event) && Matches();
    }

    bool FirstContact(int32 Index, const UGameplayEffect& Effect, const FMythicTagProjection& Projection, TArray<FPair>& Pairs) {
        const auto* Gate = Effect.FindComponent<UTargetTagRequirementsGameplayEffectComponent>();
        if (!Gate || Gate->ApplicationTagRequirements.IgnoreTags.IsEmpty()) return Apply(Index, Effect, Projection, 1, Pairs);

        const auto Origin = Participant(Group, 1);
        const auto Target = Participant(Group, 0);
        auto* Source = NewObject<UMassAbilitySet>();
        auto* Ward = NewObject<UMassAbilitySet>();
        Ward->GrantedTags = Gate->ApplicationTagRequirements.IgnoreTags;
        const auto Status = Effect.GetGrantedTags().First();
        auto& Rear = Source->Outcomes.AddDefaulted_GetRef();
        Rear.Outcome = GAS_HIT_CRITICAL;
        Rear.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
        auto* Bonus = NewObject<UMassAbilityEffect>();
        Bonus->Effect.ApplicationTag = Status;
        Bonus->Effect.Lifetime = EMassEffectLifetime::Timed;
        Bonus->Effect.Duration.Fixed = Projection.Duration.Key.IsValid() ? Projection.Duration.Base : Projection.Buff.Duration.Fixed;
        Bonus->Effect.Outcomes.AddDefaulted_GetRef().Outcome = Status;
        Source->Applications.Add(Bonus);
        auto* Talent = NewObject<UMassAbilityReaction>();
        Talent->Reaction.Listen = GAS_HIT_DIRECTWEAPON;
        Talent->Reaction.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);
        Talent->Reaction.Response = Status;
        Source->Reactions.Add(Effect.GetFName(), Talent);
        const FAbilitySetSource Slots[]{{FGuid(1, 0, 0, 0), Source}, {FGuid(2, 0, 0, 0), Ward}};
        FText Error;
        Gear = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), Slots, Error);
        FMassAbilityWorkspace Work;
        if (!Gear) return false;
        const auto Equipped = Gear->Give(Origin, Slots[0].Id, {}, Work);
        if (!Equipped.IsValid()) return false;
        const auto& Frame = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[0].Entity).GetTransform();
        const auto Forward = Frame.GetRotation().GetForwardVector() * Group.Radius;
        FMythicImpactRules Contact;
        FReactionBatch Batch;
        const auto Strike = [&](FVector From, uint64 Hit) {
            FMassAbilityContext Context;
            Context.Action.AddTag(GAS_HIT_DIRECTWEAPON);
            if (!Contact.Evaluate(*Gear, Origin, Target, Context, Frame.GetLocation() + From, Frame)) return EDelivery::Invalid;
            Contact.Decisions.Apply(Context.Action);
            return Gear->Reactions.Dispatch(Batch, {Origin, Target, GAS_HIT_DIRECTWEAPON, Hit, FTimespan::Zero()},
                Context, {}, {}, [](auto, auto) { return 0.f; }, [&](const FReactionResponse& Response) {
                    auto& Effects = Gear->Effects;
                    return Effects.Apply(Effects.RequestFor(Response, Response.Target, Hit), {}) == EEffectResult::Applied;
                });
        };
        const auto AdvanceBonus = [&](FTimespan Through) {
            FAbilityStep Tick;
            auto& Effects = Gear->Effects;
            FGameplayTag Signal;
            return Tick.Next(Through, Gear->Actions, Effects) == EAbilityStep::Effect
                && Effects.Resolve(Tick.Effect, {}, {}, [](int32, float&) { return true; }, Signal)
                && Tick.Next(Through, Gear->Actions, Effects) == EAbilityStep::Done;
        };
        if (Strike(Forward, 1) != EDelivery::Ineligible || Strike(-Forward, 2) != EDelivery::Applied
            || Strike(-Forward, 2) != EDelivery::Replay || !AdvanceBonus(FTimespan::Zero())
            || !Gear->Revoke(Equipped, Origin, {}, Work)) return false;
        FOutcomeSelection Decisions;
        const auto Attempt = [&](bool bImmune) {
            if (!Gear->Decide(Origin, Target, {}, {}, Decisions)) return false;
            const auto* Choice = Decisions.Find(Status);
            return Choice && Choice->Guaranteed() && Choice->Grant.Effect == Status && Choice->Grant.Source == Origin
                && Choice->Grant.Context == 2 && Apply(Index, Effect, Projection, 1, Pairs, bImmune);
        };
        const auto WhileProtected = [&] {
            const auto Handle = Gear->Give(Target, Slots[1].Id, {}, Work);
            if (!Handle.IsValid()) return false;
            auto* Recipient = Group.Components[0];
            Recipient->AddLooseGameplayTags(Ward->GrantedTags);
            Runtime.Refresh(Target);
            const bool bBlocked = Attempt(true);
            Recipient->RemoveLooseGameplayTags(Ward->GrantedTags);
            if (!bBlocked || !Gear->Revoke(Handle, Target, {}, Work)) return false;
            Runtime.Refresh(Target);
            ++Protected;
            return Matches();
        };
        if (!WhileProtected() || !Attempt(false) || !WhileProtected()
            || !AdvanceBonus(FTimespan::FromSeconds(Bonus->Effect.Duration.Fixed))) return false;
        if (!Gear->Decide(Origin, Target, {}, {}, Decisions) || Decisions.Num() || Gear->Effects.Num()) return false;
        Gear.Reset();
        return true;
    }

    bool Exercise(int32 Index, const UGameplayEffect& Effect, const FMythicTagProjection& Projection) {
        TArray<FPair> Pairs;
        if (!FirstContact(Index, Effect, Projection, Pairs)) return false;
        for (int32 Source : {1, 2}) {
            if (!Apply(Index, Effect, Projection, Source, Pairs)) return false;
        }
        for (const auto& Pair : Pairs) {
            FEffectDelivery Event;
            if (!Group.Components[0]->RemoveActiveGameplayEffect(Pair.Reference)
                || !Runtime.Remove(Pair.Candidate) || !Runtime.Poll(FTimespan::Zero(), Event)
                || Event.Get().Effect.Handle != Pair.Candidate || !Settle(Event) || !Matches()) return false;
        }
        Pairs.Reset();
        if (!Apply(Index, Effect, Projection, 1, Pairs)) return false;
        Pending.Add(Pairs[0]);
        return true;
    }

    bool Start() {
        TArray<UClass*> Classes;
        if (!ReadEffectCatalogue(Classes) || !Group.Create(3, 0)) return false;
        for (int32 I = 0; I < Group.Subjects.Num(); ++I) Group.Components.Add(Group.Fixture.Combatant());
        TArray<const UGameplayEffect*> Effects;
        TArray<FMythicTagProjection> Imports;
        TArray<FMassEffectSpec> Specs;
        TArray<FMassAbilityParameter> Layout;
        FText Error;
        for (const auto* Class : Classes) {
            const auto* Effect = Class->GetDefaultObject<UGameplayEffect>();
            FMythicTagProjection Projection;
            if (!Projection.Translate(*Effect, 1.f, 4.f, Error)) {
                if (Error.IsEmpty() || !Projection.Buff.GrantedTags.IsEmpty()) return false;
                continue;
            }
            for (const auto& Param : Projection.Layout()) {
                if (!Layout.ContainsByPredicate([&](const auto& Other) { return Param.Key == Other.Key; })) Layout.Add(Param);
            }
            for (auto Tag : Projection.Buff.GrantedTags.GetGameplayTagParents()) {
                Before.Add(Tag, Group.Components[0]->GetGameplayTagCount(Tag));
            }
            FTimespan Duration;
            const float Seconds = Projection.Duration.Key.IsValid() ? Projection.Duration.Base : Projection.Buff.Duration.Fixed;
            if (!FMassAbilityAmount::ReadTime(Seconds, Duration)) return false;
            Deadlines.AddUnique(Duration);
            Test.AddInfo(FString::Printf(TEXT("TagConverted %s seconds=%g"), *Class->GetPathName(), Seconds));
            Effects.Add(Effect);
            Specs.Add(Projection.Buff);
            Imports.Add(MoveTemp(Projection));
        }
        if (Effects.IsEmpty() || Layout.IsEmpty() || Effects.Num() >= Classes.Num()) return false;
        Deadlines.Sort();
        UseStudyClock(*Group.Fixture.World, float(Deadlines.Last().GetTotalSeconds()) + 1.f);
        if (!Program.Compile(Layout, {}, Error, Specs) || !Runtime.Compile(Specs, Error)) {
            Test.AddError(Error.ToString());
            return false;
        }
        Values.SetNum(Layout.Num());
        FMassAbilityWorkspace Work;
        if (!Program.Initialize({Values, {}}, {}, Work)) return false;
        for (int32 Index = 0; Index < Effects.Num(); ++Index) {
            if (!Test.TestTrue(*Effects[Index]->GetName(), Exercise(Index, *Effects[Index], Imports[Index]))) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("TagStudy classes=%d converted=%d tags=%d calls=%llu deadlines=%d protected=%d"),
            Classes.Num(), Effects.Num(), Before.Num(), Sequence, Deadlines.Num(), Protected));
        return Protected > 0 && Pending.Num() == Runtime.Num();
    }

    bool Advance() {
        const auto At = Deadlines[Step];
        FEffectDelivery Event;
        if (Runtime.Poll(At - FTimespan(1), Event)) return false;
        const double Delta = (At - (Step ? Deadlines[Step - 1] : FTimespan::Zero())).GetTotalSeconds();
        // GAS timers expire on the first frame past the deadline.
        StepClock(*Group.Fixture.World, float(Delta) + (Step ? 0.f : 1.f / 60.f));
        int32 Expired = 0;
        while (Runtime.Poll(At, Event)) {
            const auto& Change = Event.Get();
            if (Change.Change != EEffectChange::Expired || Change.Time != At) return false;
            const int32 Slot = Pending.IndexOfByPredicate([&](const auto& Pair) {
                return Pair.Candidate == Change.Effect.Handle;
            });
            if (Slot == INDEX_NONE || Pending[Slot].Deadline != At
                || Group.Components[0]->GetActiveGameplayEffect(Pending[Slot].Reference)
                || !Settle(Event)) return false;
            Pending.RemoveAtSwap(Slot);
            ++Expired;
        }
        return Expired && Runtime.Num() == Pending.Num() && Matches();
    }

public:
    explicit FTrial(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (Deadlines.IsEmpty()) {
            if (!Group.Stats()) return Group.TimedOut(Test);
            return !Test.TestTrue(TEXT("Match tag grants, stacking and independent removal"), Start());
        }
        if (!Test.TestTrue(FString::Printf(TEXT("Tag contributions through deadline %d"), Step), Advance())) return true;
        if (++Step != Deadlines.Num()) return false;
        Test.AddInfo(FString::Printf(TEXT("TagStudy comparisons=%d expired_all=%d"), Observations, Pending.IsEmpty()));
        Test.TestTrue(TEXT("All tags returned to their initial counts"), Pending.IsEmpty());
        return true;
    }
};
}

bool FMythicMassTagCatalogueStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::TagComparison::FTrial(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassBoundedBuffStudy, "Mythic.GAS.MassExperiment.ChangingMaximum",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace MythicEffectStudy {
bool CompareMaximum(FAutomationTestBase& Test, FCohort& Group, const UMythicItemizationDataRegistrySubsystem& Stats) {
    using FUtility = UMythicAttributeSet_Utility;
    auto* Class = LoadClass<UGameplayEffect>(nullptr,
        TEXT("/Game/Mythic/GAS/Effects/Buffs/GE_Buff_CooldownReduction.GE_Buff_CooldownReduction_C"));
    if (!Class) return false;
    const auto& Effect = *Class->GetDefaultObject<UGameplayEffect>();
    if (!HasSharedModifier(Effect)) return false;
    const auto& Attribute = Effect.Modifiers[0].Attribute;
    if (Attribute != FUtility::GetCooldownReductionAttribute()) return false;
    const auto Maximum = FUtility::GetMaxCooldownReductionAttribute();
    const auto* Defaults = GetDefault<FUtility>();
    const float Limit = Defaults->GetMaxCooldownReduction();
    const FModifierTrial Trial{Effect, Effect.Modifiers[0], Limit / 2.f, 60.f};
    const UE::MassAbilities::FParticipant Target{2, 1};
    int32 Checks = 0;
    int32 Differing = 0;
    for (const float Base : {Limit / 4.f, Limit * 1.25f}) {
        FSustainedTrial Candidate;
        FText Error;
        if (!Candidate.Initialize(Error, Stats, Trial, 1, 1, [Base](int32) { return Base; })) {
            Test.AddError(Error.ToString());
            return false;
        }
        auto& Subject = Candidate.Rows[0];
        if (!Candidate.Grant(Subject, {0, {1, 1}, Target, 1})) return false;
        auto* Reference = Group.Fixture.Combatant();
        Reference->AddAttributeSetSubobject(NewObject<FUtility>(Reference->GetOwnerActor()));
        Reference->SetNumericAttributeBase(Attribute, Base);
        const auto Handle = Reference->ApplyGameplayEffectSpecToSelf(Trial.MakeSpec(Reference->MakeEffectContext()));
        if (!Handle.IsValid()) return false;
        const auto Compare = [&](float Cap, bool bActive) {
            Reference->SetNumericAttributeBase(Maximum, Cap);
            if (!Candidate.Program.SetBase(Candidate.View(Subject), Candidate.Maximum, Cap, Candidate.Work)) return false;
            const float Raw = bActive ? Base + Trial.Magnitude : Base;
            const float Expected = FMath::Min(Raw, Cap);
            const float Actual = Reference->GetNumericAttribute(Attribute);
            const float Current = Subject.Receipt().Current;
            if (!FMath::IsNearlyEqual(FMath::Min(Raw, Limit), Expected)) ++Differing;
            ++Checks;
            return Test.TestTrue(FString::Printf(TEXT("base=%g maximum=%g active=%d GAS=%g candidate=%g expected=%g"),
                Base, Cap, bActive, Actual, Current, Expected),
                Reference->GetNumericAttributeBase(Attribute) == Base && Subject.Values[FSustainedTrial::Recipient].Base == Base
                && FMath::IsNearlyEqual(Actual, Expected) && FMath::IsNearlyEqual(Current, Expected));
        };
        for (const float Cap : {Limit, Limit / 8.f, Limit * 1.5f, Limit / 2.f}) {
            if (!Compare(Cap, true)) return false;
        }
        if (!Reference->RemoveActiveGameplayEffect(Handle) || !Candidate.Runtime.Remove(Subject.Handle)
            || !Candidate.Resolve(Subject, Target) || !Compare(Limit / 2.f, false)
            || !Compare(Limit * 1.5f, false) || !Compare(Limit, false)) return false;
    }
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=limits stages=%d differing_with_defaults=%d"), Checks, Differing));
    return Test.TestTrue(TEXT("Default bounds would change a result"), Differing > 0);
}
}

bool FMythicMassBoundedBuffStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, &MythicEffectStudy::CompareMaximum));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassStackExpiry, "Mythic.GAS.MassExperiment.StackExpiry",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassStackExpiry::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStackExpiryStudy(*this, false));
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStackExpiryStudy(*this, true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassPeriodicStudy, "Mythic.GAS.MassExperiment.Periodic",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassPeriodicStudy::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FPeriodicStudy(*this));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSharedOwnerStudy, "Mythic.GAS.MassExperiment.SharedOwner",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSharedOwnerStudy::RunTest(const FString&) {
    using FOffense = UMythicAttributeSet_Offense;
    FAbilityCombatFixture Fixture;
    auto* Owner = Fixture.World->SpawnActor<AActor>();
    if (!Owner) return false;
    TArray<UMythicAbilitySystemComponent*> Members;
    for (int32 Index = 0; Index < 2; ++Index) {
        auto* ASC = NewObject<UMythicAbilitySystemComponent>(Owner);
        Owner->AddInstanceComponent(ASC);
        ASC->RegisterComponent();
        ASC->InitAbilityActorInfo(Owner, Owner);
        Members.Add(ASC);
    }

    TArray<FOffense*> Sets;
    const auto Power = FOffense::GetPowerAttribute();
    for (auto* ASC : Members) {
        auto* Set = NewObject<FOffense>(Owner);
        ASC->AddAttributeSetSubobject(Set);
        Sets.Add(Set);
        ASC->SetNumericAttributeBase(Power, Sets.Num());
    }
    int32 CrossedAttributes = 0;
    int32 CrossedSources = 0;
    int32 CrossedWrites = 0;
    for (int32 Index = 0; Index < Members.Num(); ++Index) {
        auto* ASC = Members[Index];
        if (!TestTrue(TEXT("Direct access addresses the right attribute set"),
            ASC->GetSet<FOffense>() == Sets[Index] && ASC->GetNumericAttribute(Power) == float(Index + 1))) return false;
        if (Sets[Index]->GetOwningAbilitySystemComponent() != ASC) ++CrossedAttributes;
        if (ASC->MakeEffectContext().GetInstigatorAbilitySystemComponent() != ASC) ++CrossedSources;
        const float Value = 10.f + Index;
        Sets[Index]->SetPower(Value);
        if (ASC->GetNumericAttribute(Power) != Value) ++CrossedWrites;
        for (int32 Other = 0; Other < Members.Num(); ++Other) {
            Members[Other]->SetNumericAttributeBase(Power, Other + 1);
        }
    }
    AddInfo(FString::Printf(TEXT("EffectStudy control=shared_owner members=%d wrong_owner=%d wrong_source=%d wrong_writes=%d"),
        Members.Num(), CrossedAttributes, CrossedSources, CrossedWrites));
    return TestTrue(TEXT("The generated setter agrees with the component resolved by the attribute set"),
        CrossedWrites == CrossedAttributes);
}

#endif
