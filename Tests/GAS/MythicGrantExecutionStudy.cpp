#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Effects/MythicConditionCheckpoint.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Async/ParallelFor.h"
#include "MassAbilityCheckpoint.h"
#include "MassAbilityEffectRuntime.h"
#include "MassAbilitySequenceCheckpoint.h"
#include "Settings/MythicCombatSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tests/GAS/MythicChainStudy.h"
#include "Tests/GAS/MythicGrantStudy.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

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
    EDelivery Deliver(const FMassSubjects &Group, const FMythicEntityId &Source, int32 Victim, double Time,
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

struct FSearchStats {
    int32 Queries = 0;
    int64 Examined = 0;
    int32 Narrow = 0;
    int32 Retried = 0;
    int32 Prepared = 0;
    int32 Used = 0;
    SIZE_T Scratch = 0;
};

struct FHistory {
    TArray<FApplication> Applications;
    TArray<FDeath> Deaths;
    TArray<FMythicStatusSpill> Groups;
    int32 Waves = 0;
    int32 Peak = 0;
    FSearchStats Search;
    double WorstMs = 0.;
    double QueryMs = 0.;
    double ComposeMs = 0.;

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
        TArray<int32> Offsets;
        TArray<int32> Packed;
        FVector2D Min;
        double Step = 0.;
        double Reach = 0.;
        int32 Side = 0;

        int32 Cell(double Position, double Start) const {
            return FMath::FloorToInt32(FMath::Clamp((Position - Start) / Step, 0., double(Side - 1)));
        }

        void Partition(TConstArrayView<FMythicCombatCapsule> Bodies, int32 Wanted) {
            Side = FMath::FloorToInt32(FMath::Sqrt(double(Matches.Num()) / Wanted));
            if (Side <= 3) {
                Side = 1;
                return;
            }
            FBox2D Bounds(ForceInit);
            double Largest = 0.;
            for (const int32 Index : Matches) {
                Bounds += FVector2D(Bodies[Index].Center);
                Largest = FMath::Max(Largest, double(Bodies[Index].Radius));
            }
            Min = Bounds.Min;
            Reach = Bounds.GetSize().GetMax() / Side;
            // Measure from the event point to the recipient's surface. Only its radius extends the search.
            Step = Reach + Largest + UE_DOUBLE_KINDA_SMALL_NUMBER;
            Offsets.Reset();
            Offsets.SetNumZeroed(Side * Side + 1);
            const auto Bucket = [&](int32 Index) {
                const auto &P = Bodies[Index].Center;
                return Cell(P.X, Min.X) + Side * Cell(P.Y, Min.Y);
            };
            for (int32 Index : Matches) ++Offsets[Bucket(Index)];
            for (int32 I = 1; I < Offsets.Num(); ++I) Offsets[I] += Offsets[I - 1];
            Packed.SetNumUninitialized(Matches.Num(), EAllowShrinking::No);
            for (int32 Index : Matches) Packed[--Offsets[Bucket(Index)]] = Index;
        }

        void Gather(const FVector &Center, TArray<int32> &Out) const {
            Out.Reset();
            const int32 X = Cell(Center.X, Min.X);
            const int32 Y = Cell(Center.Y, Min.Y);
            const int32 Left = FMath::Max(0, X - 1);
            const int32 Right = FMath::Min(Side, X + 2);
            for (int32 Row = FMath::Max(0, Y - 1); Row <= FMath::Min(Side - 1, Y + 1); ++Row) {
                const int32 First = Offsets[Row * Side + Left];
                Out.Append(Packed.GetData() + First, Offsets[Row * Side + Right] - First);
            }
        }
    };
    static FIntVector CellFor(const FVector &Center, float Radius) {
        return {FMath::FloorToInt32(Center.X / Radius), FMath::FloorToInt32(Center.Y / Radius),
            FMath::FloorToInt32(Center.Z / Radius)};
    }

    TMap<FIntVector, FRegion> Cells;
    float Radius = 0.f;
    TArray<int32> CheckedAt;
    TBitArray<> Killed;
    TArray<int32> Near;
    FSearchStats Stats;
};

struct FTimedChain {
    using FRuntime = UE::MassAbilities::FEffectRuntime;

    struct FJob {
        int32 Slot;
        int32 Response;
    };

    struct FPartition {
        explicit FPartition(const FMassAbilityProgram &Layout) : Effects(Layout) {}
        FRuntime Effects;
        TArray<FJob> Jobs;
        bool bSucceeded = true;
    };

    FMassAbilityProgram Program;
    TArray<TUniquePtr<FPartition>> Partitions;
    TArray<FReactionResponse> Responses;
    TArray<UE::MassAbilities::FModifierValue> Health;
    TArray<uint64> Last;
    UE::MassAbilities::FParticipant Owner;
    FTimespan Period = FTimespan::Zero();
    FGameplayTag Tag;
    int32 SourceIndex = INDEX_NONE;
    int32 Seed = INDEX_NONE;
    int32 Pulses = 0;
    TBitArray<> Unavailable;
    int32 Skipped = 0;

    FPartition &For(int32 Target) { return *Partitions[Target % Partitions.Num()]; }

    int32 Num() const {
        int32 Total = 0;
        for (const auto &Part : Partitions) Total += Part->Effects.Num();
        return Total;
    }

    FTimespan GetTime() const { return Partitions[0]->Effects.GetTime(); }

    SIZE_T WorkingSize() const {
        SIZE_T Bytes = Partitions.GetAllocatedSize() + Responses.GetAllocatedSize();
        for (const auto &Part : Partitions) {
            Bytes += sizeof(FPartition) + Part->Jobs.GetAllocatedSize() + Part->Effects.GetWorkingSize();
        }
        return Bytes;
    }

    template<typename ApplyType>
    bool Flush(ApplyType &&Apply) {
        if (Responses.IsEmpty()) return true;
        ParallelFor(Partitions.Num(), [&](int32 Index) {
            auto &Part = *Partitions[Index];
            for (const auto Job : Part.Jobs) {
                if (!Apply(Job.Slot, Responses[Job.Response], &Part.Effects)) {
                    Part.bSucceeded = false;
                    return;
                }
            }
            Part.Jobs.Reset();
        });
        Responses.Reset();
        for (const auto &Part : Partitions) if (!Part->bSucceeded) return false;
        return true;
    }

    bool Prepare(const FPeriodicStatus &Status, float Duration, float InitialHealth, const FMassSubjects &Group,
            int32 Source, int32 First, FText &Error, int32 Requested) {
        SourceIndex = Source;
        Seed = First;
        Owner = Participant(Group, Source);
        Tag = Status.State;
        FMassAbilityParameter Balance{GAS_STATE_HEALTH, InitialHealth};
        Balance.Minimum = {EMassAbilityLimitMode::Fixed, 0.f, {}, true};
        FMassEffectSpec Spec;
        Spec.ApplicationTag = Status.Type;
        Spec.Lifetime = EMassEffectLifetime::Timed;
        Spec.Duration.Fixed = Duration;
        Spec.Period.Fixed = Status.Period;
        Spec.Group = EMassEffectGrouping::Source;
        Spec.Limit = Status.Limit;
        Spec.bScaleWithStacks = false;
        Spec.bResetPeriod = false;
        if (Tag.IsValid()) Spec.GrantedTags.AddTag(Tag);
        Spec.Outputs = {{Balance.Key, EMassAbilityOperation::AddBase, -1.f, {}, {}, true}};
        const auto Specs = MakeArrayView(&Spec, 1);
        if (!FMassAbilityAmount::ReadTime(Status.Period, Period) || Period.IsZero()
            || !Program.Compile(MakeArrayView(&Balance, 1), {}, Error, Specs)) return false;

        UE::MassAbilities::FModifierValue Base{};
        FMassAbilityWorkspace Work;
        if (!Program.Initialize({MakeArrayView(&Base, 1), {}}, {}, Work)) return false;
        const int32 Count = Group.Subjects.Num();
        Health.Init(Base, Count);
        Last.SetNumZeroed(Count);
        const int32 Parts = FMath::Min(Count, Requested);
        Partitions.Reserve(Parts);
        for (int32 I = 0; I < Parts; ++I) {
            auto &Effects = Partitions.Add_GetRef(MakeUnique<FPartition>(Program))->Effects;
            if (!Effects.Compile(Specs, Error)) return false;
            const int32 Size = 1 + (Count - 1 - I) / Parts;
            Effects.Reserve(Size, 1);
            Effects.ReserveCaptures(0, Size);
        }
        return true;
    }

