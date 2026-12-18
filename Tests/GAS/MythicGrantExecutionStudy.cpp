#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/GAS/MythicGrantStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicGrantStudy {
using UE::MassAbilities::FReactionCause;
using UE::MassAbilities::FReactionResponse;

struct FGrant {
    FMythicEntityId Owner;
    FMythicTriggerSpec Rule;
    uint32 Branch = 0;
    FStatusReaction Reaction;

    bool Bind(FAutomationTestBase &Test) {
        FText Error;
        if (Reaction.Bind(Rule, Error)) return true;
        Test.AddError(Error.ToString());
        return false;
    }

    template<typename ApplyType>
    EDelivery Deliver(const FCohort &Group, const FMythicEntityId &Source, int32 Victim, double Time,
            FReactionCause Cause, ApplyType &&Apply) {
        if (Source != Owner) return EDelivery::Revoked;
        // Each subject has one life in this batch. Sibling deaths can share an incident.
        const UE::MassAbilities::FReactionEvent Event{Reaction.Grant.Owner, Participant(Group, Victim),
            Rule.TriggerEvent, uint64(Victim), FTimespan::FromSeconds(Time), 0.f, Cause};
        bool bValid = true;
        const auto Result = Reaction.Deliver(Event, {}, 1.f, 0.f, [](uint64) { checkNoEntry(); return 0.f; },
            [&](const FReactionResponse &Response) {
                bValid = Response.Target == Event.Other && Response.Tag == Rule.StatusToApply && Response.Duration == Rule.Duration;
                return bValid && Apply(Response);
            });
        return bValid ? Result : EDelivery::Invalid;
    }
};

struct FApplication {
    int32 Victim;
    int32 Recipient;
    int32 Rank;
    double Time;
};

struct FDeath {
    int32 Subject;
    double Time;
};

struct FHistory {
    TArray<FApplication> Applications;
    TArray<FDeath> Deaths;
    TArray<FMythicStatusSpill> Groups;
    int32 Waves = 0;
    int32 Peak = 0;
    double WorstMs = 0.;
    double QueryMs = 0.;
    double ComposeMs = 0.;
    int32 Queries = 0;

    void Record(TConstArrayView<int32> Victims, double Time) {
        ++Waves;
        Peak = FMath::Max(Peak, Victims.Num());
        for (const int32 Index : Victims) Deaths.Add({Index, Time});
    }

    void Append(int32 Victim, TConstArrayView<int32> Targets, double Time) {
        for (int32 Rank = 0; Rank < Targets.Num(); ++Rank) Applications.Add({Victim, Targets[Rank], Rank, Time});
    }
};

struct FSearch {
    struct FRegion {
        TArray<int32> Matches;
        int32 Wave = 0;
    };
    TMap<FIntVector, FRegion> Cells;
    float Radius = 0.f;
    TArray<int32> CheckedAt;
    int32 Queries = 0;
};

struct FTrial {
    static constexpr int32 Source = 0;
    static constexpr int32 FirstVictim = 1;
    FCohort Group;
    UMythicClockSubsystem *Clock = nullptr;
    const UMythicStatusEffectDefinition *Status = nullptr;
    UTalentDefinition *Talent = nullptr;
    FGrant Grant;
    TMap<FMythicEntityId, int32> Indices;
    TArray<FMythicCombatCapsule> Bodies;
    FMythicCombatQueryContext Query;
    TArray<int32> Unshared;
    TArray<UE::MassAbilities::FTargetIdentity> Identities;
    UE::MassAbilities::FTargetSelection Selection;
    int32 Held = 0;
    const FKey Incident{FGuid(1, 2, 3, 4), 0};

