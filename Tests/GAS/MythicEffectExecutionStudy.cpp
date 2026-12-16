#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/NPCs/MythicNpcHusk.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "GameFramework/WorldSettings.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "GameplayEffectComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "TimerManager.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicEffectStudy {
constexpr auto PowerStack = TEXT("/Game/Mythic/GAS/Effects/Buffs/GE_Buff_Power_Stacking.GE_Buff_Power_Stacking_C");

struct FSubject {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
    float Base = 0.f;
};

struct FReceipt {
    float Current = 0.f;
    int32 Stacks = 0;
};

struct FCohort {
    FAbilityCombatFixture Fixture;
    TArray<FSubject> Subjects;
    TArray<UMythicAbilitySystemComponent*> Components;
    TArray<FActiveGameplayEffectHandle> Handles;
    TArray<FReceipt> Ledger;

    UMythicLivingWorldSubsystem* Living = nullptr;
    FMassEntityManager* Manager = nullptr;
    float Radius = 0.f;

    bool Create(int32 Count, int32 Held) {
        auto* World = Fixture.World;
        if (!World || !World->SetGameMode(FURL())) return false;
        World->InitializeActorsForPlay(FURL());
        Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
        if (!Mass || !Living || !Living->IsSystemActive() || !Living->GetTerritoryGrid()) return false;
        Manager = &Mass->GetMutableEntityManager();
        TArray<uint8> Kinds;
        const auto& Rows = Living->GetCreatureSpeciesRows();
        Rows.GenerateKeyArray(Kinds);
        Kinds.Sort();
        if (Kinds.IsEmpty()) return false;

        const int32 Width = FMath::CeilToInt(FMath::Sqrt(static_cast<double>(Count)));
        const double Offset = (Width - 1) * .5;
        const float Spacing = UMythicDecisionSettings::Get().SupportSpacing;
        Radius = Spacing * Width;
        TArray<FMythicCreaturePedData> Population;
        TArray<MythicPedFactory::FAgentSite> Sites;
        const int32 Total = Count + Held;
        Population.Reserve(Total);
        Sites.Reserve(Total);
        for (int32 Index = 0; Index < Total; ++Index) {
            const auto& Kind = *Rows.FindChecked(Kinds[Index % Kinds.Num()]);
            FMythicPedSpawnRequest Request;
            Request.Purpose = EMythicPedPurpose::Ecology;
            Request.Seed = Index + 1;
            Request.Species = Kind.SpeciesTag;
            Request.Location = FVector(Index % Width - Offset, Index / Width - Offset, 0.) * Spacing;
            if (Index >= Count) {
                const int32 Other = Index - Count;
                Request.Location = FVector(Other % Width, Other / Width, 0.) * Spacing + FVector::ForwardVector * Radius * 2.;
            }
            Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
            if (Kind.Habitat == EMythicCreatureHabitat::Domestic) Request.LivestockRadius = UMythicPopulationSettings::Get().PenRadius;
            if (!MythicPedFactory::PrepareSpawn(*Living, Request, Population.AddDefaulted_GetRef())) return false;
            Sites.Add({{}, Request.Location});
        }
        const auto Agents = MythicPedFactory::CreateCreatureEntities(*Manager, Population, EMythicPedProjection::Debug);
        if (Agents.Num() != Total) return false;
        for (int32 Index = 0; Index < Total; ++Index) Sites[Index].Entity = Agents[Index];
        MythicPedFactory::ActivateAgents(*Manager, *Living, Sites);
        Subjects.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            Subjects.Add({Agents[Index], Population[Index].Identity.GetEntityId(), float(Index + 1)});
        }
        for (int32 Index = Count; Index < Total; ++Index) {
            if (!Living->ClaimHit(Agents[Index], Population[Index].Identity.GetEntityId())) return false;
        }
        Ledger.SetNum(Count);
        return true;
    }

    bool CheckRecipients(FAutomationTestBase& Test) const {
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        TArray<FMythicCombatQueryHit> Recipients;
        FMythicCombatQueryResolver::QuerySphere(*Fixture.World, FVector::ZeroVector, Radius, Filter, Recipients);
        TSet<FMythicEntityId> Remaining;
        for (const auto& Hit : Recipients) Remaining.Add(Hit.EntityId);
        if (!Test.TestEqual(TEXT("Every identity found once"), Recipients.Num(), Subjects.Num())) return false;
        for (const auto& Subject : Subjects) {
            if (Remaining.Remove(Subject.Id) != 1) {
                Test.AddError(TEXT("Missing or duplicate Mass recipient"));
                return false;
            }
        }
        return true;
    }

    bool Pin(FAutomationTestBase& Test, int32 Slots) {
        const int32 Held = Living->NumActiveHusks();
        const int32 Available = Slots - Held;
        const double Start = FPlatformTime::Seconds();
        int32 Served = 0;
        for (const auto& Subject : Subjects) {
            const auto* Lease = Living->ClaimHit(Subject.Entity, Subject.Id);
            if (Lease && Lease->GetEntityId() == Subject.Id) ++Served;
        }
        Test.AddInfo(FString::Printf(TEXT("EffectStudy control=simultaneous_contacts held=%d available=%d requested=%d served=%d blocked=%d elapsed_ms=%.4f"),
            Held, Available, Subjects.Num(), Served, Subjects.Num() - Served, (FPlatformTime::Seconds() - Start) * 1000.));
        return Test.TestEqual(TEXT("Same frame claims use available slots"), Served, FMath::Min(Subjects.Num(), Available))
            && Test.TestEqual(TEXT("Pinned identities still hold their slots"), Living->NumActiveHusks(), Held + Served)
            && CheckRecipients(Test);
    }

    void Provision(const FGameplayAttribute& Attribute) {
        Components.Reserve(Subjects.Num());
        Handles.SetNum(Subjects.Num());
        for (const FSubject& Subject : Subjects) {
            auto* ASC = Fixture.Combatant();
            ASC->SetNumericAttributeBase(Attribute, Subject.Base);
            Components.Add(ASC);
        }
    }

    bool Matches(int32 Index) const {
        const auto& Subject = Subjects[Index];
        return Manager->IsEntityActive(Subject.Entity)
            && Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Subject.Entity).GetEntityId() == Subject.Id;
    }
};