    bool Apply(FRuntime &Effects, UE::MassAbilities::FEffectRequest Request, int32 Index,
            const FMythicStatusSpill &Row, float Duration) {
        using namespace UE::MassAbilities;
        if (Request.Definition != 0 || Request.Source != Owner || Health[Index].Current <= 0.f) return false;
        // The status roll already includes stacking. Each reapplication replaces the pulse's captured amount.
        Request.EventMagnitude = Row.Damage;
        Request.DurationOverride = Duration;
        if (Effects.Apply(Request, MakeArrayView(&Health[SourceIndex], 1)) != EEffectResult::Applied) return false;
        FEffectDelivery Delivery;
        if (!Effects.Poll(Effects.GetTime(), Delivery)) return false;
        const auto &Event = Delivery.Get();
        const auto &Spec = Event.Effect.Spec;
        const auto Expected = Event.PreviousStacks ? EEffectChange::Reapplied : EEffectChange::Applied;
        if (Event.Change != Expected || Spec.Source != Owner || Spec.Target != Request.Target || Spec.Stacks != Row.Stacks
            || Spec.Context != Request.Context || Event.PreviousContext != Last[Index] || Spec.Period != Period
            || !Resolve(Effects, Delivery, Index)) return false;
        Last[Index] = Request.Context;
        return !Tag.IsValid() || Effects.CountTag(Request.Target, Tag) == 1;
    }

    bool Resolve(FRuntime &Effects, const UE::MassAbilities::FEffectDelivery &Delivery, int32 Index, float Damage = 0.f) {
        FGameplayTag Signal;
        const float Before = Health[Index].Base;
        bool bChanged = false;
        if (!Effects.Resolve(Delivery, {MakeArrayView(&Health[Index], 1), {}}, {}, [&](int32 Slot, float &After) {
            bChanged = true;
            return Slot == 0 && FMath::IsNearlyEqual(After, Before - Damage);
        }, Signal)) return false;
        return bChanged == (Damage > 0.f) && !Signal.IsValid();
    }

    bool Drain(FRuntime &Effects, const FMassSubjects &Group, const FHistory &Trace, TArray<int32> &Victims, FTimespan Due) {
        using namespace UE::MassAbilities;
        FEffectDelivery Delivery;
        while (Effects.Poll(Due, Delivery)) {
            const auto &Event = Delivery.Get();
            const auto &Spec = Event.Effect.Spec;
            if (Event.Time != Due || Spec.Source != Owner) return false;
            const int32 Index = Spec.Context ? int32(uint32(Spec.Context)) : Seed;
            if (!Last.IsValidIndex(Index) || Last[Index] != Spec.Context || Spec.Target != Participant(Group, Index)) return false;
            if (Unavailable.Num() && Unavailable[Index]) {
                if (!Effects.Discard(Delivery)) return false;
                if (Event.Change == EEffectChange::Executed) {
                    if (!Effects.Remove(Event.Effect.Handle)) return false;
                    ++Skipped;
                } else if (Event.Change != EEffectChange::Removed) return false;
                continue;
            }
            if (!Group.Matches(Index)) return false;
            const auto &Row = Trace.Groups[Index];
            if (Event.Change == EEffectChange::Removed) {
                if (Health[Index].Current > 0.f || !Resolve(Effects, Delivery, Index)
                    || (Tag.IsValid() && Effects.CountTag(Spec.Target, Tag))) return false;
                continue;
            }
            if (Event.Change != EEffectChange::Executed || Row.Stacks != Spec.Stacks || Health[Index].Current <= 0.f
                || !Resolve(Effects, Delivery, Index, Row.Damage) || Health[Index].Current > 0.f
                || !Effects.Remove(Event.Effect.Handle)) return false;
            ++Pulses;
            Victims.Add(Index);
        }
        return Effects.Num() == 0 && Effects.GetTime() == Due;
    }

    bool Advance(const FMassSubjects &Group, const FHistory &Trace, TArray<int32> &Victims, double &Time) {
        const FTimespan Due = GetTime() + Period;
        const int32 Before = Skipped;
        Victims.Reset();
        for (const auto &Part : Partitions) {
            if (!Drain(Part->Effects, Group, Trace, Victims, Due)) return false;
        }
        Victims.Sort();
        Time = Due.GetTotalSeconds();
        return !Victims.IsEmpty() || Skipped > Before;
    }
};

struct FChain {
    static constexpr int32 Source = 0;
    static constexpr int32 FirstVictim = 1;
    FMassSubjects &Group;
    UWorld *World;
    const UMythicStatusEffectDefinition *Status = nullptr;
    UTalentDefinition *Talent = nullptr;
    FGrant Grant;
    TMap<FMythicEntityId, int32> Indices;
    TArray<FMythicCombatCapsule> Bodies;
    FMythicCombatQueryContext Query;
    FSearch::FRegion Unshared;
    TArray<UE::MassAbilities::FTargetIdentity> Identities;
    UE::MassAbilities::FTargetSelection Selection;
    const FKey Incident{FGuid(1, 2, 3, 4), 0};

    FChain(FMassSubjects &InGroup, UWorld *InWorld) : Group(InGroup), World(InWorld) {}

    bool LoadTalent() {
        auto *Registry = World->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
        if (!Registry) return false;
        return FTalent::VisitUntil([&](const FTalent &Entry) {
            const auto &[Def, Ability] = Entry;
            if (Ability->Triggers.Num() != 1) return false;
            const auto &Rule = Ability->Triggers[0];
            if (Rule.TriggerEvent != GAS_EVENT_KILL || Rule.Target != EMythicTriggerTarget::Other
                || Rule.Radius <= 0.f || Rule.Chance != 1.f || Rule.InternalCooldown > 0.f
                || Rule.EveryNthEvent > 1 || Rule.EffectToApply || !Rule.StatusToApply.IsValid()
                || Rule.Condition.RequiredFacing != EMythicTriggerFacing::Any
                || !UMythicGA_Triggered::PassesCondition(Rule.Condition, {}, {}, {}, {}, 1.f, 0.f)) return false;
            const auto *Kind = Registry->FindStatus(Rule.StatusToApply);
            const auto *GE = Kind ? Kind->EffectToApply.GetDefaultObject() : nullptr;
            if (!GE || GE->Period.GetValueAtLevel(1.f) <= 0.f || Kind->DamagePerTick.Min <= 0.f
                || GE->GetStackingType() != EGameplayEffectStackingType::AggregateBySource || GE->bFactorInStackCount) return false;
            Talent = Def;
            Status = Kind;
            Grant.Rule = Rule;
            Grant.Branch = GetTypeHash(Ability->GetClass()->GetPathName());
            return true;
        });
    }