    bool LoadTalent() {
        auto *Registry = Group.Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
        if (!Registry) return false;
        for (auto [Def, Ability] : FTalent::Load()) {
            if (Ability->Triggers.Num() != 1) continue;
            const auto &Rule = Ability->Triggers[0];
            if (Rule.TriggerEvent != GAS_EVENT_KILL || Rule.Target != EMythicTriggerTarget::Other
                || Rule.Radius <= 0.f || Rule.Chance != 1.f || Rule.InternalCooldown > 0.f
                || Rule.EveryNthEvent > 1 || Rule.EffectToApply || !Rule.StatusToApply.IsValid()
                || Rule.Condition.RequiredFacing != EMythicTriggerFacing::Any
                || !UMythicGA_Triggered::PassesCondition(Rule.Condition, {}, {}, {}, {}, 1.f, 0.f)) continue;
            const auto *Kind = Registry->FindStatus(Rule.StatusToApply);
            const auto *GE = Kind ? Kind->EffectToApply.GetDefaultObject() : nullptr;
            if (!GE || GE->Period.GetValueAtLevel(1.f) <= 0.f || Kind->DamagePerTick.Min <= 0.f
                || GE->GetStackingType() != EGameplayEffectStackingType::AggregateBySource || GE->bFactorInStackCount) continue;
            Talent = Def;
            Status = Kind;
            Grant.Rule = Rule;
            Grant.Branch = GetTypeHash(Ability->GetClass()->GetPathName());
            return true;
        }
        return false;
    }