bool HasSharedModifier(const UGameplayEffect& Effect) {
    if (Effect.Modifiers.Num() != 1 || !Effect.Executions.IsEmpty() || Effect.FindComponent<UGameplayEffectComponent>()
        || Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || Effect.Period.GetValueAtLevel(1.f) != 0.f
        || Effect.DurationMagnitude.GetMagnitudeCalculationType() != EGameplayEffectMagnitudeCalculation::SetByCaller
        || Effect.DurationMagnitude.GetSetByCallerFloat().DataTag != GAS_SETBYCALLER_DURATION) return false;
    const auto& Mod = Effect.Modifiers[0];
    const auto Stacking = Effect.GetStackingType();
    return Mod.Attribute.IsValid() && Mod.Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet::StaticClass())
        && Mod.ModifierOp == EGameplayModOp::AddBase && Mod.SourceTags.IsEmpty() && Mod.TargetTags.IsEmpty()
        && Mod.ModifierMagnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::SetByCaller
        && Mod.ModifierMagnitude.GetSetByCallerFloat().DataTag == GAS_SETBYCALLER_GENERIC
        && (Stacking == EGameplayEffectStackingType::None || (Stacking == EGameplayEffectStackingType::AggregateByTarget
            && Effect.GetStackLimitCount() > 0 && !Effect.bDenyOverflowApplication));
}

struct FModifierTrial {
    const UGameplayEffect& Effect;
    const FGameplayModifierInfo& Modifier;
    float Magnitude;
    float Duration;

    FGameplayEffectSpec MakeSpec(const FGameplayEffectContextHandle& Context) const {
        FGameplayEffectSpec Spec(&Effect, Context, 1.f);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Magnitude);
        Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, Duration);
        return Spec;
    }

    FReceipt Read(const UAbilitySystemComponent& ASC, FActiveGameplayEffectHandle Handle) const {
        return {ASC.GetNumericAttribute(Modifier.Attribute), ASC.GetCurrentStackCount(Handle)};
    }

    void ApplyFullGas(FCohort& Group, UAbilitySystemComponent& Source) const {
        const FGameplayEffectSpec Spec = MakeSpec(Source.MakeEffectContext());
        for (int32 Index = 0; Index < Group.Components.Num(); ++Index) {
            auto* ASC = Group.Components[Index];
            Group.Handles[Index] = Source.ApplyGameplayEffectSpecToTarget(Spec, ASC);
            Group.Ledger[Index] = Read(*ASC, Group.Handles[Index]);
        }
    }

    void RemoveFullGas(FCohort& Group) const {
        for (int32 Index = 0; Index < Group.Components.Num(); ++Index) {
            auto* ASC = Group.Components[Index];
            ASC->RemoveActiveGameplayEffect(Group.Handles[Index]);
            Group.Ledger[Index] = Read(*ASC, Group.Handles[Index]);
        }
    }

    float Evaluate(float Base, float Evaluated) const {
        FAggregator Aggregate(Base);
        Aggregate.AddAggregatorMod(Evaluated, Modifier.ModifierOp, Modifier.EvaluationChannelSettings.GetEvaluationChannel(),
                                    &Modifier.SourceTags, &Modifier.TargetTags, false);
        return Aggregate.Evaluate(FAggregatorEvaluateParameters{});
    }

    void ApplyMass(FCohort& Group, bool bReuseSpec) const {
        FGameplayEffectSpec Spec;
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            if (!Group.Matches(Index)) continue;
            auto& EffectState = Group.Ledger[Index];
            if (!Spec.Def || !bReuseSpec) {
                Spec = MakeSpec({});
                Spec.CalculateModifierMagnitudes();
            }
            EffectState.Stacks = FMath::Min(Effect.GetStackLimitCount(), EffectState.Stacks + 1);
            Spec.SetStackCount(EffectState.Stacks);
            const float Value = Spec.GetModifierMagnitude(0);
            const float Base = Group.Subjects[Index].Base;
            EffectState.Current = bReuseSpec
                ? FAggregator::StaticExecModOnBaseValue(Base, Modifier.ModifierOp, Value)
                : Evaluate(Base, Value);
        }
    }

    static void RemoveMass(FCohort& Group) {
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            if (Group.Matches(Index)) Group.Ledger[Index] = {Group.Subjects[Index].Base, 0};
        }
    }
};