    bool ReadTargeting() {
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyTargets="), Grant.Rule.MaxTargets);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRadius="), Grant.Rule.Radius);
        return FMath::IsFinite(Grant.Rule.Radius) && Grant.Rule.Radius > 0.f && Grant.Rule.MaxTargets >= 0;
    }

    bool BindSubjects() {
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
        return Indices.Num() == Group.Subjects.Num();
    }

    // A rounded impact distance can turn two different capsule surfaces into an identity tie.
    double SurfaceDistance(const FVector &Origin, int32 Index) const {
        const auto &Body = Bodies[Index];
        return FMath::Max(0., FVector::Dist(Origin, Body.ClosestAxisPoint(Origin)) - Body.Radius);
    }

    bool Collect(UE::MassAbilities::FTargetSelection &Selector, const UE::MassAbilities::FTargetRequest &Targets,
            int32 Victim, TConstArrayView<int32> Matches, double Radius) const {
        if (!Selector.Begin(Targets, Identities[Victim].Subject, Identities)) return false;
        const FVector &Origin = Bodies[Victim].Center;
        const FGameplayTagContainer Tags;
        for (int32 Index : Matches) {
            const double Distance = SurfaceDistance(Origin, Index);
            if (Distance > Radius) continue;
            if (Selector.Offer(Index, Distance, Tags, {}) != UE::MassAbilities::ETargetResult::Candidate) return false;
        }
        return true;
    }

    bool Eligible(int32 Index, FSearch *Search, int32 Wave) const {
        const auto &Id = Group.Subjects[Index].Id;
        if (Participant(Group, Index) != Identities[Index].Subject || Id.GetAuthorityGuid() != Identities[Index].Id) return false;
        const auto Allowed = [&] {
            return Group.Matches(Index) && UMythicCombatRelationshipLibrary::CanHarm(World, Grant.Owner, Id);
        };
        if (!Search) return Allowed();
        // A wave fixes membership and hostility before any of its effects are applied.
        int32 &Stamp = Search->CheckedAt[Index];
        if (FMath::Abs(Stamp) != Wave) Stamp = Allowed() ? Wave : -Wave;
        return Stamp == Wave;
    }

    bool Select(int32 Victim, const FReactionResponse &Response, TArray<int32> &Recipients,
            FSearch *Search = nullptr, int32 Wave = 0, TConstArrayView<int32> Prepared = {}) {
        const auto &Targets = Response.Targets;
        if (Response.Target != Participant(Group, Victim) || Response.Target != Identities[Victim].Subject) return false;
        if (Search && !Prepared.IsEmpty() && !Targets.Criteria && Targets.Radius == Grant.Rule.Radius
                && Targets.MaxTargets == Prepared.Num()) {
            Recipients.Reset();
            for (int32 Index : Prepared) {
                if (!Eligible(Index, Search, Wave)) break;
                Recipients.Add(Index);
            }
            if (Recipients.Num() == Prepared.Num()) {
                ++Search->Stats.Used;
                return true;
            }
        }
        const auto &Origin = Bodies[Victim].Center;
        auto *Region = Nearby(Origin, Targets.Radius, Search, Wave);
        if (!Region) return false;
        const auto Rank = [&](TConstArrayView<int32> Matches, double Radius) {
            if (!Collect(Selection, Targets, Victim, Matches, Radius)) return false;
            Recipients.Reset();
            Selection.Visit([&](const UE::MassAbilities::FTargetChoice &Choice) {
                if (!Eligible(Choice.Index, Search, Wave)) return false;
                Recipients.Add(Choice.Index);
                return true;
            });
            return true;
        };
        if (Search && Targets.Radius > 0.f && !Targets.Criteria && Targets.MaxTargets > 0) {
            if (!Region->Side) Region->Partition(Bodies, Targets.MaxTargets);
            if (Region->Side > 1) {
                Region->Gather(Origin, Search->Near);
                const double Reach = FMath::Min(double(Targets.Radius), Region->Reach);
                Search->Stats.Examined += Search->Near.Num();
                if (!Rank(Search->Near, Reach)) return false;
                if (Recipients.Num() == Targets.MaxTargets || Reach == Targets.Radius) {
                    ++Search->Stats.Narrow;
                    return true;
                }
                // A rejected or distant candidate can leave room for someone outside the inner sphere.
                ++Search->Stats.Retried;
            }
        }
        if (Search) Search->Stats.Examined += Region->Matches.Num();
        return Rank(Region->Matches, Targets.Radius);
    }

    FSearch::FRegion *Nearby(FVector Center, float Radius, FSearch *Search, int32 Wave) {
        auto *Region = &Unshared;
        if (Search && Radius > 0.f) {
            const auto Cell = FSearch::CellFor(Center, Radius);
            if (Radius != Search->Radius) {
                Search->Cells.Reset();
                Search->Radius = Radius;
            }
            // The snapshot fixes positions. Only deaths can remove a contact between waves.
            if (auto *Cached = Search->Cells.Find(Cell)) {
                if (Cached->Wave != Wave) {
                    if (Cached->Matches.RemoveAllSwap([&](int32 Index) {
                        return Search->Killed[Index];
                    }, EAllowShrinking::No)) Cached->Side = 0;
                    Cached->Wave = Wave;
                }
                return Cached;
            }
            auto &Fresh = Search->Cells.Add(Cell);
            Fresh.Wave = Wave;
            Region = &Fresh;
            // One sphere encloses every possible search in the cell, including its corners.
            const FVector Half(Radius * .5);
            Center = FVector(Cell) * Radius + Half;
            Radius = FMath::CeilToFloat(Radius + Half.Size());
        }
        if (Search) ++Search->Stats.Queries;
        Region->Matches.Reset();
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        Filter.SourceEntityId = Grant.Owner;
        const bool bValid = FMythicCombatQueryResolver::VisitMassSphere(Query, Center, Radius, Filter,
            [&](FMassEntityHandle Entity, const FMythicEntityId &Id) {
                const auto *Index = Indices.Find(Id);
                if (Index && Entity == Group.Subjects[*Index].Entity) Region->Matches.Add(*Index);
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
                    World, Grant.Owner, Group.Subjects[Index].Id)) continue;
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

    struct FSequence {
        const FPeriodicStatus Effect;
        const FMythicStatusRoll Roll;
        const FMythicStatusAmounts FirstRoll;
        FTimedChain *Timed;
        FSearch Search;
        TFunction<bool(TConstArrayView<int32>, double)> Publish;
        TArray<FReactionCause> Causes;
        TArray<int32> Victims{FirstVictim};
        TArray<int32> Targets;
        TArray<int32> Next;
        bool bBatch;

        FSequence(FChain &Chain, const TSharedRef<FMythicAbilityActionSource> &Stats, FTimedChain *Runtime, bool bShared)
            : Effect(*Chain.Status),
              Roll(*Chain.Status, Origin(Stats, Chain.Incident, Chain.Grant.Branch), Chain.Grant.Rule.Duration, Effect.Limit),
              FirstRoll(Roll.Resolve(Chain.Incident, 0, 0, 0.f, -1.f)), Timed(Runtime), bBatch(bShared) {}

        bool Pending() const { return Timed ? Timed->Num() > 0 : !Victims.IsEmpty(); }
    };

    bool Prepare(FSequence &Run, FText &Error, int32 EffectParts) {
        if (!Grant.Reaction.Give(Group, Source, Incident.IncidentId, Bodies.Num())) return false;
        Run.Causes.SetNum(Bodies.Num());
        if (Run.bBatch) {
            Run.Search.CheckedAt.SetNumZeroed(Bodies.Num());
            Run.Search.Killed.Init(false, Bodies.Num());
        }
        return !Run.Timed || Run.Timed->Prepare(Run.Effect, Run.FirstRoll.Duration, StartingHealth(), Group, Source, FirstVictim, Error, EffectParts);
    }

    bool Begin(FSequence &Run, FHistory &Trace, FText &Error, int32 EffectParts = 1) {
        Trace.Groups.SetNum(Bodies.Num());
        auto &Initial = Trace.Groups[FirstVictim];
        Initial.Source = Grant.Owner;
        if (!Run.Effect.Record(Initial, Incident, 0., Run.FirstRoll)) return false;
        if (!Prepare(Run, Error, EffectParts)) return false;
        return !Run.Timed || Run.Timed->Apply(Run.Timed->For(FirstVictim).Effects,
            {0, Run.Timed->Owner, Participant(Group, FirstVictim), 0}, FirstVictim, Initial, float(Initial.Remaining));
    }

    struct FPreparation {
        struct FWorker {
            UE::MassAbilities::FTargetSelection Selector;
            TArray<int32> Near;
            int64 Examined = 0;
            int32 Ranked = 0;
        };
        TArray<FWorker> Workers;
        TArray<int32> Choices;
        int32 Wanted = 0;

        TConstArrayView<int32> For(int32 Slot) const {
            if (!Wanted || Choices[Slot * Wanted] == INDEX_NONE) return {};
            return MakeArrayView(Choices.GetData() + Slot * Wanted, Wanted);
        }

        // Hostility and grant order can change the winners, so the game thread confirms every choice.
        bool Prepare(FChain &Chain, FSequence &Run, int32 Wave) {
            Wanted = 0;
            const auto &Rule = Chain.Grant.Rule;
            const int32 Jobs = Run.Victims.Num();
            const int32 Parts = FMath::Min(Workers.Num(), Jobs);
            const int64 Entries = int64(Jobs) * Rule.MaxTargets;
            // Avoid a quadratic buffer for wide attacks. The ordinary search handles every target.
            if (Parts < 2 || !Run.bBatch || Rule.MaxTargets <= 0 || Rule.Radius <= 0.f
                || Entries > MAX_int32 || SIZE_T(Entries) * sizeof(int32) > Chain.Bodies.Num() * sizeof(FMythicCombatCapsule)) return true;
            auto &Search = Run.Search;
            bool bPartitioned = false;
            for (int32 Victim : Run.Victims) {
                auto *Region = Chain.Nearby(Chain.Bodies[Victim].Center, Rule.Radius, &Search, Wave);
                if (!Region) return false;
                if (!Region->Side) Region->Partition(Chain.Bodies, Rule.MaxTargets);
                bPartitioned |= Region->Side > 1;
            }
            if (!bPartitioned) return true;
            Wanted = Rule.MaxTargets;
            Choices.SetNumUninitialized(int32(Entries), EAllowShrinking::No);
            const auto &Cells = Search.Cells;
            const UE::MassAbilities::FTargetRequest Targets{nullptr, Rule.Radius, Wanted};
            ParallelFor(Parts, [&](int32 Part) {
                auto &Worker = Workers[Part];
                Worker.Examined = 0;
                Worker.Ranked = 0;
                const int32 First = int32(int64(Jobs) * Part / Parts);
                const int32 Last = int32(int64(Jobs) * (Part + 1) / Parts);
                for (int32 Slot = First; Slot < Last; ++Slot) {
                    auto *Out = Choices.GetData() + Slot * Wanted;
                    Out[0] = INDEX_NONE;
                    const int32 Victim = Run.Victims[Slot];
                    const auto &Origin = Chain.Bodies[Victim].Center;
                    const auto &Region = Cells.FindChecked(FSearch::CellFor(Origin, Targets.Radius));
                    if (Region.Side <= 1) continue;
                    Region.Gather(Origin, Worker.Near);
                    Worker.Examined += Worker.Near.Num();
                    const double Radius = FMath::Min(double(Targets.Radius), Region.Reach);
                    if (!Chain.Collect(Worker.Selector, Targets, Victim, Worker.Near, Radius)) continue;
                    int32 Count = 0;
                    Worker.Selector.Visit([&](const UE::MassAbilities::FTargetChoice &Choice) {
                        Out[Count++] = Choice.Index;
                        return true;
                    });
                    ++Worker.Ranked;
                    if (Count != Wanted) Out[0] = INDEX_NONE;
                }
            });
            for (int32 Part = 0; Part < Parts; ++Part) {
                Search.Stats.Examined += Workers[Part].Examined;
                Search.Stats.Prepared += Workers[Part].Ranked;
            }
            return true;
        }

        SIZE_T GetAllocatedSize() const {
            SIZE_T Bytes = Workers.GetAllocatedSize() + Choices.GetAllocatedSize();
            for (const auto &Worker : Workers) Bytes += Worker.Near.GetAllocatedSize() + Worker.Selector.GetWorkingSize();
            return Bytes;
        }
    };

    bool Step(FSequence &Run, FHistory &Trace, FPreparation *Preparation = nullptr) {
        const double Started = FPlatformTime::Seconds();
        double Time = 0.;
        if (Run.Timed) {
            if (!Run.Timed->Advance(Group, Trace, Run.Victims, Time)) return false;
        } else {
            for (int32 Index : Run.Victims) {
                const auto &Row = Trace.Groups[Index];
                FMythicConditionValues State;
                State.Subject = Group.Subjects[Index].Id;
                State.MaxHealth = State.Health.Value = StartingHealth();
                const FMythicStatusProjection Pulse(State, MakeArrayView(&Row, 1), {}, Row.Remaining);
                if (Pulse.LethalGroup != 0 || Pulse.Elapsed <= 0. || (Time && Time != Pulse.Elapsed)) return false;
                Time = Pulse.Elapsed;
            }
        }
        if (Run.Publish && !Run.Publish(Run.Victims, Time)) return false;
        Trace.Record(Run.Victims, Time);
        // The whole wave dies before any of its grants search for survivors.
        for (int32 Index : Run.Victims) {
            Query.MarkEntityDead(Group.Subjects[Index].Entity);
            if (Run.bBatch) Run.Search.Killed[Index] = true;
        }
        Run.Next.Reset();
        if (!Run.Timed && !Group.Matches(Source)) return false;
        if (Preparation && Trace.Deaths.Num() < Bodies.Num() - 1) {
            const double Start = FPlatformTime::Seconds();
            if (!Preparation->Prepare(*this, Run, Trace.Waves)) return false;
            Trace.QueryMs += (FPlatformTime::Seconds() - Start) * 1000.;
        }
        // No pulse, external callback or tag-dependent grant can observe this trial's newly scheduled damage until the next wave.
        const bool bGroupEffects = Run.Timed && Run.Timed->Partitions.Num() > 1 && Run.Victims.Num() > 1;
        const auto ApplyHit = [&](int32 Slot, const FReactionResponse &Response, FTimedChain::FRuntime *Runtime) {
            const auto &Hit = Trace.Applications[Slot];
            const int32 Recipient = Hit.Recipient;
            auto &Row = Trace.Groups[Recipient];
            if (!Runtime && !Row.Stacks) Run.Next.Add(Recipient);
            Row.Source = Grant.Owner;
            Run.Causes[Recipient] = Response.Cause;
            const FKey Key = Cause(Hit);
            const auto Values = Run.Roll.Resolve(Key, Branch(Hit), Row.Stacks, Row.Damage, Row.Control.Get(-1.f));
            if (!Run.Effect.Record(Row, Key, Time, Values)) return false;
            if (!Runtime) return true;
            auto &Effects = *Runtime;
            // A saved pulse needs its recipient even after the previous applications leave the log.
            const uint64 Context = ((uint64(Slot) + 1) << 32) | uint32(Recipient);
            const auto Request = Effects.RequestFor(Response, Identities[Recipient].Subject, Context);
            return Run.Timed->Apply(Effects, Request, Recipient, Row, Values.Duration);
        };
        for (int32 VictimSlot = 0; VictimSlot < Run.Victims.Num(); ++VictimSlot) {
            const int32 Index = Run.Victims[VictimSlot];
            if (!Group.Matches(Index)) return false;
            bool bValid = true;
            const auto Apply = [&](const FReactionResponse &Response) {
                if (Trace.Deaths.Num() == Bodies.Num() - 1) return false;
                const double BeginQuery = FPlatformTime::Seconds();
                const bool bShared = Run.bBatch && Run.Victims.Num() > 1;
                if (!bShared) ++Run.Search.Stats.Queries;
                const auto Prepared = Preparation ? Preparation->For(VictimSlot) : TConstArrayView<int32>{};
                bValid = Select(Index, Response, Run.Targets, bShared ? &Run.Search : nullptr, Trace.Waves, Prepared);
                if (!bValid) return false;
                const double BeginApply = FPlatformTime::Seconds();
                Trace.QueryMs += (BeginApply - BeginQuery) * 1000.;
                const int32 Offset = Trace.Applications.Num();
                Trace.Append(Index, Run.Targets, Time);
                if (bGroupEffects && !Run.Targets.IsEmpty()) {
                    auto &Timed = *Run.Timed;
                    const int32 Trigger = Timed.Responses.Add(Response);
                    for (int32 Slot = Offset; Slot < Trace.Applications.Num(); ++Slot) {
                        Timed.For(Trace.Applications[Slot].Recipient).Jobs.Add({Slot, Trigger});
                    }
                } else {
                    for (int32 Slot = Offset; Slot < Trace.Applications.Num(); ++Slot) {
                        auto *Effects = Run.Timed ? &Run.Timed->For(Trace.Applications[Slot].Recipient).Effects : nullptr;
                        if (!ApplyHit(Slot, Response, Effects)) {
                            bValid = false;
                            return false;
                        }
                    }
                }
                Trace.ComposeMs += (FPlatformTime::Seconds() - BeginApply) * 1000.;
                return !Run.Targets.IsEmpty();
            };
            const auto Result = Grant.Deliver(Group, Trace.Groups[Index].Source, Index, Time, Run.Causes[Index], Apply);
            if (!bValid || (Result != EDelivery::Applied && Result != EDelivery::Rejected)) return false;
        }
        if (bGroupEffects) {
            const double BeginApply = FPlatformTime::Seconds();
            if (!Run.Timed->Flush(ApplyHit)) return false;
            Trace.ComposeMs += (FPlatformTime::Seconds() - BeginApply) * 1000.;
        }
        if (!Run.Timed) {
            Run.Next.Sort();
            Swap(Run.Victims, Run.Next);
        }
        Trace.WorstMs = FMath::Max(Trace.WorstMs, (FPlatformTime::Seconds() - Started) * 1000.);
        Trace.Search = Run.Search.Stats;
        return Grant.Reaction.Batch.NumEvents() == Trace.Deaths.Num();
    }

    bool Advance(FSequence &Run, FHistory &Trace, FTimespan Through, FPreparation *Preparation = nullptr) {
        while (Run.Pending() && (!Run.Timed || Run.Timed->GetTime() + Run.Timed->Period <= Through)) {
            if (!Step(Run, Trace, Preparation)) return false;
        }
        return true;
    }
};