    bool Start(FAutomationTestBase &Test) {
        auto *World = Group.Fixture.World;
        if (!World || !LoadTalent()) return false;
        const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(World->GetNetMode());
        int32 Count = Grant.Rule.MaxTargets + 1;
        int32 Available = 0;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
        if (Available < 0 || Available > Slots || Count <= 0 || Count > MAX_int32 - Slots - 2) return false;
        Held = Slots - Available;
        float Clearance = Grant.Rule.Radius;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRadius="), Clearance);
        if (!FMath::IsFinite(Clearance) || Clearance <= 0.f) return false;
        if (!Group.Create(Count + 2, Held, true, FMath::Max(Grant.Rule.Radius, Clearance)) || !Group.CheckRecipients(Test)) return false;
        World->SetShouldTick(false);
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock) return false;
        Clock->SetPaused(true);
        Grant.Owner = Group.Subjects[Source].Id;
        const int32 Possible = Group.Subjects.Num();
        Identities.Reserve(Possible);
        Selection.Reserve(Possible, Grant.Rule.MaxTargets > 0 ? FMath::Min(Grant.Rule.MaxTargets, Possible) : Possible);
        const auto &Settings = GetDefault<UMythicCombatSettings>()->CombatQuery;
        for (const auto &Subject : Group.Subjects) {
            const int32 Index = Bodies.Add(FMythicCombatCapsule::ResolveForMassEntity(*Group.Manager, Subject.Entity, Settings));
            if (!Bodies.Last().IsValid() || !Group.Matches(Index)) return false;
            Indices.Add(Subject.Id, Index);
            Identities.Add({Participant(Group, Index), Subject.Id.GetAuthorityGuid()});
        }
        return Group.Living->NumActiveHusks() == Held && Indices.Num() == Group.Subjects.Num();
    }

    // A rounded impact distance can turn two different capsule surfaces into an identity tie.
    double SurfaceDistance(const FVector &Origin, int32 Index) const {
        const auto &Body = Bodies[Index];
        return FMath::Max(0., FVector::Dist(Origin, Body.ClosestAxisPoint(Origin)) - Body.Radius);
    }

    bool Select(int32 Victim, const FReactionResponse &Response, TArray<int32> &Recipients, FSearch *Search = nullptr, int32 Wave = 0) {
        Recipients.Reset();
        const float Radius = Response.Targets.Radius;
        if (Response.Target != Participant(Group, Victim) || !Selection.Begin(Response.Targets, Response.Target, Identities)) return false;
        const auto &Origin = Bodies[Victim].Center;
        const auto *Matches = Nearby(Origin, Radius, Search, Wave);
        if (!Matches) return false;
        const FGameplayTagContainer Tags;
        for (const int32 Index : *Matches) {
            const double Distance = SurfaceDistance(Origin, Index);
            if (Distance > Radius) continue;
            if (Selection.Offer(Index, Distance, Tags, {}) != UE::MassAbilities::ETargetResult::Candidate) return false;
        }
        Selection.Visit([&](const UE::MassAbilities::FTargetChoice &Choice) {
            const int32 Index = Choice.Index;
            const auto &Id = Group.Subjects[Index].Id;
            if (Participant(Group, Index) != Choice.Subject || Id.GetAuthorityGuid() != Choice.Identity) return false;
            const auto Allowed = [&] {
                return Group.Matches(Index) && UMythicCombatRelationshipLibrary::CanHarm(Group.Fixture.World, Grant.Owner, Id);
            };
            if (Search) {
                // A wave fixes membership and hostility before any of its effects are applied.
                int32 &Stamp = Search->CheckedAt[Index];
                if (FMath::Abs(Stamp) != Wave) Stamp = Allowed() ? Wave : -Wave;
                if (Stamp != Wave) return false;
            } else if (!Allowed()) return false;
            Recipients.Add(Index);
            return true;
        });
        return true;
    }

    const TArray<int32> *Nearby(FVector Center, float Radius, FSearch *Search, int32 Wave) {
        auto *Region = &Unshared;
        if (Search && Radius > 0.f) {
            const FIntVector Cell(FMath::FloorToInt32(Center.X / Radius), FMath::FloorToInt32(Center.Y / Radius),
                                  FMath::FloorToInt32(Center.Z / Radius));
            if (Radius != Search->Radius) {
                Search->Cells.Reset();
                Search->Radius = Radius;
            }
            // The snapshot fixes positions. Only deaths can remove a contact between waves.
            if (auto *Cached = Search->Cells.Find(Cell)) {
                if (Cached->Wave != Wave) {
                    Cached->Matches.RemoveAllSwap([&](int32 Index) {
                        const auto *Current = Query.FindSnapshot(Group.Subjects[Index].Entity);
                        return Current && Current->HasDeadTag();
                    }, EAllowShrinking::No);
                    Cached->Wave = Wave;
                }
                return &Cached->Matches;
            }
            auto &Fresh = Search->Cells.Add(Cell);
            Fresh.Wave = Wave;
            Region = &Fresh.Matches;
            // One sphere encloses every possible search in the cell, including its corners.
            const FVector Half(Radius * .5);
            Center = FVector(Cell) * Radius + Half;
            Radius = FMath::CeilToFloat(Radius + Half.Size());
        }
        if (Search) ++Search->Queries;
        Region->Reset();
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        Filter.SourceEntityId = Grant.Owner;
        const bool bValid = FMythicCombatQueryResolver::VisitMassSphere(Query, Center, Radius, Filter,
            [&](FMassEntityHandle Entity, const FMythicEntityId &Id) {
                const auto *Index = Indices.Find(Id);
                if (Index && Entity == Group.Subjects[*Index].Entity) Region->Add(*Index);
            });
        return bValid ? Region : nullptr;
    }

    TArray<int32> Expected(int32 Victim, const TBitArray<> &Dead) const {
        struct FCandidate {
            double Distance;
            int32 Index;
        };
        TArray<FCandidate> Candidates;
        const FVector Origin = Bodies[Victim].Center;
        for (int32 Index = 0; Index < Bodies.Num(); ++Index) {
            if (Index == Source || Dead[Index]) continue;
            const auto &Body = Bodies[Index];
            const double Height = FMath::Max(0., FMath::Abs(Origin.Z - Body.Center.Z) - (Body.HalfHeight - Body.Radius));
            const double Distance = FMath::Sqrt(FVector::DistSquared2D(Origin, Body.Center) + Height * Height) - Body.Radius;
            if (Distance > Grant.Rule.Radius || !UMythicCombatRelationshipLibrary::CanHarm(
                    Group.Fixture.World, Grant.Owner, Group.Subjects[Index].Id)) continue;
            Candidates.Add({FMath::Max(0., Distance), Index});
        }
        Candidates.Sort([&](const FCandidate &A, const FCandidate &B) {
            if (A.Distance != B.Distance) return A.Distance < B.Distance;
            return Group.Subjects[A.Index].Id.GetAuthorityGuid() < Group.Subjects[B.Index].Id.GetAuthorityGuid();
        });
        TArray<int32> Result;
        for (const auto &Candidate : Candidates) {
            if (Grant.Rule.MaxTargets > 0 && Result.Num() >= Grant.Rule.MaxTargets) break;
            Result.Add(Candidate.Index);
        }
        return Result;
    }

    bool Apply(UMythicAbilitySystemComponent &Sender, UMythicAbilitySystemComponent &Target,
               const FKey &Key, uint32 RollBranch) const {
        auto Input = Sender.MakeEffectContext();
        auto *Parent = FMythicGameplayEffectContext::ExtractEffectContext(Input);
        if (!Parent) return false;
        Parent->SourceRolls = Key;
        Parent->SourceActivationId = Key.IncidentId;
        Parent->RollBranch = RollBranch;
        auto *Actor = Sender.GetOwnerActor();
        return UMythicStatusRegistry::ApplyStatusEffect(&Target, Status, Actor, Actor, Grant.Rule.Duration, Input);
    }

    bool Kill(FAutomationTestBase &Test, bool bDetach) {
        if (!Grant.Bind(Test) || !Grant.Reaction.Give(Group, Source, Incident.IncidentId, 1)) return false;
        auto *Sender = Reference(Group, Source);
        auto *Root = Reference(Group, FirstVictim);
        auto *Actor = Root->GetOwnerActor();
        auto *Anchor = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(Anchor);
        Actor->AddInstanceComponent(Anchor);
        Anchor->RegisterComponent();
        Actor->SetActorLocation(Bodies[FirstVictim].Center);
        const auto Stats = Capture(Sender);
        const auto Handle = Sender->GiveAbility(FGameplayAbilitySpec(Talent->AbilityDef.Ability, 1, INDEX_NONE, Talent));
        const auto *Ability = Sender->FindAbilitySpecFromHandle(Handle);
        if (!Test.TestTrue(TEXT("Shipped grant activated"), Ability && Ability->IsActive())) return false;
        const auto Victim = Group.Subjects[FirstVictim];
        auto *Life = Actor->FindComponentByClass<UMythicLifeComponent>();
        int32 Deaths = 0;
        int32 Events = 0;
        FMythicEntityId Owner;
        FMythicEntityId Other;
        double When = 0.;
        const auto Died = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
            ++Deaths;
            Owner = Death.KillerId;
            Other = Death.VictimId;
            When = Death.WorldTime;
        });
        const auto Killed = Sender->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).AddLambda(
            [&](const FGameplayEventData *Event) {
                if (Event && Event->Target.Get() == Actor) ++Events;
            });
        ON_SCOPE_EXIT {
            Life->OnDeathResolved.Remove(Died);
            if (IsValid(Sender)) Sender->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).Remove(Killed);
        };
        const double Deadline = Clock->GetWorldTime() + Interval();
        Root->SetNumericAttributeBase(FLife::GetHealthAttribute(), StartingHealth());
        Root->SetNumericAttributeBase(FDefense::GetShieldAttribute(), 0.f);
        if (!Apply(*Sender, *Root, Incident, 0)) return false;
        if (bDetach && !Sender->GetOwnerActor()->Destroy()) return false;
        Clock->Restore(Deadline, false);
        if (!Root->ExecuteDueStatusPulses() || !Test.TestEqual(TEXT("Single terminal fact"), Deaths, 1)
            || !Test.TestEqual(TEXT("GAS kill event"), Events, bDetach ? 0 : 1)
            || !Test.TestEqual(TEXT("Terminal time"), When, Deadline, UE_DOUBLE_KINDA_SMALL_NUMBER)
            || Owner != Grant.Owner || Other != Victim.Id) return false;
        Query.Capture(*Group.Fixture.World);

        TBitArray<> Dead(false, Bodies.Num());
        Dead[FirstVictim] = true;
        Query.MarkEntityDead(Victim.Entity);
        const auto Wanted = Expected(FirstVictim, Dead);
        if (!Test.TestFalse(TEXT("Nearby eligible subjects"), Wanted.IsEmpty())) return false;
        TArray<int32> Selected;
        const auto Deliver = [&](FMythicEntityId Id) {
            return Grant.Deliver(Group, Id, FirstVictim, When, {}, [&](const FReactionResponse &Response) {
                return Select(FirstVictim, Response, Selected) && !Selected.IsEmpty();
            });
        };
        if (Deliver(Other) != EDelivery::Revoked || Deliver(Owner) != EDelivery::Applied
            || Deliver(Owner) != EDelivery::Replay) return false;
        auto &Runtime = Grant.Reaction.Runtime;
        const auto Original = Grant.Reaction.Grant;
        if (!Runtime.Revoke(Original)) return false;
        const auto Replacement = Runtime.Give(Original.Owner, Original.Id, Grant.Reaction.Definition);
        if (Runtime.Revoke(Original) || Deliver(Owner) != EDelivery::Replay || !Runtime.Revoke(Replacement)) return false;
        if (!Test.TestTrue(TEXT("One choice per eligible identity in distance order"), Wanted == Selected)) return false;

        int32 Applied = 0;
        for (int32 Index : Selected) {
            const auto &Subject = Group.Subjects[Index];
            if (!Test.TestNull(TEXT("No recipient lease"), Group.Living->FindHusk(Subject.Entity))) return false;
            FMythicStatusSpill Row;
            Row.Source = Owner;
            FGameplayEffectSpec Spec;
            if (!Compose(Row, Spec, *Status, Grant.Rule.Duration, 0., Incident, Stats, HashCombine(Grant.Branch, Applied))) return false;
            FMythicConditionValues State;
            State.Subject = Subject.Id;
            State.MaxHealth = State.Health.Value = Row.Damage * 2.f;
            const FMythicStatusProjection Result(State, MakeArrayView(&Row, 1), {}, Row.FirstPulse);
            if (Result.LethalGroup != INDEX_NONE || !FMath::IsNearlyEqual(Result.Health, Row.Damage)) return false;
            ++Applied;
        }
        Test.AddInfo(FString::Printf(TEXT("GrantStudy talent=%s held=%d detached=%d deaths=%d asc_events=%d eligible=%d projected=%d"),
            *Talent->GetName(), Held, bDetach, Deaths, Events, Wanted.Num(), Applied));
        return Test.TestEqual(TEXT("Projection without borrowing"), Group.Living->NumActiveHusks(), Held);
    }

    float StartingHealth() const { return Status->DamagePerTick.Min * .5f; }

    double Interval() const { return Status->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f); }

    void Plan(FHistory &Oracle) const {
        TBitArray<> Dead(false, Bodies.Num());
        TArray<int32> Victims = {FirstVictim};
        double Time = Interval();
        while (!Victims.IsEmpty()) {
            Oracle.Record(Victims, Time);
            for (int32 Index : Victims) Dead[Index] = true;
            TBitArray<> Wounded(false, Bodies.Num());
            for (int32 Index : Victims) {
                const auto Targets = Expected(Index, Dead);
                Oracle.Append(Index, Targets, Time);
                for (int32 Target : Targets) Wounded[Target] = true;
            }
            Victims.Reset();
            for (TConstSetBitIterator<> It(Wounded); It; ++It) Victims.Add(It.GetIndex());
            Time += Interval();
        }
    }

    FKey Cause(const FApplication &Hit) const {
        return {Incident.IncidentId, static_cast<uint32>(Hit.Victim)};
    }

    uint32 Branch(const FApplication &Hit) const {
        return HashCombine(HashCombine(Grant.Branch, Hit.Victim), Hit.Rank);
    }

    bool Project(FHistory &Trace, const TSharedRef<FMythicAbilityActionSource> &Stats, bool bBatch) {
        if (!Grant.Reaction.Give(Group, Source, Incident.IncidentId, Bodies.Num())) return false;
        ON_SCOPE_EXIT { Grant.Reaction.Runtime.Revoke(Grant.Reaction.Grant); };
        TArray<FReactionCause> Causes;
        Causes.SetNum(Bodies.Num());
        const FPeriodicStatus Effect(*Status);
        const FMythicStatusRoll Roll(*Status, Origin(Stats, Incident, Grant.Branch), Grant.Rule.Duration, Effect.Limit);
        const float Health = StartingHealth();
        Trace.Groups.SetNum(Bodies.Num());
        auto &Initial = Trace.Groups[FirstVictim];
        Initial.Source = Grant.Owner;
        if (!Effect.Record(Initial, Incident, 0., Roll.Resolve(Incident, 0, 0, 0.f, -1.f))) return false;
        TArray<int32> Victims = {FirstVictim};
        TArray<int32> Targets;
        TArray<int32> Next;
        FSearch Search;
        if (bBatch) Search.CheckedAt.SetNumZeroed(Bodies.Num());
        Query.Capture(*Group.Fixture.World);
        while (!Victims.IsEmpty()) {
            const double Started = FPlatformTime::Seconds();
            double Time = 0.;
            for (int32 Index : Victims) {
                const auto &Row = Trace.Groups[Index];
                FMythicConditionValues State;
                State.Subject = Group.Subjects[Index].Id;
                State.MaxHealth = State.Health.Value = Health;
                const FMythicStatusProjection Pulse(State, MakeArrayView(&Row, 1), {}, Row.Remaining);
                if (Pulse.LethalGroup != 0 || Pulse.Elapsed <= 0. || (Time && Time != Pulse.Elapsed)) return false;
                Time = Pulse.Elapsed;
            }
            Trace.Record(Victims, Time);
            // The whole wave dies before any of its grants search for survivors.
            for (int32 Index : Victims) Query.MarkEntityDead(Group.Subjects[Index].Entity);
            Next.Reset();
            if (!Group.Matches(Source)) return false;
            for (int32 Index : Victims) {
                if (!Group.Matches(Index)) return false;
                bool bValid = true;
                const auto Apply = [&](const FReactionResponse &Response) {
                    if (Trace.Deaths.Num() == Bodies.Num() - 1) return false;
                    const double BeginQuery = FPlatformTime::Seconds();
                    const bool bShared = bBatch && Victims.Num() > 1;
                    if (!bShared) ++Search.Queries;
                    bValid = Select(Index, Response, Targets, bShared ? &Search : nullptr, Trace.Waves);
                    if (!bValid) return false;
                    const double BeginApply = FPlatformTime::Seconds();
                    Trace.QueryMs += (BeginApply - BeginQuery) * 1000.;
                    const int32 Begin = Trace.Applications.Num();
                    Trace.Append(Index, Targets, Time);
                    for (int32 Slot = Begin; Slot < Trace.Applications.Num(); ++Slot) {
                        const auto &Hit = Trace.Applications[Slot];
                        const int32 Recipient = Hit.Recipient;
                        auto &Row = Trace.Groups[Recipient];
                        if (!Row.Stacks) Next.Add(Recipient);
                        Row.Source = Grant.Owner;
                        Causes[Recipient] = Response.Cause;
                        const FKey Key = Cause(Hit);
                        const auto Values = Roll.Resolve(Key, Branch(Hit), Row.Stacks, Row.Damage, Row.Control.Get(-1.f));
                        if (!Effect.Record(Row, Key, Time, Values)) {
                            bValid = false;
                            return false;
                        }
                    }
                    Trace.ComposeMs += (FPlatformTime::Seconds() - BeginApply) * 1000.;
                    return !Targets.IsEmpty();
                };
                const auto Result = Grant.Deliver(Group, Trace.Groups[Index].Source, Index, Time, Causes[Index], Apply);
                if (!bValid || (Result != EDelivery::Applied && Result != EDelivery::Rejected)) return false;
            }
            Next.Sort();
            Swap(Victims, Next);
            Trace.WorstMs = FMath::Max(Trace.WorstMs, (FPlatformTime::Seconds() - Started) * 1000.);
        }
        Trace.Queries = Search.Queries;
        return Grant.Reaction.Batch.NumEvents() == Trace.Deaths.Num();
    }

    bool Execute(FAutomationTestBase &Test, const FHistory &Oracle, const FHistory &Trace) {
        for (int32 Index = 0; Index < Bodies.Num(); ++Index) {
            auto *ASC = Reference(Group, Index);
            Group.Components.Add(ASC);
            if (Index == Source) continue;
            ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), StartingHealth());
            ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), 0.f);
        }
        auto *Sender = Group.Components[Source];
        if (!Apply(*Sender, *Group.Components[FirstVictim], Incident, 0)) return false;
        const double Start = Clock->GetWorldTime();
        int32 Terminal = 0;
        int32 Events = 0;
        int32 Pulses = 0;
        bool bMatched = true;
        const auto Killed = Sender->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).AddLambda(
            [&](const FGameplayEventData *) { ++Events; });
        ON_SCOPE_EXIT { Sender->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_KILL).Remove(Killed); };
        int32 Applied = 0;
        for (int32 Index = 0; Index < Oracle.Deaths.Num(); ++Index) {
            const auto &Death = Oracle.Deaths[Index];
            if (!Index || Death.Time != Oracle.Deaths[Index - 1].Time) Clock->Restore(Start + Death.Time, false);
            auto *Target = Group.Components[Death.Subject];
            const auto &Row = Trace.Groups[Death.Subject];
            const auto &Id = Group.Subjects[Death.Subject].Id;
            auto *Life = Target->GetOwnerActor()->FindComponentByClass<UMythicLifeComponent>();
            const auto Listener = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Record) {
                ++Terminal;
                bMatched &= Record.KillerId == Row.Source && Record.VictimId == Id && Record.Status == Row.Status
                    && FMath::IsNearlyEqual(Record.WorldTime, Start + Row.FirstPulse, UE_DOUBLE_KINDA_SMALL_NUMBER);
            });
            const auto Periodic = Target->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
                [&](UAbilitySystemComponent *, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
                    ++Pulses;
                    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
                    bMatched &= Context && Context->StatusSource == Row.Source && Context->SourceActivationId == Row.Activation
                        && Context->SourceRolls == Row.Rolls && Context->RollBranch == Row.Branch && Context->ResolvedDamage.bAccepted
                        && Spec.GetStackCount() == Row.Stacks && FMath::IsNearlyEqual(
                            Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f), Row.Damage);
                });
            const bool bExecuted = Target->ExecuteDueStatusPulses();
            Life->OnDeathResolved.Remove(Listener);
            Target->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(Periodic);
            if (!bExecuted || !bMatched || Terminal != Pulses || Terminal != Events) {
                Test.AddError(FString::Printf(TEXT("GrantStudy at=%g subject=%d executed=%d match=%d deaths=%d pulses=%d events=%d"),
                    Death.Time, Death.Subject, bExecuted, bMatched, Terminal, Pulses, Events));
                return false;
            }
            if (Oracle.Deaths.IsValidIndex(Index + 1) && Oracle.Deaths[Index + 1].Time == Death.Time) continue;
            while (Oracle.Applications.IsValidIndex(Applied) && Oracle.Applications[Applied].Time == Death.Time) {
                const auto &Hit = Oracle.Applications[Applied++];
                if (!Apply(*Sender, *Group.Components[Hit.Recipient], Cause(Hit), Branch(Hit))) return false;
            }
        }
        return Test.TestEqual(TEXT("Every planned status application"), Applied, Oracle.Applications.Num())
            && Test.TestEqual(TEXT("One real lethal GAS pulse per death"), Terminal, Oracle.Deaths.Num());
    }

    bool Matches(FAutomationTestBase &Test, const FHistory &Oracle, const FHistory &Trace) const {
        if (!Test.TestEqual(TEXT("All distinct deaths"), Trace.Deaths.Num(), Oracle.Deaths.Num())
            || !Test.TestEqual(TEXT("All applications, including refreshes"), Trace.Applications.Num(), Oracle.Applications.Num())) return false;
        for (int32 Index = 0; Index < Oracle.Applications.Num(); ++Index) {
            const auto &A = Oracle.Applications[Index];
            const auto &B = Trace.Applications[Index];
            if (A.Victim != B.Victim || A.Recipient != B.Recipient || A.Rank != B.Rank || A.Time != B.Time) {
                const auto Describe = [&](int32 Victim, int32 Recipient) {
                    const double Distance = SurfaceDistance(Bodies[Victim].Center, Recipient);
                    return FString::Printf(TEXT("%d to %d (%s) distance=%.17g rounded=%.9g radius=%.9g"),
                        Victim, Recipient, *Group.Subjects[Recipient].Id.GetAuthorityGuid().ToString(), Distance, float(Distance), Bodies[Recipient].Radius);
                };
                Test.AddError(FString::Printf(TEXT("Application %d expected %s rank %d at %g, got %s rank %d at %g"),
                    Index, *Describe(A.Victim, A.Recipient), A.Rank, A.Time, *Describe(B.Victim, B.Recipient), B.Rank, B.Time));
                return false;
            }
        }
        for (int32 Index = 0; Index < Oracle.Deaths.Num(); ++Index) {
            const auto &A = Oracle.Deaths[Index];
            const auto &B = Trace.Deaths[Index];
            if (A.Subject != B.Subject || A.Time != B.Time) return false;
        }
        return true;
    }

    bool Chain(FAutomationTestBase &Test) {
        const auto Stats = Capture(nullptr);
        int32 Repeats = 1;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyDuration="), Grant.Rule.Duration);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyTargets="), Grant.Rule.MaxTargets);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRadius="), Grant.Rule.Radius);
        if (Repeats < 1 || !FMath::IsFinite(Grant.Rule.Duration) || !FMath::IsFinite(Grant.Rule.Radius)
            || Grant.Rule.Radius <= 0.f || Grant.Rule.MaxTargets < 0) return false;
        if (!Grant.Bind(Test)) return false;
        FHistory Oracle;
        Plan(Oracle);
        if (Oracle.Applications.IsEmpty()) return false;
        const int32 Actors = Group.Fixture.World->GetActorCount();
        FHistory Trace;
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            for (int32 Run = 0; Run < 2; ++Run) {
                const bool bBatch = (Pass + Run) % 2 != 0;
                Trace = {};
                const double Begin = FPlatformTime::Seconds();
                if (!Project(Trace, Stats, bBatch)) return false;
                const double Seconds = FPlatformTime::Seconds() - Begin;
                if (!Matches(Test, Oracle, Trace)) return false;
                Test.AddInfo(FString::Printf(TEXT("GrantStudy method=%s pass=%d projection_ms=%.4f worst_wave_ms=%.4f queries=%d search_ms=%.4f status_ms=%.4f"),
                    bBatch ? TEXT("shared") : TEXT("single"), Pass, Seconds * 1000., Trace.WorstMs, Trace.Queries, Trace.QueryMs, Trace.ComposeMs));
            }
        }
        if (!Test.TestEqual(TEXT("No actors added"), Group.Fixture.World->GetActorCount(), Actors)) return false;
        if (Group.Living->NumActiveHusks() != Held) return false;
        for (const auto &Subject : Group.Subjects) if (Group.Living->FindHusk(Subject.Entity)) return false;
        if (!Execute(Test, Oracle, Trace)) return false;
        Test.AddInfo(FString::Printf(TEXT("GrantStudy talent=%s held=%d candidates=%d limit=%d radius=%g waves=%d peak=%d applications=%d secondary=%d"),
            *Talent->GetName(), Held, Bodies.Num() - 2, Grant.Rule.MaxTargets, Grant.Rule.Radius, Trace.Waves,
            Trace.Peak, Trace.Applications.Num(), Trace.Deaths.Num() - 1));
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassGrantCredit, "Mythic.GAS.MassExperiment.RetainedGrant",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassGrantCredit::RunTest(const FString &) {
    for (bool bDetach : {false, true}) {
        MythicGrantStudy::FTrial Trial;
        if (!TestTrue(TEXT("Mass grant workload"), Trial.Start(*this))
            || !TestTrue(TEXT("Death reaches its original grant"), Trial.Kill(*this, bDetach))) return false;
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassGrantChain, "Mythic.GAS.MassExperiment.SecondaryKills",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassGrantChain::RunTest(const FString &) {
    MythicGrantStudy::FTrial Trial;
    return TestTrue(TEXT("Real talent and Mass recipients"), Trial.Start(*this))
        && TestTrue(TEXT("Propagation matches independent targets and live GAS"), Trial.Chain(*this));
}

#endif