struct FBuffAudit {
    int32 Stages = 0;
    int32 NeedsClamp = 0;

    bool Exercise(FAutomationTestBase& Test, UMythicAbilitySystemComponent& Reference, const UGameplayEffect& Effect, float Amount) {
        const auto& Modifier = Effect.Modifiers[0];
        const auto& Attribute = Modifier.Attribute;
        const auto* Template = Attribute.GetAttributeSetClass()->GetDefaultObject<UMythicAttributeSet>();
        const float Default = Attribute.GetNumericValue(Template);
        const bool bCombine = Effect.GetStackingType() == EGameplayEffectStackingType::AggregateByTarget;
        const int32 Rounds = bCombine ? Effect.GetStackLimitCount() + 1 : 2;
        const FModifierTrial Trial{Effect, Modifier, Amount, 60.f};
        const auto Native = Trial.MakeSpec(Reference.MakeEffectContext());
        FGameplayEffectSpec Shared = Trial.MakeSpec({});
        Shared.CalculateModifierMagnitudes();
        TArray<FActiveGameplayEffectHandle> Handles;
        const auto Matches = [&](int32 Count) {
            Shared.SetStackCount(bCombine && Count ? Count : 1);
            const float Magnitude = Shared.GetModifierMagnitude(0) * (bCombine && Count ? 1 : Count);
            const float Raw = FAggregator::StaticExecModOnBaseValue(Default, Modifier.ModifierOp, Magnitude);
            const float Current = Template->ClampCurrentValue(Attribute, Raw, nullptr);
            const float Actual = Reference.GetNumericAttribute(Attribute);
            const int32 Stacks = bCombine && !Handles.IsEmpty() ? Reference.GetCurrentStackCount(Handles.Last()) : Handles.Num();
            ++Stages;
            if (!FMath::IsNearlyEqual(Raw, Actual)) ++NeedsClamp;
            if (Stacks == Count && FMath::IsNearlyEqual(Current, Actual) && Reference.GetNumericAttributeBase(Attribute) == Default) return true;
            Test.AddError(FString::Printf(TEXT("%s magnitude=%g expected=%g at %d copies, got %g at %d"),
                *Effect.GetName(), Amount, Current, Count, Actual, Stacks));
            return false;
        };

        if (!Matches(0)) return false;
        for (int32 Round = 1; Round <= Rounds; ++Round) {
            const auto Handle = Reference.ApplyGameplayEffectSpecToSelf(Native);
            if (!Test.TestTrue(TEXT("A duration grant produced a valid handle"), Handle.IsValid())) return false;
            if (!bCombine || Handles.IsEmpty()) Handles.Add(Handle);
            else if (!Test.TestTrue(TEXT("The aggregate retained its handle"), Handles[0] == Handle)) return false;
            if (!Matches(bCombine ? FMath::Min(Round, Effect.GetStackLimitCount()) : Round)) return false;
        }
        const int32 Copies = bCombine ? Effect.GetStackLimitCount() : Rounds;
        for (int32 Left = Copies - 1; Left >= 0; --Left) {
            Reference.RemoveActiveGameplayEffect(Handles.Last(), 1);
            if (!bCombine || Left == 0) Handles.Pop(EAllowShrinking::No);
            if (!Matches(Left)) return false;
        }
        return true;
    }
};

struct FTiming {
    double ApplyMs = 0.;
    double RemoveMs = 0.;
    int64 Checks = 0;

    bool Compare(FAutomationTestBase& Test, const FCohort& Group, const FModifierTrial& Trial, int32 Round) {
        const int32 Expected = FMath::Min(Trial.Effect.GetStackLimitCount(), Round);
        for (int32 Index = 0; Index < Group.Subjects.Num(); ++Index) {
            const FReceipt& Actual = Group.Ledger[Index];
            const float Value = Group.Subjects[Index].Base + Expected * Trial.Magnitude;
            if (Actual.Current != Value || Actual.Stacks != Expected) {
                Test.AddError(FString::Printf(TEXT("Subject %d round %d expected %g at %d stacks, got %g at %d"),
                    Index, Round, Value, Expected, Actual.Current, Actual.Stacks));
                return false;
            }
            ++Checks;
        }
        return true;
    }
};