struct FIslandChain::FState {
    FMassSubjects Roster;
    FChain Trial;
    FHistory History;
    FTimedChain Timed;
    TOptional<FChain::FSequence> Run;
    TStrongObjectPtr<UTalentDefinition> Talent;
    TBitArray<> Out;
    FChainWave Batch;
    FTimespan Start = FTimespan::Zero();

    FState(UWorld &World, FMassSubjects &&InRoster)
        : Roster(MoveTemp(InRoster)), Trial(Roster, &World) {}

    bool Prepare(FText &Error) {
        if (Roster.Subjects.Num() <= FChain::FirstVictim || !Trial.LoadTalent()) return false;
        Talent.Reset(Trial.Talent);
        auto &Grant = Trial.Grant;
        if (!Trial.ReadTargeting() || !Trial.BindSubjects() || !Grant.Reaction.Bind(Grant.Rule, Error)) return false;
        Out.Init(false, Roster.Subjects.Num());
        Timed.Unavailable.Init(false, Roster.Subjects.Num());
        return true;
    }

    void Sample() {
        auto &Query = Trial.Query;
        Query.Capture(*Trial.World, FMythicCombatQueryContext::EActorQueries::Direct);
        Run->Search.Cells.Reset();
        const auto *Events = Query.GetActionEventSubsystem();
        const auto *Lives = Events ? &Events->GetCombatLifeStates() : nullptr;
        for (int32 I = 0; I < Roster.Subjects.Num(); ++I) {
            const auto &Subject = Roster.Subjects[I];
            const auto *Current = Query.FindSnapshot(Subject.Entity);
            if (!Current || Current->EntityId != Subject.Id) {
                Timed.Unavailable[I] = true;
            } else {
                Trial.Bodies[I] = Current->Capsule;
                const auto *Life = Lives ? Lives->FindState(Subject.Id) : nullptr;
                if (Current->HasDeadTag() || (Life ? Life->IsDead() : Current->IsConditionDead())) {
                    Timed.Unavailable[I] = true;
                }
            }
            if (Timed.Unavailable[I]) Out[I] = true;
            if (Out[I]) Query.MarkEntityDead(Subject.Entity);
        }
    }

    bool Verify(int32 Offset) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ChainVerify);
        for (const int32 Victim : Run->Victims) Out[Victim] = true;
        int32 Next = Offset;
        for (const int32 Victim : Run->Victims) {
            const auto Wanted = Trial.Expected(Victim, Out);
            for (int32 Rank = 0; Rank < Wanted.Num(); ++Rank) {
                if (!History.Applications.IsValidIndex(Next)) return false;
                const auto &Hit = History.Applications[Next++];
                if (Hit.Victim != Victim || Hit.Rank != Rank || Hit.Recipient != Wanted[Rank]
                    || Hit.Time != Timed.GetTime().GetTotalSeconds()) return false;
            }
        }
        return Next == History.Applications.Num();
    }

    bool Step() {
        const auto Begin = FPlatformTime::Seconds();
        const int32 First = History.Applications.Num();
        const int32 Before = Timed.Skipped;
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(MassAbility_ChainResolve);
            Sample();
            if (!Trial.Step(*Run, History)) return false;
        }
        const auto Resolved = FPlatformTime::Seconds();
        if (!Verify(First)) return false;
        Batch.ResolveMs = (Resolved - Begin) * 1000.;
        Batch.VerifyMs = (FPlatformTime::Seconds() - Resolved) * 1000.;
        Batch.Applications = History.Applications.Num() - First;
        Batch.Pending = Timed.Num();
        Batch.Cancelled = Timed.Skipped - Before;
        Batch.Wave = History.Waves;
        Batch.Time = (Start + Timed.GetTime()).GetTicks();
        Batch.Pulses.Reset(Run->Victims.Num());
        for (const int32 Victim : Run->Victims) {
            const auto Context = Timed.Last[Victim];
            const auto &Row = History.Groups[Victim];
            const int32 Slot = int32(Context >> 32) - 1;
            if (Row.Source != Trial.Grant.Owner || (Context && (!History.Applications.IsValidIndex(Slot)
                || History.Applications[Slot].Recipient != Victim))) return false;
            const int32 Parent = Context ? History.Applications[Slot].Victim : FChain::Source;
            Batch.Pulses.Add({Victim, Parent, Row.Stacks});
        }
        return true;
    }
};

FIslandChain::FIslandChain() = default;
FIslandChain::~FIslandChain() = default;

bool FIslandChain::Prepare(UWorld &World, FMassSubjects &&Targets, FText &Error) {
    State = MakeUnique<FState>(World, MoveTemp(Targets));
    return State->Prepare(Error);
}

bool FIslandChain::Start(FTimespan At, FText &Error) {
    if (!State || State->Run) return false;
    State->Start = At;
    auto &Run = State->Run.Emplace(State->Trial, Capture(nullptr), &State->Timed, true);
    return State->Trial.Begin(Run, State->History, Error);
}

bool FIslandChain::Advance(FTimespan Through, TFunctionRef<void(const FChainWave &)> Publish) {
    if (!State || !State->Run) return true;
    while (State->Run->Pending()
        && State->Timed.GetTime() + State->Timed.Period <= Through - State->Start) {
        if (!State->Step()) return false;
        Publish(State->Batch);
    }
    return true;
}

bool FIslandChain::Done() const {
    return State && State->Run && !State->Run->Pending();
}

struct FTrial : FChain {
    struct FMidFight {
        FTimespan Elapsed = FTimespan::Zero();
        FMythicConditionCheckpoint Conditions;
        FMassReactionHistory History;
        FMassEffectCheckpoint Effects;

        bool Serialize(FArchive &Archive) {
            FObjectAndNameAsStringProxyArchive Save(Archive, false);
            Save.ArIsSaveGame = true;
            Save << Elapsed;
            Conditions.Serialize(Save);
            FMassReactionHistory::StaticStruct()->SerializeItem(Save, &History, nullptr);
            FMassEffectCheckpoint::StaticStruct()->SerializeItem(Save, &Effects, nullptr);
            return !Save.IsError();
        }
    };

    FCohort &Native;
    UMythicClockSubsystem *Clock = nullptr;
    int32 Held = 0;

    explicit FTrial(FCohort &InGroup) : FChain(InGroup, InGroup.Fixture.World), Native(InGroup) {}