template<typename ApplyType, typename RemoveType>
bool Replay(FAutomationTestBase& Test, FCohort& Group, const FModifierTrial& Trial, const TCHAR* Method,
            ApplyType&& Apply, RemoveType&& Remove) {
    FTiming Timing;
    const int32 Rounds = Trial.Effect.GetStackLimitCount() + 1;
    for (int32 Round = 1; Round <= Rounds; ++Round) {
        const double Start = FPlatformTime::Seconds();
        Apply();
        Timing.ApplyMs += (FPlatformTime::Seconds() - Start) * 1000.;
        if (!Timing.Compare(Test, Group, Trial, Round)) return false;
    }
    const double Start = FPlatformTime::Seconds();
    Remove();
    Timing.RemoveMs = (FPlatformTime::Seconds() - Start) * 1000.;
    if (!Timing.Compare(Test, Group, Trial, 0)) return false;
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=%s recipients=%d rounds=%d checked=%lld apply_ms=%.5f remove_ms=%.5f"),
        Method, Group.Subjects.Num(), Rounds, Timing.Checks, Timing.ApplyMs, Timing.RemoveMs));
    return true;
}

// A fact can reach the same grant by two routes. Another hit in the incident is a new cause.
struct FDelivery {
    MythicCombat::FHitRollKey Cause;
    int32 Grant;
    FMythicEntityId Recipient;

    bool operator==(const FDelivery&) const = default;
    friend uint32 GetTypeHash(const FDelivery& Delivery) {
        return HashCombineFast(HashCombineFast(GetTypeHash(Delivery.Cause.IncidentId), Delivery.Cause.HitIndex),
            HashCombineFast(GetTypeHash(Delivery.Recipient), Delivery.Grant));
    }
};

bool ReplayRing(FAutomationTestBase& Test, TConstArrayView<FMythicTriggerSpec> Grants, FGuid Incident) {
    FCohort Group;
    if (!Group.Create(Grants.Num(), 0) || !Group.CheckRecipients(Test)) return false;
    TArray<FDelivery> Pending;
    TSet<FDelivery> Applied;
    Pending.Add({{Incident, 0}, 0, Group.Subjects[0].Id});
    Pending.Add({{Incident, 1}, 0, Group.Subjects[0].Id});
    const int32 Causes = Pending.Num();
    int32 Replays = 0;
    for (int32 Cursor = 0; Cursor < Pending.Num(); ++Cursor) {
        const FDelivery Step = Pending[Cursor];
        const int32 Index = Step.Grant;
        if (!Group.Matches(Index) || Group.Subjects[Index].Id != Step.Recipient) return false;
        bool bReplay = false;
        Applied.Add(Step, &bReplay);
        if (bReplay) {
            ++Replays;
            continue;
        }
        const auto& Grant = Grants[Index];
        const auto& Definition = *Grant.EffectToApply.GetDefaultObject();
        FGameplayEffectSpec Spec(&Definition, {}, 1.f);
        Spec.SetSetByCallerMagnitude(Grant.MagnitudeParameter, Grant.Magnitude);
        Spec.SetSetByCallerMagnitude(Grant.DurationParameter, Grant.Duration);
        Spec.CalculateModifierMagnitudes();
        auto& Receipt = Group.Ledger[Index];
        Receipt.Stacks = FMath::Min(Receipt.Stacks + 1, Definition.GetStackLimitCount());
        Spec.SetStackCount(Receipt.Stacks);
        Receipt.Current = FAggregator::StaticExecModOnBaseValue(Group.Subjects[Index].Base, Definition.Modifiers[0].ModifierOp,
            Spec.GetModifierMagnitude(0));
        const int32 Next = (Index + 1) % Grants.Num();
        Pending.Add({Step.Cause, Next, Group.Subjects[Next].Id});
    }
    for (int32 Index = 0; Index < Grants.Num(); ++Index) {
        const auto& Receipt = Group.Ledger[Index];
        if (!Test.TestTrue(TEXT("Independent facts reach each identity once"), Receipt.Stacks == Causes
                && Receipt.Current == Group.Subjects[Index].Base + Causes * Grants[Index].Magnitude)) return false;
    }
    Test.AddInfo(FString::Printf(TEXT("EffectStudy method=ring grants=%d facts=%d applied=%d suppressed_replays=%d hosts=%d"),
        Grants.Num(), Causes, Applied.Num(), Replays, Group.Living->NumActiveHusks()));
    return Test.TestEqual(TEXT("One replay per fact on return"), Replays, Causes)
        && Test.TestEqual(TEXT("No host used to evaluate the ring"), Group.Living->NumActiveHusks(), 0);
}

struct FPeriodicRow {
    FMythicEntityId Source;
    FGuid Activation;
    int32 Stacks = 0;
    float Amount = 0.f;
    float Health = 1.f;
    double Next = 0.;
    double End = 0.;
    int32 Pulses = 0;
    bool bImmediate = false;