    bool Start(FAutomationTestBase &Test, TArray<FCohort::FPlacement> *SaveSites = nullptr) {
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
        if (!Native.Create(Count + 2, Held, true, FMath::Max(Grant.Rule.Radius, Clearance), SaveSites) || !Native.CheckRecipients(Test)) return false;
        World->SetShouldTick(false);
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock) return false;
        Clock->SetPaused(true);
        return BindSubjects() && Native.Living->NumActiveHusks() == Held;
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
        auto *Sender = Reference(Native, Source);
        auto *Root = Reference(Native, FirstVictim);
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
        Query.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);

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
            if (!Test.TestNull(TEXT("No recipient lease"), Native.Living->FindHusk(Subject.Entity))) return false;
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
        return Test.TestEqual(TEXT("Projection without borrowing"), Native.Living->NumActiveHusks(), Held);
    }

    bool Project(FAutomationTestBase &Test, FHistory &Trace, const TSharedRef<FMythicAbilityActionSource> &Stats,
                 bool bBatch, FTimedChain *Timed, bool bStepFrames = false, int32 Partitions = 1, int32 EffectParts = 1) {
        Query.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);
        FSequence Run(*this, Stats, Timed, bBatch);
        FText Error;
        if (!Begin(Run, Trace, Error, EffectParts)) {
            if (!Error.IsEmpty()) Test.AddError(Error.ToString());
            return false;
        }
        ON_SCOPE_EXIT { Grant.Reaction.Runtime.Revoke(Grant.Reaction.Grant); };
        if (!bStepFrames) {
            if (Partitions == 1) return Advance(Run, Trace, FTimespan::MaxValue());
            FPreparation Plan;
            Plan.Workers.SetNum(FMath::Min(Partitions, Bodies.Num()));
            const bool bResolved = Advance(Run, Trace, FTimespan::MaxValue(), &Plan);
            Trace.Search.Scratch = Plan.GetAllocatedSize();
            return bResolved;
        }
        if (!Timed || !Advance(Run, Trace, Timed->Period - FTimespan(1)) || !Trace.Deaths.IsEmpty()) return false;
        const auto Due = Timed->Period;
        if (!Advance(Run, Trace, Due) || Trace.Deaths.Num() != 1 || !Advance(Run, Trace, Due)
            || Trace.Deaths.Num() != 1) return false;
        while (Run.Pending()) {
            const auto Now = Timed->GetTime();
            const auto Late = Now + Due + Due + Due;
            if (!Advance(Run, Trace, Late) || Timed->GetTime() <= Now
                || (Run.Pending() && Timed->GetTime() != Late)) return false;
        }
        return true;
    }

    bool Execute(FAutomationTestBase &Test, const FHistory &Oracle, const FHistory &Trace) {
        for (int32 Index = 0; Index < Bodies.Num(); ++Index) {
            auto *ASC = Reference(Native, Index);
            Native.Components.Add(ASC);
            if (Index == Source) continue;
            ASC->SetNumericAttributeBase(FLife::GetHealthAttribute(), StartingHealth());
            ASC->SetNumericAttributeBase(FDefense::GetShieldAttribute(), 0.f);
        }
        auto *Sender = Native.Components[Source];
        if (!Apply(*Sender, *Native.Components[FirstVictim], Incident, 0)) return false;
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
            auto *Target = Native.Components[Death.Subject];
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
                if (!Apply(*Sender, *Native.Components[Hit.Recipient], Cause(Hit), Branch(Hit))) return false;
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
            if (Oracle.Groups.IsEmpty()) continue;
            const auto &Expected = Oracle.Groups[A.Subject];
            const auto &Actual = Trace.Groups[B.Subject];
            if (Expected.Source != Actual.Source || Expected.Activation != Actual.Activation || Expected.Rolls != Actual.Rolls
                || Expected.Branch != Actual.Branch || Expected.Stacks != Actual.Stacks || Expected.Damage != Actual.Damage
                || Expected.Control != Actual.Control || Expected.Remaining != Actual.Remaining
                || Expected.FirstPulse != Actual.FirstPulse || Expected.Period != Actual.Period
                || Expected.Status != Actual.Status || Expected.GrantedState != Actual.GrantedState) return false;
        }
        return true;
    }

    bool CheckEdges() const {
        if (Grant.Rule.MaxTargets <= 0) return true;
        FSearch::FRegion Region;
        for (int32 I = 0; I < Bodies.Num(); ++I) Region.Matches.Add(I);
        Region.Partition(Bodies, Grant.Rule.MaxTargets);
        if (Region.Side == 1) return true;
        TArray<int32> Nearby;
        for (const int32 Index : Region.Matches) {
            const auto &Body = Bodies[Index];
            const double Span = Region.Reach + Body.Radius;
            for (const auto &Axis : {FVector::ForwardVector, FVector::RightVector}) {
                for (double Delta : {Span, -Span}) {
                    Region.Gather(Body.Center + Axis * Delta, Nearby);
                    if (!Nearby.Contains(Index)) return false;
                }
            }
        }
        return true;
    }

    bool CheckRecord(FAutomationTestBase &Test, const FHistory &Expected, double Start, int32 Before) const {
        const auto *Registry = Native.Living->GetPersistentNPCRegistry();
        const auto *Record = Native.Living->GetCausalFabric();
        if (!Registry || !Record || !Test.TestEqual(TEXT("Each death has one permanent entry"),
                Registry->GetDeathCount(), Before + Expected.Deaths.Num())) return false;
        TBitArray<> Dead(false, Bodies.Num());
        for (const auto &Death : Expected.Deaths) Dead[Death.Subject] = true;
        for (int32 Index = 0; Index < Bodies.Num(); ++Index) {
            if (Registry->IsPermaDead(Group.Subjects[Index].Id) != bool(Dead[Index])) {
                Test.AddError(FString::Printf(TEXT("Life state differs at recipient %d"), Index));
                return false;
            }
        }

        TArray<FMythicWorldEvent> Events;
        Record->QueryEventsByTag(TAG_WORLD_EVENT_DEATH_PERMANENT, Start, MAX_dbl, Record->GetCapacity(), Events);
        if (!Test.TestEqual(TEXT("Recent deaths stay in the world record"), Events.Num(),
                FMath::Min(Record->GetCapacity(), Expected.Deaths.Num()))) return false;
        for (int32 Index = 0; Index < Events.Num(); ++Index) {
            const auto &Event = Events[Index];
            const auto &Death = Expected.Deaths.Last(Index);
            if (Event.VictimEntityId != Group.Subjects[Death.Subject].Id || Event.PerpEntityId != Grant.Owner
                || Event.IncidentId != Incident.IncidentId || Event.WorldTime != Start + Death.Time) {
                Test.AddError(FString::Printf(TEXT("Wrong victim, owner, incident or time at death %d"), Index));
                return false;
            }
        }
        return true;
    }

    bool RestoreSubjects(FAutomationTestBase &Test, TConstArrayView<FCohort::FPlacement> Saved) {
        const auto Failed = [&](int32 Index, const TCHAR *Reason) {
            Test.AddError(FString::Printf(TEXT("Restoring NPC %d: %s"), Index, Reason));
            return false;
        };
        const auto *Registry = Native.Living->GetPersistentNPCRegistry();
        const auto &Settings = GetDefault<UMythicCombatSettings>()->CombatQuery;
        TArray<FMythicNpcSpawn> Population;
        TArray<MythicNpcSpawner::FAgentSite> Sites;
        Population.Reserve(Saved.Num());
        Sites.Reserve(Saved.Num());
        // Reverse admission to catch references that survive only by keeping the same Mass slot.
        for (int32 I = Saved.Num() - 1; I >= 0; --I) {
            const auto &Entry = Saved[I];
            const auto *Member = Registry->FindHabitatMember(Entry.Home.Slot);
            const auto *Record = Registry->FindIdentityRecord(Entry.Id);
            if (!Member || Member->Id != Entry.Id || !Record) return Failed(I, TEXT("Home lost its occupant"));
            if (Record->IsPermaDead()) {
                if (I >= Bodies.Num() || Group.Manager->IsEntityValid(Group.Subjects[I].Entity)) {
                    return Failed(I, TEXT("A death kept its old handle or claimed a spectator"));
                }
                Group.Subjects[I].Entity = {};
                // Mass participants start at two. Keep the old life only for attributing its descendants.
                Identities[I].Subject = {1, uint32(I + 1)};
                continue;
            }
            auto &Spawn = Population.AddDefaulted_GetRef();
            if (!MythicNpcSpawner::PrepareSpawn(*Native.Living, Entry.Home, Clock->GetWorldTime(), Spawn)
                || Spawn.Identity.GetEntityId() != Entry.Id) return Failed(I, TEXT("The habitat returned a different identity"));
            Sites.Add({{}, Entry.Home.Slot.Anchor});
        }
        if (!Native.Activate(Population, Sites)) return false;
        for (int32 Slot = 0; Slot < Sites.Num(); ++Slot) {
            const auto Entity = Sites[Slot].Entity;
            const auto Id = Population[Slot].Identity.GetEntityId();
            const int32 *Index = Indices.Find(Id);
            if (!Index) {
                if (!Native.Living->ClaimHit(Entity, Id)) return Failed(Slot, TEXT("Cannot pin the spectator's component"));
                continue;
            }
            auto &Subject = Group.Subjects[*Index];
            if (Group.Manager->IsEntityValid(Subject.Entity) || Subject.Id != Id) return Failed(*Index, TEXT("Stale handle or identity"));
            Subject.Entity = Entity;
            if (!Group.Matches(*Index)) return Failed(*Index, TEXT("Wrong identity on the new handle"));
            auto &Body = Bodies[*Index];
            const auto Loaded = FMythicCombatCapsule::ResolveForMassEntity(*Group.Manager, Entity, Settings);
            if (!Loaded.IsValid() || !Body.Center.Equals(Loaded.Center) || Body.Radius != Loaded.Radius
                || Body.HalfHeight != Loaded.HalfHeight) return Failed(*Index, TEXT("Changed combat shape or location"));
            Body = Loaded;
            Identities[*Index].Subject = Participant(Group, *Index);
        }
        return Native.Living->NumActiveHusks() == Held && Group.Matches(Source);
    }

    bool Transfer(FArchive &Archive, FSequence &Run, FHistory &Trace, FText &Error) {
        using namespace UE::MassAbilities;
        auto &Timed = *Run.Timed;
        auto &Runtime = Timed.For(FirstVictim).Effects;
        auto &Reaction = Grant.Reaction;
        const auto *Registry = World->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
        const bool bLoading = Archive.IsLoading();
        FMidFight State;
        if (bLoading) {
            if (!State.Serialize(Archive) || !Archive.AtEnd()) return false;
            FEffectDelivery Unscheduled;
            if (Runtime.Poll(State.Elapsed, Unscheduled) || Runtime.GetTime() != State.Elapsed) return false;
        } else {
            State.Elapsed = Timed.GetTime();
        }

        FAbilityReferences Rules;
        FEffectReferences Effects;
        if (!Rules.Define(Reaction.Definition, FGuid::NewDeterministicGuid(Talent->GetPathName()), 1)
            || !Effects.Define(0, FGuid::NewDeterministicGuid(Status->GetPathName()), 1)) return false;

        const double Elapsed = State.Elapsed.GetTotalSeconds();
        const double Epoch = Clock->GetWorldTime();
        TArray<FDeferredReaction> Pending;
        TArray<int32> Targets;
        FMassAbilityWorkspace Work;
        for (int32 I = 0; I < Bodies.Num(); ++I) {
            const int32 Index = bLoading ? Bodies.Num() - I - 1 : I;
            const auto &Identity = Identities[Index];
            if (!Rules.Subject(Identity.Subject, Identity.Id)) return false;
            const auto &Subject = Group.Subjects[Index];
            if (bLoading) Run.Search.Killed[Index] = Native.Living->GetPersistentNPCRegistry()->IsPermaDead(Subject.Id);
            if (Run.Search.Killed[Index]) continue;
            if (!Group.Matches(Index) || !Effects.Subject(Identity.Subject, Identity.Id)) return false;
            auto &Row = Trace.Groups[Index];
            auto &Health = Timed.Health[Index];
            if (bLoading) {
                FMythicCondition Data;
                if (!State.Conditions.Take(Subject.Id, Data) || !FMythicConditionCheckpoint::Valid(Data, Registry, Epoch)
                    || Data.Subject != Subject.Id || Data.WrittenAt != Epoch || Data.Statuses.Num() > 1
                    || !Timed.Program.SetBase({MakeArrayView(&Health, 1), {}}, GAS_STATE_HEALTH, Data.Health.Value, Work)) return false;
                if (Data.Statuses.IsEmpty()) continue;
                Timed.Last[Index] = uint64(Index);
                Row = MoveTemp(Data.Statuses[0]);
                Row.FirstPulse += Elapsed;
                Row.Remaining += Elapsed;
            } else {
                auto &Data = State.Conditions.Add(Subject.Id);
                Data.WrittenAt = Epoch;
                Data.MaxHealth = StartingHealth();
                Data.Health.Value = Health.Current;
                if (!Row.Stacks) continue;
                auto &Saved = Data.Statuses.Add_GetRef(MoveTemp(Row));
                Saved.FirstPulse -= Elapsed;
                Saved.Remaining -= Elapsed;
                Row = {};
            }
            if (!Timed.Last[Index] || !Effects.Context(Timed.Last[Index], Identity.Id)) return false;
            Pending.Add({Identity.Id, Run.Causes[Index]});
            if (bLoading) Targets.Add(Index);
        }

        if (Pending.IsEmpty()) return false;
        if (!bLoading) {
            return Reaction.Runtime.WriteHistory(Rules, Reaction.Batch, State.Elapsed, Pending, State.History, Error)
                && Runtime.WriteCheckpoint(Effects, State.Effects, Error)
                && State.Effects.Groups.Num() == Pending.Num() && State.Serialize(Archive);
        }

        if (!State.Conditions.Rows.IsEmpty() || !Reaction.Runtime.ReadHistory(Rules, Reaction.Batch, State.Elapsed, Pending, State.History, Error)
            || !Runtime.ReadCheckpoint(Effects, State.Effects, Error)) return false;
        TBitArray<> Expected(false, Bodies.Num());
        for (int32 I = 0; I < Targets.Num(); ++I) {
            Run.Causes[Targets[I]] = Pending[I].Cause;
            Expected[Targets[I]] = true;
        }
        FEffectDelivery Delivery;
        while (Runtime.Poll(State.Elapsed, Delivery)) {
            const auto &Event = Delivery.Get();
            const auto &Spec = Event.Effect.Spec;
            if (Event.Change != EEffectChange::Restored || !Spec.Context || Spec.Context >= uint64(Bodies.Num())) return false;
            const int32 Index = int32(Spec.Context);
            if (!Expected[Index] || Spec.Target != Identities[Index].Subject || Spec.Source != Timed.Owner
                || Spec.Stacks != Trace.Groups[Index].Stacks || Timed.Last[Index] != Spec.Context
                || !Timed.Resolve(Runtime, Delivery, Index)) return false;
            Expected[Index] = false;
        }
        const FReactionEvent Duplicate{Reaction.Grant.Owner, Identities[FirstVictim].Subject, Grant.Rule.TriggerEvent,
            uint64(FirstVictim), State.Elapsed};
        const auto Result = Reaction.Deliver(Duplicate, {}, 1.f, 0.f, [](uint64) { return 0.f; },
            [](const FReactionResponse &) { return false; });
        return Result == EDelivery::Replay && Expected.CountSetBits() == 0 && Runtime.Num() == Pending.Num()
            && Reaction.Batch.NumEvents() == Trace.Deaths.Num();
    }

    bool Persist(FAutomationTestBase &Test, TConstArrayView<FCohort::FPlacement> Placements = {}) {
        if (!ReadTargeting() || !Grant.Bind(Test)) return false;
        FHistory Expected, Actual;
        Plan(Expected);
        if (Expected.Applications.IsEmpty()) return false;
        auto &Living = *Native.Living;
        const int32 Before = Living.GetPersistentNPCRegistry()->GetDeathCount();
        const int32 Actors = World->GetActorCount();
        const double Start = Clock->GetWorldTime();
        double Publication = 0.;
        const auto &First = Group.Subjects[FirstVictim];
        const auto RoundTrip = [&](const FHistory &Snapshot, int32 &Size, double &SaveMs, double &LoadMs) {
            const double StartedSave = FPlatformTime::Seconds();
            TArray<uint8> Bytes;
            FMemoryWriter Writer(Bytes, true);
            Living.SaveLivingWorld(Writer);
            SaveMs = (FPlatformTime::Seconds() - StartedSave) * 1000.;
            Size = Bytes.Num();
            if (!Test.TestFalse(TEXT("Capture the real living world"), Writer.IsError())
                || !CheckRecord(Test, Snapshot, Start, Before)) return false;
            const double StartedLoad = FPlatformTime::Seconds();
            FName Diagnostic;
            const auto Frame = Living.PrepareLivingWorld(Bytes, Diagnostic);
            if (!Frame) {
                Test.AddError(FString::Printf(TEXT("Checkpoint rejected: %s"), *Diagnostic.ToString()));
                return false;
            }
            if (!Test.TestTrue(TEXT("Restore identities from the saved world"), Living.InstallLivingWorld(*Frame))) return false;
            LoadMs = (FPlatformTime::Seconds() - StartedLoad) * 1000.;
            if (!CheckRecord(Test, Snapshot, Start, Before)) return false;
            FMythicDeathRecord Replay(First.Id, {}, {}, {});
            return Test.TestFalse(TEXT("A previous life cannot die again after restore"), Replay.Publish(Living));
        };
        const auto Publish = [&](TConstArrayView<int32> Victims, double Time) {
            Clock->Restore(Start + Time, true);
            const double BeginPublish = FPlatformTime::Seconds();
            for (int32 Index : Victims) {
                const auto &Cause = Actual.Groups[Index];
                const auto &Subject = Group.Subjects[Index];
                if (Cause.Source != Grant.Owner || !Subject.PublishDeath(Living, *Group.Manager, Cause.Activation, Cause.Source)
                    || !Group.Manager->DoesEntityHaveElement<FMythicDeadTag>(Subject.Entity)) return false;
            }
            Publication += FPlatformTime::Seconds() - BeginPublish;
            return true;
        };

        int32 Pulses = 0;
        TArray<uint8> Fight;
        int32 Size = 0;
        double SaveMs = 0.;
        double LoadMs = 0.;
        double StartedLoad = 0.;
        const int32 Passes = Placements.IsEmpty() ? 1 : 2;
        for (int32 Pass = 0; Pass < Passes; ++Pass) {
            const bool bSaveMidway = Pass + 1 < Passes;
            FTimedChain Timed;
            FSequence Run(*this, Capture(nullptr), &Timed, true);
            Run.Publish = Publish;
            Query.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);
            FText Error;
            ON_SCOPE_EXIT { Grant.Reaction.Runtime.Revoke(Grant.Reaction.Grant); };
            if (Pass == 0) {
                if (!Begin(Run, Actual, Error)) {
                    if (!Error.IsEmpty()) Test.AddError(Error.ToString());
                    return false;
                }
            } else {
                FMemoryReader Reader(Fight, true);
                if (!Prepare(Run, Error, 1) || !Transfer(Reader, Run, Actual, Error)) {
                    Test.AddError(FString::Printf(TEXT("Cannot resume delayed effects. %s"), *Error.ToString()));
                    return false;
                }
                const double ResumeMs = (FPlatformTime::Seconds() - StartedLoad) * 1000.;
                Test.AddInfo(FString::Printf(TEXT("WorldResume deaths=%d pending=%d bytes=%d resume_ms=%.4f"),
                    Actual.Deaths.Num(), Timed.Num(), Fight.Num(), ResumeMs));
            }

            if (bSaveMidway) {
                const int32 AtWave = Expected.Waves / 2;
                while (Actual.Waves < AtWave) {
                    if (!Run.Pending() || !Step(Run, Actual)) return false;
                }
                if (!Run.Pending() || Actual.Deaths.IsEmpty()) return false;
                const double StartedSave = FPlatformTime::Seconds();
                FMemoryWriter Writer(Fight, true);
                if (!Transfer(Writer, Run, Actual, Error)) {
                    Test.AddError(FString::Printf(TEXT("Cannot save delayed effects. %s"), *Error.ToString()));
                    return false;
                }
                Test.AddInfo(FString::Printf(TEXT("WorldResume save_ms=%.4f"), (FPlatformTime::Seconds() - StartedSave) * 1000.));
            } else if (!Test.TestTrue(TEXT("Publish before selecting the next recipients"),
                    Advance(Run, Actual, FTimespan::MaxValue()))) return false;
            Pulses += Timed.Pulses;
            if (!Test.TestEqual(TEXT("The chain spawned no actors"), World->GetActorCount(), Actors)
                || !Test.TestEqual(TEXT("The chain borrowed no components"), Living.NumActiveHusks(), Held)) return false;
            for (const auto &Subject : Group.Subjects) {
                if (Subject.Entity.IsSet() && Living.FindHusk(Subject.Entity)) return false;
            }
            if (Pass == 0 && !Test.TestFalse(TEXT("A second report cannot trigger the death again"),
                    First.PublishDeath(Living, *Group.Manager, Incident.IncidentId, Grant.Owner))) return false;
            if (bSaveMidway) {
                if (!RoundTrip(Actual, Size, SaveMs, LoadMs)) return false;
                StartedLoad = FPlatformTime::Seconds();
                if (!Test.TestTrue(TEXT("Readmit only living identities in reverse order"), RestoreSubjects(Test, Placements))) return false;
            }
        }

        if (!Matches(Test, Expected, Actual)
            || !Test.TestEqual(TEXT("One execution per death"), Pulses, Expected.Deaths.Num())
            || !RoundTrip(Expected, Size, SaveMs, LoadMs)) return false;
        Test.AddInfo(FString::Printf(TEXT("WorldChain held=%d deaths=%d waves=%d applications=%d publish_ms=%.4f worst_wave_ms=%.4f save_ms=%.4f load_ms=%.4f bytes=%d"),
            Held, Actual.Deaths.Num(), Actual.Waves, Actual.Applications.Num(), Publication * 1000., Actual.WorstMs,
            SaveMs, LoadMs, Size));
        return true;
    }

    bool Chain(FAutomationTestBase &Test) {
        const auto Stats = Capture(nullptr);
        int32 Repeats = 1;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyDuration="), Grant.Rule.Duration);
        if (Repeats < 1 || !FMath::IsFinite(Grant.Rule.Duration) || !ReadTargeting() || !Grant.Bind(Test)) return false;
        if (!Test.TestTrue(TEXT("Every capsule touching the inner sphere stays in the search"), CheckEdges())) return false;
        FHistory Oracle;
        Plan(Oracle);
        if (Oracle.Applications.IsEmpty()) return false;
        const int32 Actors = World->GetActorCount();
        FHistory Trace;
        int32 Partitions = 1;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyPartitions="), Partitions);
        int32 EffectParts = 1;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyEffectPartitions="), EffectParts);
        if (Partitions < 1 || EffectParts < 1) return false;
        const auto Replay = [&](int32 Parts) {
            FTimedChain Runtime;
            FHistory Stepped;
            if (!Test.TestTrue(TEXT("Drain every elapsed deadline once across late and repeated frames"),
                    Project(Test, Stepped, Stats, true, &Runtime, true, 1, Parts))
                || !Matches(Test, Oracle, Stepped)
                || !Test.TestEqual(TEXT("One pulse per death after hitches"), Runtime.Pulses, Stepped.Deaths.Num())) return false;
            if (Oracle.Groups.IsEmpty()) Oracle.Groups = MoveTemp(Stepped.Groups);
            return true;
        };
        if (!Replay(1) || (EffectParts > 1 && !Replay(EffectParts))) return false;
        enum class EMethod { Separate, Shared, Scheduled, Parallel, Grouped };
        TArray<EMethod, TInlineAllocator<5>> Methods{EMethod::Separate, EMethod::Shared, EMethod::Scheduled};
        if (Partitions > 1) Methods.Add(EMethod::Parallel);
        if (EffectParts > 1) Methods.Add(EMethod::Grouped);
        const int32 Count = Methods.Num();
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            for (int32 Run = 0; Run < Count; ++Run) {
                const auto Method = Methods[(Pass + Run) % Count];
                Trace = {};
                TOptional<FTimedChain> Timed;
                const bool bGrouped = Method == EMethod::Grouped;
                const bool bParallel = bGrouped || Method == EMethod::Parallel;
                if (bParallel || Method == EMethod::Scheduled) Timed.Emplace();
                const double Begin = FPlatformTime::Seconds();
                if (!Test.TestTrue(TEXT("Resolve every status in the chain"),
                    Project(Test, Trace, Stats, Method != EMethod::Separate,
                            Timed ? &Timed.GetValue() : nullptr, false, bParallel ? Partitions : 1, bGrouped ? EffectParts : 1))) return false;
                const double Seconds = FPlatformTime::Seconds() - Begin;
                if (!Matches(Test, Oracle, Trace)) return false;
                if (Timed && !Test.TestEqual(TEXT("Every death came from one scheduled execution"), Timed->Pulses, Trace.Deaths.Num())) return false;
                const TCHAR *Name = bGrouped ? TEXT("grouped") : bParallel ? TEXT("parallel") : Timed ? TEXT("scheduled")
                    : Method == EMethod::Shared ? TEXT("shared") : TEXT("single");
                Test.AddInfo(FString::Printf(TEXT("GrantStudy method=%s pass=%d projection_ms=%.4f worst_wave_ms=%.4f queries=%d search_ms=%.4f status_ms=%.4f runtime_bytes=%llu shared_candidates=%lld narrow=%d retry=%d ranked=%d used=%d extra_bytes=%llu"),
                    Name, Pass, Seconds * 1000., Trace.WorstMs, Trace.Search.Queries, Trace.QueryMs, Trace.ComposeMs,
                    uint64(Timed ? Timed->WorkingSize() : 0), Trace.Search.Examined, Trace.Search.Narrow, Trace.Search.Retried,
                    Trace.Search.Prepared, Trace.Search.Used, uint64(Trace.Search.Scratch)));
            }
        }
        if (!Test.TestEqual(TEXT("No actors added"), World->GetActorCount(), Actors)) return false;
        if (Native.Living->NumActiveHusks() != Held) return false;
        for (const auto &Subject : Group.Subjects) if (Native.Living->FindHusk(Subject.Entity)) return false;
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
        MythicGrantStudy::FCohort Group;
        MythicGrantStudy::FTrial Trial(Group);
        if (!TestTrue(TEXT("Mass grant workload"), Trial.Start(*this))
            || !TestTrue(TEXT("Death reaches its original grant"), Trial.Kill(*this, bDetach))) return false;
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassWorldChain, "Mythic.GAS.MassExperiment.WorldChain",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassWorldChain::RunTest(const FString &) {
    MythicGrantStudy::FCohort Group;
    MythicGrantStudy::FTrial Trial(Group);
    return TestTrue(TEXT("Use the authored talent and Mass population"), Trial.Start(*this))
        && TestTrue(TEXT("Deaths and kill credit survive a world save"), Trial.Persist(*this));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassWorldResume, "Mythic.GAS.MassExperiment.WorldResume",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassWorldResume::RunTest(const FString &) {
    MythicGrantStudy::FCohort Group;
    MythicGrantStudy::FTrial Trial(Group);
    TArray<MythicGrantStudy::FCohort::FPlacement> Placements;
    return TestTrue(TEXT("Save the original habitat placements"), Trial.Start(*this, &Placements))
        && TestTrue(TEXT("Restore the next pulses and their causes on new Mass handles"), Trial.Persist(*this, Placements));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassGrantChain, "Mythic.GAS.MassExperiment.SecondaryKills",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassGrantChain::RunTest(const FString &) {
    MythicGrantStudy::FCohort Group;
    MythicGrantStudy::FTrial Trial(Group);
    return TestTrue(TEXT("Real talent and Mass recipients"), Trial.Start(*this))
        && TestTrue(TEXT("Propagation matches independent targets and live GAS"), Trial.Chain(*this));
}

#endif