    void Grant(const UGameplayEffect& Effect, const FMythicEntityId& Id, FGuid Action,
               float Magnitude, double Now, double Duration, double Interval) {
        Source = Id;
        Activation = Action;
        Stacks = FMath::Min(Stacks + 1, Effect.GetStackLimitCount());
        Amount = Magnitude;
        Next = Now + Interval;
        End = Now + Duration;
        bImmediate = Effect.bExecutePeriodicEffectOnApplication;
    }

    void Advance(double Now, double Interval) {
        if (!Stacks) return;
        int32 Due = bImmediate ? 1 : 0;
        bImmediate = false;
        while (Next <= FMath::Min(Now, End)) {
            ++Due;
            Next += Interval;
        }
        Pulses += Due;
        Health += Amount * Stacks * Due;
        if (Now >= End) Stacks = 0;
    }
};

class FPeriodicStudy final : public IAutomationLatentCommand {
    struct FStep {
        float Time;
        int32 Source = 0;
        float Amount = 0.f;
    };

    // Times are multiples of the period. The long step crosses two pulses before expiry.
    static constexpr FStep Steps[] = {
        {0.f, 1, 1.f}, {.17f}, {1.07f}, {1.51f, 2, 2.f}, {1.78f}, {2.62f},
        {2.91f, 1, .5f}, {3.17f}, {3.35f, 2, 1.5f}, {3.7f}, {6.10f}, {6.48f},
        {6.7f, 1, 2.f}, {6.83f}, {7.81f, -1}, {9.56f}, {10.1f}
    };

    FAutomationTestBase& Test;
    FCohort Group;
    FPeriodicRow Candidate;
    const UGameplayEffect* Effect = nullptr;
    UMythicAbilitySystemComponent* Reference = nullptr;
    TArray<UMythicAbilitySystemComponent*> Sources;
    FActiveGameplayEffectHandle Handle;
    FDelegateHandle Listener;
    double Interval = 0.;
    int32 Count = 0;
    int32 Frame = 0;
    bool bAttributed = true;

    bool Start() {
        if (!Group.Create(3, 0)) return false;
        auto* Class = LoadClass<UGameplayEffect>(nullptr,
            TEXT("/Game/Mythic/GAS/Effects/GE_PeriodicHeal.GE_PeriodicHeal_C"));
        if (!Class) return false;
        Effect = Class->GetDefaultObject<UGameplayEffect>();
        Interval = Effect->Period.GetValueAtLevel(1.f);
        if (!(Interval > 0.) || Effect->Modifiers.Num() != 1 || Effect->GetGrantedTags().IsEmpty()
            || Effect->Modifiers[0].Attribute != UMythicAttributeSet_Life::GetHealthAttribute()
            || Effect->GetStackingType() != EGameplayEffectStackingType::AggregateByTarget
            || Effect->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack
            || Effect->StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::ResetOnSuccessfulApplication
            || Effect->StackDurationRefreshPolicy != EGameplayEffectStackingDurationPolicy::RefreshOnSuccessfulApplication) return false;
        Reference = Group.Fixture.Combatant();
        // A numeric reference has no presentation target for the particle cue.
        Reference->bSuppressGameplayCues = true;
        Reference->SetNumericAttributeBase(Effect->Modifiers[0].Attribute, Candidate.Health);
        Sources = {Group.Fixture.Combatant(), Group.Fixture.Combatant()};
        Listener = Reference->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
            [this](UAbilitySystemComponent* Source, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Applied) {
                const auto* Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
                const int32 Index = Sources.IndexOfByKey(Source);
                bAttributed &= Index != INDEX_NONE && Applied == Handle && Context && Context->StatusSource == Candidate.Source
                    && Context->SourceActivationId == Candidate.Activation && Group.Subjects[Index + 1].Id == Candidate.Source
                    && Spec.GetStackCount() == Candidate.Stacks;
                ++Count;
            });
        // The packaged game loop would consume the timer manager's tick before the test step.
        Group.Fixture.World->SetShouldTick(false);
        Group.Fixture.World->GetWorldSettings()->MaxUndilatedFrameTime = 4.f * Interval;
        Group.Fixture.World->GetTimerManager().Tick(0.f);
        return true;
    }

    bool Step(const FStep& Item) {
        const double Time = Item.Time * Interval;
        if (Frame > 0) {
            const float Delta = Time - Steps[Frame - 1].Time * Interval;
            Group.Fixture.World->Tick(LEVELTICK_TimeOnly, Delta);
            Group.Fixture.World->GetTimerManager().Tick(Delta);
            Candidate.Advance(Time, Interval);
        }
        if (!Matches()) return false;
        if (Item.Source < 0) {
            if (!Reference->RemoveActiveGameplayEffect(Handle)) return false;
            Candidate.Stacks = 0;
        } else if (Item.Source > 0) {
            auto* Source = Sources[Item.Source - 1];
            const float Duration = 3.f * Interval;
            auto Context = Source->MakeEffectContext();
            auto* Data = FMythicGameplayEffectContext::ExtractEffectContext(Context);
            if (!Data || !Group.Matches(Item.Source)) return false;
            Data->StatusSource = Group.Subjects[Item.Source].Id;
            Data->SourceActivationId = FGuid::NewGuid();
            Candidate.Grant(*Effect, Data->StatusSource, Data->SourceActivationId, Item.Amount, Time, Duration, Interval);
            const FModifierTrial Trial{*Effect, Effect->Modifiers[0], Item.Amount, Duration};
            Handle = Source->ApplyGameplayEffectSpecToTarget(Trial.MakeSpec(Context), Reference);
            if (!Handle.IsValid()) return false;
        }
        return !Item.Source || Matches();
    }

    bool Matches() {
        const float Health = Reference->GetNumericAttribute(Effect->Modifiers[0].Attribute);
        const int32 Stacks = Handle.IsValid() ? Reference->GetCurrentStackCount(Handle) : 0;
        const auto& Tags = Effect->GetGrantedTags();
        const bool bTagsMatch = Candidate.Stacks ? Reference->HasAllMatchingGameplayTags(Tags)
            : !Reference->HasAnyMatchingGameplayTags(Tags);
        if (Group.Matches(0) && bAttributed && bTagsMatch && Stacks == Candidate.Stacks && Count == Candidate.Pulses
            && FMath::IsNearlyEqual(Health, Candidate.Health)) return true;
        Test.AddError(FString::Printf(TEXT("Step %d, health=%g/%g pulses=%d/%d stacks=%d/%d tags=%d source=%d"),
            Frame, Health, Candidate.Health, Count, Candidate.Pulses, Stacks, Candidate.Stacks, bTagsMatch, bAttributed));
        return false;
    }

public:
    explicit FPeriodicStudy(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (!Frame && !Test.TestTrue(TEXT("Shipped periodic effect and Mass identities"), Start())) return true;
        const bool bPassed = Test.TestTrue(TEXT("Periodic reference and scheduled result"), Step(Steps[Frame]));
        if (bPassed && ++Frame < UE_ARRAY_COUNT(Steps)) return false;
        Reference->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(Listener);
        if (bPassed) {
            Test.TestEqual(TEXT("No Mass host acquired"), Group.Living->NumActiveHusks(), 0);
            Test.AddInfo(FString::Printf(TEXT("EffectStudy method=periodic steps=%d pulses=%d health=%g immediate=%d"),
                Frame, Count, Candidate.Health, Effect->bExecutePeriodicEffectOnApplication));
        }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassEffectStackTest, "Mythic.GAS.MassExperiment.StackedModifiers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassEffectStackTest::RunTest(const FString&) {
    using namespace MythicEffectStudy;
    FCohort Group;
    if (!TestNotNull(TEXT("Test world"), Group.Fixture.World)) return false;
    const int32 Slots = UMythicPopulationSettings::Get().EmbodimentPool.HuskLimit(Group.Fixture.World->GetNetMode());
    int32 Count = Slots + 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    int32 Available = Slots;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
    int32 Repeats = 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    if (Available < 0 || Available > Slots || Repeats <= 0 || Count <= 0 || Count > MAX_int32 - Slots) return false;
    auto* Class = LoadClass<UGameplayEffect>(nullptr, PowerStack);
    if (!TestNotNull(TEXT("The shipped stacking buff loads"), Class)) return false;
    const UGameplayEffect& Def = *Class->GetDefaultObject<UGameplayEffect>();
    if (!TestTrue(TEXT("Shared caller magnitude with target stacking"), HasSharedModifier(Def)
        && Def.GetStackingType() == EGameplayEffectStackingType::AggregateByTarget
        && Def.Modifiers[0].Attribute == UMythicAttributeSet_Offense::GetPowerAttribute())) return false;
    const FModifierTrial Trial{Def, Def.Modifiers[0], 2.5f, 60.f};
    if (!TestTrue(TEXT("Spawn Mass recipients and unrelated holders"), Group.Create(Count, Slots - Available))
        || !TestEqual(TEXT("Requested occupancy"), Group.Living->NumActiveHusks(), Slots - Available)
        || !Group.CheckRecipients(*this) || !Group.Pin(*this, Slots)) return false;
    auto* Source = Group.Fixture.Combatant();
    const uint64 Before = FPlatformMemory::GetStats().UsedPhysical;
    const double Start = FPlatformTime::Seconds();
    Group.Provision(Trial.Modifier.Attribute);
    const double SetupMs = (FPlatformTime::Seconds() - Start) * 1000.;
    const int64 Delta = int64(FPlatformMemory::GetStats().UsedPhysical) - int64(Before);
    AddInfo(FString::Printf(TEXT("EffectStudy actors=%d provision_ms=%.5f process_delta_bytes=%lld rows_bytes=%llu"),
        Count, SetupMs, Delta, Group.Ledger.GetAllocatedSize()));
    enum class EMethod { GAS, Batch, Aggregator, Count };
    constexpr int32 Methods = static_cast<int32>(EMethod::Count);
    const auto Run = [&](EMethod Method) {
        if (Method == EMethod::GAS) {
            return Replay(*this, Group, Trial, TEXT("GAS"), [&] { Trial.ApplyFullGas(Group, *Source); },
                          [&] { Trial.RemoveFullGas(Group); });
        }
        const bool bShared = Method == EMethod::Batch;
        return Replay(*this, Group, Trial, bShared ? TEXT("Batch") : TEXT("Aggregator"),
                      [&] { Trial.ApplyMass(Group, bShared); }, [&] { Trial.RemoveMass(Group); });
    };
    for (int32 Pass = 0; Pass < Repeats; ++Pass) {
        for (int32 Offset = 0; Offset < Methods; ++Offset) {
            if (!Run(static_cast<EMethod>((Pass % Methods + Offset) % Methods))) return false;
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassLineageStudy, "Mythic.GAS.MassExperiment.Propagation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassLineageStudy::RunTest(const FString&) {
    using namespace MythicEffectStudy;
    FAbilityCombatFixture Fixture;
    auto* Buff = LoadClass<UGameplayEffect>(nullptr, PowerStack);
    auto* Class = LoadClass<UMythicGA_Triggered>(nullptr,
        TEXT("/Game/Mythic/Itemization/Talents/Abilities/TGA_Graveburst.TGA_Graveburst_C"));
    if (!Buff || !Class) return false;

    const auto& Definition = *Buff->GetDefaultObject<UGameplayEffect>();
    int32 Length = Definition.GetStackLimitCount() + 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyHops="), Length);
    if (Length <= 0 || Definition.Modifiers.Num() != 1) return false;
    TArray<UMythicAbilitySystemComponent*> Listeners;
    TArray<FMythicTriggerSpec> Grants;
    const auto Attribute = Definition.Modifiers[0].Attribute;
    for (int32 Index = 0; Index < Length; ++Index) {
        auto* Player = Fixture.World->SpawnActor<AMythicPlayerState>();
        InitializeAbilityTestPlayer(Player);
        auto* ASC = Player->GetMythicAbilitySystemComponent();
        const auto Handle = ASC->GiveAbility(FGameplayAbilitySpec(Class, 1, INDEX_NONE, Player));
        auto* Spec = ASC->FindAbilitySpecFromHandle(Handle);
        auto* Talent = Spec ? Cast<UMythicGA_Triggered>(Spec->GetPrimaryInstance()) : nullptr;
        if (!Talent || Talent->Triggers.IsEmpty()) return false;
        const auto Event = Talent->Triggers[0].TriggerEvent;
        if (!Event.IsValid()) return false;
        // Changing one instance isolates event delivery from rolls, facing and target selection.
        Talent->Triggers.Reset();
        auto& Clause = Talent->Triggers.AddDefaulted_GetRef();
        Clause.TriggerEvent = Event;
        Clause.Target = EMythicTriggerTarget::Self;
        Clause.EffectToApply = Buff;
        Clause.MagnitudeParameter = GAS_SETBYCALLER_GENERIC;
        Clause.Magnitude = Index + 1;
        Clause.DurationParameter = GAS_SETBYCALLER_DURATION;
        Clause.Duration = 60.f;
        if (!Spec->IsActive() && !ASC->TryActivateAbility(Handle)) return false;
        Grants.Add(Clause);
        Listeners.Add(ASC);
    }
    FGameplayEffectContextHandle Parent = Listeners[0]->MakeEffectContext();
    auto* Root = FMythicGameplayEffectContext::ExtractEffectContext(Parent);
    if (!Root) return false;
    const auto Activation = FGuid::NewGuid();
    Root->SourceActivationId = Activation;
    int32 Delivered = 0;
    for (int32 Index = 0; Index < Length; ++Index) {
        auto* ASC = Listeners[Index];
        int32 Applications = 0;
        FGameplayEffectContextHandle Next;
        const auto Hook = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
            [&](UAbilitySystemComponent*, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle) {
                if (Spec.Def != &Definition) return;
                Next = Spec.GetContext();
                ++Applications;
            });
        FGameplayEventData Event;
        Event.ContextHandle = Parent;
        Event.EventTag = Grants[Index].TriggerEvent;
        Event.Instigator = ASC->GetOwnerActor();
        const float Before = ASC->GetNumericAttribute(Attribute);
        ASC->HandleGameplayEvent(Event.EventTag, &Event);
        ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Hook);
        if (Applications == 0) break;
        const auto* Child = FMythicGameplayEffectContext::ExtractEffectContext(Next);
        if (!TestTrue(TEXT("One application at each visited grant preserves lineage"), Applications == 1 && Child
                && Child->SourceActivationId == Activation && Child->ReactionGeneration == Index + 1
                && ASC->GetNumericAttribute(Attribute) == Before + float(Index + 1))) return false;
        ++Delivered;
        Parent = Next;
    }
    AddInfo(FString::Printf(TEXT("EffectStudy control=distinct_listeners requested=%d delivered=%d blocked=%d"),
        Length, Delivered, Length - Delivered));
    return TestTrue(TEXT("An independent first grant can apply the effect"), Delivered > 0)
        && ReplayRing(*this, Grants, Activation);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassBuffCatalogueStudy, "Mythic.GAS.MassExperiment.BuffCatalogue",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassBuffCatalogueStudy::RunTest(const FString&) {
    using namespace MythicEffectStudy;
    FAbilityCombatFixture Fixture;
    auto* Reference = Fixture.Combatant();
    Reference->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(Reference->GetOwnerActor()));
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TSet<FTopLevelAssetPath> Effects;
    Registry.GetDerivedClassNames({UGameplayEffect::StaticClass()->GetClassPathName()}, {}, Effects);
    auto Ordered = Effects.Array();
    Ordered.Sort([](const auto& A, const auto& B) { return A.ToString() < B.ToString(); });
    FBuffAudit Audit;
    int32 Classes = 0;
    for (const auto& Path : Ordered) {
        if (!Path.ToString().StartsWith(TEXT("/Game/Mythic/GAS/Effects/Buffs/"))) continue;
        auto* Class = LoadClass<UGameplayEffect>(nullptr, *Path.ToString());
        if (!Class) return false;
        const auto& Effect = *Class->GetDefaultObject<UGameplayEffect>();
        if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration) continue;
        if (!HasSharedModifier(Effect)) {
            AddInfo(FString::Printf(TEXT("Separate lifecycle comparison required for %s"), *Path.ToString()));
            continue;
        }
        for (const float Amount : {-0.25f, 0.125f, 2.5f}) {
            if (!Audit.Exercise(*this, *Reference, Effect, Amount)) return false;
        }
        ++Classes;
    }
    AddInfo(FString::Printf(TEXT("EffectStudy method=buffs classes=%d stages=%d differing_before_attribute_rules=%d"),
        Classes, Audit.Stages, Audit.NeedsClamp));
    return TestTrue(TEXT("The catalogue includes attributes with their own rules"), Classes > 0 && Audit.NeedsClamp > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassBoundedBuffStudy, "Mythic.GAS.MassExperiment.ChangingMaximum",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassBoundedBuffStudy::RunTest(const FString&) {
    using namespace MythicEffectStudy;
    using FUtility = UMythicAttributeSet_Utility;
    FAbilityCombatFixture Fixture;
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
    auto Shared = Trial.MakeSpec({});
    Shared.CalculateModifierMagnitudes();
    auto* Scratch = NewObject<FUtility>();
    int32 Checks = 0;
    int32 Differing = 0;
    for (const float Base : {Limit / 4.f, Limit * 1.25f}) {
        auto* Reference = Fixture.Combatant();
        Reference->AddAttributeSetSubobject(NewObject<FUtility>(Reference->GetOwnerActor()));
        Reference->SetNumericAttributeBase(Attribute, Base);
        const auto Handle = Reference->ApplyGameplayEffectSpecToSelf(Trial.MakeSpec(Reference->MakeEffectContext()));
        if (!Handle.IsValid()) return false;
        const auto Compare = [&](float Cap, bool bActive) {
            Reference->SetNumericAttributeBase(Maximum, Cap);
            Scratch->InitMaxCooldownReduction(Cap);
            const float Raw = bActive ? Trial.Evaluate(Base, Shared.GetModifierMagnitude(0)) : Base;
            const float Expected = FMath::Min(Raw, Cap);
            const float Actual = Reference->GetNumericAttribute(Attribute);
            const float Candidate = Scratch->ClampCurrentValue(Attribute, Raw, nullptr);
            if (!FMath::IsNearlyEqual(Defaults->ClampCurrentValue(Attribute, Raw, nullptr), Expected)) ++Differing;
            ++Checks;
            return TestTrue(FString::Printf(TEXT("base=%g maximum=%g active=%d GAS=%g candidate=%g expected=%g"),
                Base, Cap, bActive, Actual, Candidate, Expected),
                Reference->GetNumericAttributeBase(Attribute) == Base && FMath::IsNearlyEqual(Actual, Expected)
                && FMath::IsNearlyEqual(Candidate, Expected));
        };
        for (const float Cap : {Limit, Limit / 8.f, Limit * 1.5f, Limit / 2.f}) {
            if (!Compare(Cap, true)) return false;
        }
        if (!Reference->RemoveActiveGameplayEffect(Handle) || !Compare(Limit / 2.f, false)
            || !Compare(Limit * 1.5f, false) || !Compare(Limit, false)) return false;
    }
    AddInfo(FString::Printf(TEXT("EffectStudy method=limits stages=%d differing_with_defaults=%d"), Checks, Differing));
    return TestTrue(TEXT("Default bounds would change a result"), Differing > 0);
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
