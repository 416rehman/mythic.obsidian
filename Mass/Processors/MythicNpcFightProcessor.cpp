#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Async/ParallelFor.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Pawn.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
using EReaction = EMythicEncounterMode;

struct FDecision {
    int32 Target = INDEX_NONE;
    EReaction Mood = EReaction::Idle;
    float Score = 0.f;
    double Distance = TNumericLimits<double>::Max();

    bool operator<(const FDecision& Other) const {
        if (Score != Other.Score) return Score > Other.Score;
        if (Distance != Other.Distance) return Distance < Other.Distance;
        return Target < Other.Target;
    }

    bool Retreats() const { return Mood == EReaction::Avoid || Mood == EReaction::Flee; }
};

struct FObserver {
    FMythicEntityId Focus;
    FVector Anchor = FVector::ZeroVector;
    float Awareness = 0.f;
    float Pursuit = 0.f;
    float Temperament = 0.f;
    float Pressure = 0.f;
    float Aggression = 0.f;
    float Hunger = 0.f;
    EReaction PreviousMode = EReaction::Idle;
    bool bOrdered = false;
    bool bCanAttack = false;
    bool bHostile = false;
    bool bTerritorial = false;
    bool bBlocked = false;
    FDecision Choice;
};

struct FOpponent {
    FMythicStrikeTarget Handle;
    FPrimaryAssetId Definition;
    FMythicKindId Kind;
    FVector Position;
    FVector Forward;
    FVector Velocity;
    float Strength;
    FMassViewerHandle Viewer;
    float Radius = 0.f;
    float Readiness = 1.f;
    FMythicFactionId Faction;
    FMythicEntityId Pursuing;
    uint16 Pack = 0;
    float Support = 0.f;
    double SupportArea = 0.;
    int32 Previous = INDEX_NONE;
    int32 FactionSlot = INDEX_NONE;
};

}

struct FMythicNpcNeighbourhood {
    TArray<FOpponent> Rows;
    TArray<FObserver> Observers;
    TArray<FDecision> Alternatives;
    TMap<FMythicEntityId, int32> ById;
    TArray<FMythicFactionId> Factions;
    TBitArray<> Rivals;
    TMap<FIntPoint, int32> ByCell;
    TArray<int32> Demand;
    double CellSize = 0.;

    void Reset(double Size) {
        CellSize = Size;
        Rows.Reset();
        Observers.Reset();
        ById.Reset();
        ByCell.Reset();
        Factions.Reset();
    }

    void CaptureRelations(const UMythicFactionDatabase* Database) {
        const int32 Count = Factions.Num();
        Rivals.Init(false, Count * Count);
        if (!Database) return;
        for (int32 i = 0; i < Count; ++i) {
            for (int32 j = 0; j < i; ++j) {
                if (Database->GetRelationship(Factions[i], Factions[j]) != EMythicFactionRelation::Hostile) continue;
                Rivals[i * Count + j] = true;
                Rivals[j * Count + i] = true;
            }
        }
    }

    bool Hostile(const FOpponent& A, const FOpponent& B) const {
        return A.FactionSlot != INDEX_NONE && B.FactionSlot != INDEX_NONE && Rivals[A.FactionSlot * Factions.Num() + B.FactionSlot];
    }

    FIntPoint Cell(const FVector& Location) const {
        return {FMath::FloorToInt32(Location.X / CellSize), FMath::FloorToInt32(Location.Y / CellSize)};
    }

    int32 Add(FOpponent Entry) {
        auto& Head = ByCell.FindOrAdd(Cell(Entry.Position), INDEX_NONE);
        Entry.Previous = Head;
        if (Entry.Faction.IsValid()) Entry.FactionSlot = Factions.AddUnique(Entry.Faction);
        ById.Add(Entry.Handle.Id, Rows.Num());
        Observers.AddDefaulted();
        Head = Rows.Add(MoveTemp(Entry));
        return Head;
    }

    template<typename F>
    void Visit(const FVector& Center, double Range, F&& Callback) const {
        const auto Min = Cell(Center - FVector(Range));
        const auto Max = Cell(Center + FVector(Range));
        for (int32 X = Min.X; X <= Max.X; ++X) {
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y) {
                const int32* Head = ByCell.Find({X, Y});
                for (int32 i = Head ? *Head : INDEX_NONE; i != INDEX_NONE; i = Rows[i].Previous) {
                    const auto Distance = FVector::DistSquared(Center, Rows[i].Position);
                    if (Distance <= FMath::Square(Range)) Callback(i, Rows[i], Distance);
                }
            }
        }
    }
};

namespace {
void GatherPlayers(UWorld& World, const UMythicLivingWorldSubsystem& Living, FMythicNpcNeighbourhood& Out) {
    const auto& Tuning = MythicEncounter::GetTuning();
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        auto* Pawn = Viewer.Pawn.Get();
        if (!Viewer.bTracksBody || Viewer.bLoading || !Pawn || !Pawn->GetActorEnableCollision()) continue;
        auto* Presentation = Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
        if (!Presentation || !Presentation->GetAuthorityEntityId().IsValid()) continue;
        const FMythicEntityInstanceHandle Target(Viewer.Instance, Presentation);
        if (!Target.IsValid()) continue;
        const auto Condition = MythicEncounter::ReadCondition(*Pawn, &Living, Tuning.Utility.CapabilityExponent, Tuning);
        if (Condition.Readiness <= 0.f) continue;
        Out.Add({Target, Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId,
            Living.GetKindRelations().Find(Presentation->GetAuthorityKind()), Pawn->GetActorLocation(),
            Pawn->GetActorForwardVector(), Pawn->GetVelocity(), Condition.Strength, Viewer.Handle,
            Pawn->GetSimpleCollisionRadius(), Condition.Readiness});
    }
}

void Support(FMythicNpcAgentFragment& Agent, FMassMoveTargetFragment& Move, FOpponent& Other,
             EMythicEngagementAction Action, const FVector& Offset, float Reach, float Radius, float Gap) {
    // Allocate area by body width so a mixed group can leave a clear path to the target.
    const double Width = Radius * 2. + Gap;
    const double Distance = FMath::Sqrt(FMath::Square(Reach + Width) + Other.SupportArea / UE_DOUBLE_PI);
    Other.SupportArea += Width * Width;
    const FVector Outward = Offset.GetSafeNormal2D();
    const double Range = Offset.Size2D();
    const bool bCircle = Action == EMythicEngagementAction::Circle;
    const bool bHold = !bCircle && Range >= Distance - Radius
        && (Action == EMythicEngagementAction::Wait || Range <= Distance + Radius);
    FVector Direction = Outward.IsNearlyZero() ? Other.Forward : Outward;
    if (bCircle && Range >= Distance - Radius) {
        Direction = (Outward * Distance + FVector::CrossProduct(Outward, FVector::UpVector) * Width).GetSafeNormal2D();
    }
    Agent.Pursue(Other.Position + Direction * Distance, Radius, bHold);
    if (bHold) Move.Forward = -Outward;
}

bool SameGroup(const FOpponent& A, const FOpponent& B) {
    if (A.Pack && A.Pack == B.Pack && A.Kind == B.Kind) return true;
    return A.Faction.IsValid() && A.Faction == B.Faction;
}

template<typename F>
void RankCandidates(int32 Index, const FMythicNpcNeighbourhood& Targets, const FMythicKindRelations& Relations,
    const FMythicEncounterTuning& Tuning, F&& Consider) {
    const auto& Self = Targets.Rows[Index];
    const auto& Scan = Targets.Observers[Index];
    const auto& Rules = Tuning.Utility;
    if (Scan.bOrdered && Scan.bCanAttack) {
        // An active order names the target. A wall can interrupt the strike without cancelling the pursuit.
        const auto* Ordered = Targets.ById.Find(Scan.Focus);
        if (!Ordered || *Ordered == Index || Self.Handle.Id == Scan.Focus) return;
        const auto Distance = FVector::DistSquared(Self.Position, Targets.Rows[*Ordered].Position);
        if (Distance <= FMath::Square(Scan.Pursuit * Rules.OrderedAwarenessScale)) {
            Consider(FDecision{*Ordered, EReaction::Defend, Rules.OrderedStake, Distance});
        }
        return;
    }
    const bool bLeashed = FVector::DistSquaredXY(Scan.Anchor, Self.Position) > FMath::Square(Rules.PursuitLeash);
    Targets.Visit(Self.Position, Scan.Pursuit, [&](int32 i, const FOpponent& Other, double DistanceSquared) {
        if (i == Index || Self.Handle.Id == Other.Handle.Id) return;
        const bool bFocus = Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id;
        const bool bKnown = Self.Pursuing == Other.Handle.Id;
        if (!bFocus && (Scan.bOrdered || (!bKnown && DistanceSquared > FMath::Square(Scan.Awareness)))) return;
        const auto Stance = Relations.Get(Self.Kind, Other.Kind);
        const bool bThreatening = Other.Pursuing == Self.Handle.Id;
        if (!bFocus && !bThreatening && SameGroup(Self, Other)) return;
        const bool bHostile = Targets.Hostile(Self, Other)
            || (Scan.bHostile && Self.Kind == Other.Kind && !Other.Faction.IsValid());
        if (!bFocus && !bThreatening && !bHostile && Stance.Threat <= 0.f && Stance.Predation <= 0.f && Stance.Competition <= 0.f) return;
        const bool bCanEngage = Scan.bCanAttack && (!bLeashed || bFocus || bThreatening);
        if (bCanEngage && bHostile) {
            Consider(FDecision{i, EReaction::Defend, Rules.UnderAttackStake + (bKnown ? Rules.TargetCommitment : 0.f), DistanceSquared});
            return;
        }
        const FVector Offset = Self.Position - Other.Position;
        FMythicEncounterUtilityInput Input;
        Input.bSeen = true;
        Input.bCanEngage = bCanEngage;
        Input.bHitUs = bFocus;
        Input.bThreatening = bThreatening || bHostile;
        Input.Predation = Stance.Predation;
        Input.Competition = Stance.Competition;
        Input.Threat = FMath::Max(Stance.Threat, Input.bHitUs ? Rules.StruckThreat : Input.bThreatening ? Rules.ThreatenedThreat : 0.f);
        Input.Aggression = Scan.Aggression;
        Input.Temperament = Scan.Temperament;
        Input.Hunger = Scan.Hunger;
        Input.Readiness = Self.Readiness;
        Input.PreviousMode = bKnown ? Scan.PreviousMode : EReaction::Idle;
        Input.Proximity = 1.f - FMath::Clamp(static_cast<float>(FMath::Sqrt(DistanceSquared)) / Scan.Pursuit, 0.f, 1.f);
        Input.Approach = FMath::Clamp(static_cast<float>(FVector::DotProduct(Other.Velocity, Offset.GetSafeNormal2D()))
            / Rules.FullApproachSpeed, 0.f, 1.f);
        Input.bHomeIntrusion = Scan.bTerritorial && Stance.Competition > 0.f
            && FVector::DistSquaredXY(Scan.Anchor, Other.Position) <= FMath::Square(Rules.PackSupportRadius);
        const auto Assessment = MythicEncounter::Assess(Input.Threat, Scan.Pressure,
            Self.Strength + Self.Support, Other.Strength + Other.Support, Tuning);
        Input.Advantage = Assessment.Advantage;
        Input.Risk = Assessment.Risk;
        const auto Choice = ChooseMythicEncounterUtility(Input, Tuning);
        if (Choice.Mode != EReaction::Idle && Choice.Mode != EReaction::Watch) {
            Consider(FDecision{i, Choice.Mode, Choice.Utility, DistanceSquared});
        }
    });
}

FDecision VisibleResponse(const FMythicCombatSight& Sight, int32 Index, FMythicNpcNeighbourhood& Targets, const FMythicKindRelations& Relations,
    const FMythicEncounterTuning& Tuning) {
    if (Index == INDEX_NONE) return {};
    const auto& Scan = Targets.Observers[Index];
    const auto& Best = Scan.Choice;
    if (!Scan.bBlocked) return Best;
    const auto& Origin = Targets.Rows[Index].Position;
    const auto& First = Targets.Rows[Best.Target];
    // A player can be the first blocker on the ray to their own centre.
    if (const auto* Player = First.Handle.GetActor(); Player && Sight.Allows(Origin, First.Position, Player)) return Best;

    // Only an occluded first choice needs the alternatives. Reuse one heap across the entire population.
    auto& Options = Targets.Alternatives;
    Options.Reset();
    RankCandidates(Index, Targets, Relations, Tuning, [&](FDecision Other) {
        if (Other.Target != Best.Target) Options.Add(Other);
    });
    Options.Heapify();
    while (!Options.IsEmpty()) {
        FDecision Next;
        Options.HeapPop(Next, EAllowShrinking::No);
        const auto& Other = Targets.Rows[Next.Target];
        if (Sight.Allows(Origin, Other.Position, Other.Handle.GetActor())) return Next;
    }
    return {};
}

void Retreat(FMythicNpcAgentFragment& Agent, FMythicNpcFightFragment& Fight, const FMythicCreatureFragment* Kind,
    const FOpponent& Self, const FOpponent& Threat, EReaction Reaction, double Now) {
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const double Distance = Reaction == EReaction::Flee ? Rules.FleePathLength : Rules.AvoidPathLength;
    const auto Away = (Self.Position - Threat.Position).GetSafeNormal2D(UE_SMALL_NUMBER, -Threat.Forward);
    const auto Heading = Agent.CombatGoal - Self.Position;
    if (!Agent.bEscaping || FVector::DotProduct(Heading, Away) < FMath::Max(double(Self.Radius), Distance - Rules.RegroupDistance)) {
        auto Goal = Self.Position + Away * Distance;
        if (Kind && Kind->IsDomestic()) {
            Goal = Agent.Anchor + (Goal - Agent.Anchor).GetClampedToMaxSize2D(FMath::Max(0.f, Agent.RoamRadius - Self.Radius));
        }
        Agent.SetCombatGoal(Goal, !Agent.bEscaping);
    }
    Agent.bEscaping = true;
    Fight.RetreatUntil = Now + Rules.FleeMemorySeconds;
}

}

UMythicNpcFightProcessor::UMythicNpcFightProcessor() : Agents(*this), Neighbours(MakeShared<FMythicNpcNeighbourhood>()) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UMythicNpcPathProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteBefore.Add(UMythicActorSpawnProcessor::StaticClass()->GetFName());
}

void UMythicNpcFightProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcFightProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcFights);
    UWorld& World = *Manager.GetWorld();
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Living || !Brain || !Living->IsSystemActive()) return;
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    // Publish this decision before the bubble samples the rank, including newly engaged agents.
    ON_SCOPE_EXIT { if (Views) Views->Update(Manager, *Living); };
    const double Now = UMythicClockSubsystem::Now(World);
    if (!UMythicClockSubsystem::TryStepCadence(&World, GetDefault<UMythicClockSettings>()->HuskCadenceId, LastDecision)) {
        Living->ServiceHusks(Manager, Now);
        return;
    }

    const auto* Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Cadence) return;
    auto& Targets = *Neighbours;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    const auto& Relations = Living->GetKindRelations();
    Targets.Reset(Rules.PackSupportRadius);
    GatherPlayers(World, *Living, Targets);
    const auto& Viewers = FMythicMassViewers::Read(World);
    Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Routes = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
        const auto Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
        const auto Ids = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Velocity = Chunk.GetFragmentView<FMassVelocityFragment>();
        const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        const auto Kinds = Chunk.GetFragmentView<FMythicCreatureFragment>();
        auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Fight = Fights[i];
            Fight.SightIndex = INDEX_NONE;
            const auto Entity = Chunk.GetEntity(i);
            const auto* View = Views ? Views->Find(Entity) : nullptr;
            if (!View || Views->HasCorpse(View->Frame.Instance)) continue;
            const auto& Row = Conditions[i];
            const auto* Body = Living->FindHusk(Entity);
            FMythicEncounterVitals Vitals;
            Vitals.EffectivePressure = Fight.StartingPressure;
            if (!Body && Row.Values.IsSet() && Row.Values.Subject == Ids[i].GetEntityId()) {
                Vitals = Living->ReadBodyVitals(Entity, Row, Now);
                Views->SetVitality(Entity, Vitals.HealthFraction);
            }
            if (View->Frame.IsStationary()) continue;
            const auto Condition = Body ? MythicEncounter::ReadCondition(*Body, Living, Rules.CapabilityExponent, Tuning)
                                        : MythicEncounter::MakeCondition(Vitals, Rules.CapabilityExponent, Tuning);
            if (Condition.Readiness <= 0.f) continue;
            const auto& Pose = Transforms[i].GetTransform();
            const auto Center = Pose.GetLocation() + FVector::UpVector * Shapes[i].CenterHeightOffset;
            int32 Nearest = INDEX_NONE;
            Viewers.NearestSquared(Center, 0., &Nearest);
            const auto Viewer = Viewers.All().IsValidIndex(Nearest) ? Viewers.All()[Nearest].Handle : FMassViewerHandle{};
            const uint16 Pack = Kinds.IsEmpty() ? 0 : Kinds[i].PackId;
            Fight.SightIndex = Targets.Add({{Entity, Ids[i].GetEntityId()}, View->Frame.Cover(),
                Relations.Find(Ids[i].GetKindTag()), Center, Pose.GetRotation().GetForwardVector(),
                Velocity[i].Value, Condition.Strength, Viewer, Shapes[i].Radius, Condition.Readiness,
                Ids[i].GetFaction(), Fight.Opponent, Pack});
            auto& Scan = Targets.Observers[Fight.SightIndex];
            if (Now < Fight.RememberUntil) {
                Scan.Focus = Fight.Focus;
                Scan.bOrdered = Fight.bOrdered;
            }
            Scan.bCanAttack = Fight.Reach > 0.f;
            Scan.bHostile = Fight.bHostile;
            Scan.Awareness = Fight.Awareness;
            Scan.Pursuit = Fight.Pursuit;
            Scan.Temperament = Fight.Temperament;
            Scan.Anchor = Routes[i].Anchor;
            Scan.PreviousMode = Fight.Reaction;
            if (!Kinds.IsEmpty()) {
                Scan.Aggression = FMath::Clamp(Kinds[i].CurrentAggression, 0.f, 1.f);
                Scan.Pressure = Kinds[i].EcologicalPressure;
                Scan.bTerritorial = true;
            }
            if (!Scan.bOrdered && Scan.bCanAttack && Relations.Hunts(Targets.Rows[Fight.SightIndex].Kind)) {
                float Thirst = 0.f;
                Living->ReadNpcNeeds(Entity, Ids[i].GetEntityId(), Scan.Hunger, Thirst);
            }
        }
    });
    const auto& Decisions = UMythicDecisionSettings::Get();
    const int32 Batch = FMath::Max(1, Decisions.Utility.MinParallelDecisions);
    Targets.CaptureRelations(Living->GetFactionDatabase());
    ParallelFor(TEXT("MythicNpcSupport"), Targets.Rows.Num(), Batch, [&](int32 Index) {
        auto& Self = Targets.Rows[Index];
        if (!Self.Pack && !Self.Faction.IsValid()) return;
        Targets.Visit(Self.Position, Rules.PackSupportRadius, [&](int32, const FOpponent& Other, double) {
            if (Self.Handle.Id != Other.Handle.Id && SameGroup(Self, Other) && Other.Readiness >= Rules.ReadyAllyReadiness) {
                Self.Support += Other.Strength * (Other.Pursuing.IsValid() ? Rules.EngagedSupportWeight : Rules.NearbySupportWeight);
            }
        });
    });
    const FMythicCombatSight Sight(World);
    ParallelFor(TEXT("MythicNpcScoring"), Targets.Rows.Num(), Batch, [&](int32 Index) {
        auto& Scan = Targets.Observers[Index];
        if (Scan.Pursuit <= 0.f) return;
        RankCandidates(Index, Targets, Relations, Tuning, [&](FDecision Next) {
            if (Next < Scan.Choice) Scan.Choice = Next;
        });
        if (Scan.Choice.Target != INDEX_NONE && !(Scan.bOrdered && Scan.bCanAttack)) {
            Scan.bBlocked = !Sight.Allows(Targets.Rows[Index].Position, Targets.Rows[Scan.Choice.Target].Position);
        }
    });
    Contenders.Reset();
    const float Facing = GetDefault<UMythicCombatSettings>()->CreatureStrikeMinFacingDot;
    const auto& Navigation = UMythicPopulationSettings::Get().Agents;
    auto& Demand = Targets.Demand;
    Demand.Reset();
    Demand.AddZeroed(Targets.Rows.Num());
    Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Kinds = Chunk.GetFragmentView<FMythicCreatureFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
        auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Fight = Fights[i];
            auto& Agent = Routes[i];
            if (Fight.SightIndex == INDEX_NONE && !Agent.bEngaged && !Agent.bEscaping) continue;
            Fight.bAssessed = true;
            const auto Entity = Chunk.GetEntity(i);
            const auto& Identity = Identities[i];
            const auto& Attacker = Identity.GetEntityId();
            const auto& Frame = Transforms[i].GetTransform();
            const auto& Shape = Shapes[i];
            const FVector Center = Frame.GetLocation() + FVector::UpVector * Shape.CenterHeightOffset;
            const auto* Kind = Kinds.IsEmpty() ? nullptr : &Kinds[i];
            const auto Response = VisibleResponse(Sight, Fight.SightIndex, Targets, Relations, Tuning);
            const int32 Selected = Response.Target;
            Fight.Reaction = Response.Mood;
            if (Selected == INDEX_NONE || Response.Retreats()) {
                if (Agent.bEngaged) {
                    Fight.Opponent.Reset();
                    Agent.bEngaged = Agent.bHold = false;
                    Agent.bReplan = true;
                    Brain->ReleaseStrike(Attacker);
                    Living->CancelHuskRequest(Entity);
                }
                if (Response.Retreats() && Agent.RoamRadius > 0.f) {
                    Retreat(Agent, Fight, Kind, Targets.Rows[Fight.SightIndex], Targets.Rows[Selected], Response.Mood, Now);
                } else if (Agent.bEscaping && (Now >= Fight.RetreatUntil || Fight.SightIndex == INDEX_NONE
                    || FVector::DistSquaredXY(Center, Agent.CombatGoal) <= FMath::Square(Shape.Radius))) {
                    Agent.bEscaping = false;
                    Agent.bReplan = true;
                }
                continue;
            }

            const auto& Target = Targets.Rows[Selected];
            const FVector Offset = Center - Target.Position;
            const double DistanceSquared = Offset.SizeSquared();
            const auto* Body = Living->FindHusk(Entity);
            const bool bStriking = Body && Body->HasStrikeSlot(Target.Handle.Id);
            bool bReserved = bStriking || Brain->GetEngagements().Holds(Attacker);
            if (bReserved && !bStriking && (Fight.Opponent != Target.Handle.Id || Now >= Fight.ApproachUntil)) {
                Brain->ReleaseStrike(Attacker);
                Fight.LastStrike = Now;
                bReserved = false;
            }
            Fight.Opponent = Target.Handle.Id;
            ++Demand[Selected];
            const bool bRecent = Fight.LastStrike > 0. && Now - Fight.LastStrike < Decisions.StrikeRotationSeconds;
            const auto Role = FMythicEngagementSlots::RoleFor(Fight.bRanged, Offset, Target.Forward);
            Contenders.Add({Entity, DistanceSquared, Selected, bStriking, bReserved, !bReserved && bRecent, Role});
        }
    });

    FMythicPopulationAdmission::ShareHusks(World.GetNetMode(), Demand);
    Contenders.Sort([](const FContender& A, const FContender& B) {
        if (A.bStriking != B.bStriking) return A.bStriking;
        if (A.DistanceSquared != B.DistanceSquared) return A.DistanceSquared < B.DistanceSquared;
        return A.Entity.AsNumber() < B.Entity.AsNumber();
    });
    // Rotate strike opportunities before renewing a recent attacker. Approaching agents need no husk.
    for (const bool bRecent : {false, true}) {
        for (auto& Candidate : Contenders) {
            if (Candidate.bRecent != bRecent) continue;
            const auto& Target = Targets.Rows[Candidate.Target];
            const auto& Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Candidate.Entity).GetEntityId();
            int32& Remaining = Demand[Candidate.Target];
            Candidate.Action = Candidate.bStriking ? EMythicEngagementAction::Strike
                : Brain->RequestStrike(Id, Target.Handle.Id, Candidate.Role, Target.Definition, Remaining > 0);
            if (Candidate.Action == EMythicEngagementAction::Strike) --Remaining;
        }
    }
    int32 Reserved = 0;
    for (const auto Candidate : Contenders) {
        const auto Entity = Candidate.Entity;
        auto& Target = Targets.Rows[Candidate.Target];
        const FMassEntityView Row(Manager, Entity);
        const auto& Attacker = Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId();
        const auto& Frame = Row.GetFragmentData<FTransformFragment>().GetTransform();
        const auto& Shape = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
        auto& Fight = Row.GetFragmentData<FMythicNpcFightFragment>();
        auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        auto& Move = Row.GetFragmentData<FMassMoveTargetFragment>();
        const FVector Offset = Frame.GetLocation() - Target.Position;
        const bool bStrike = Candidate.Action == EMythicEngagementAction::Strike;
        const bool bInReach = Candidate.DistanceSquared <= FMath::Square(Fight.Reach);
        bool bStartStrike = false;
        if (bStrike) {
            const FVector Outward = Offset.GetSafeNormal2D();
            if (!Candidate.bReserved) {
                const float Speed = Agent.TopSpeed();
                Fight.ApproachUntil = Now + Navigation.RetrySeconds + (Speed > 0.f ? Offset.Size2D() / Speed : 0.);
            }
            const float Stop = Row.GetFragmentDataPtr<FMythicCreatureFragment>()
                ? Fight.Reach * Rules.StrikeApproachFraction : Decisions.PursueAcceptanceRadius;
            Agent.Pursue(Target.Position + Outward * FMath::Max(0.f, Stop - Shape.Radius), Shape.Radius, bInReach || Candidate.bStriking);
            if (Agent.bHold) Move.Forward = -Outward;
            bStartStrike = bInReach && !Candidate.bStriking && FVector::DotProduct(Frame.GetRotation().GetForwardVector(), -Outward) > Facing;
        } else {
            Support(Agent, Move, Target, Candidate.Action, Offset, Fight.Reach, Shape.Radius, Decisions.SupportSpacing);
        }

        // Movement and support use Mass alone. Prepare GAS when a reserved attacker can arrive by the next decision.
        const double Arrival = Fight.Reach + Agent.TopSpeed() * Cadence->IntervalSeconds;
        if (!Candidate.bStriking && (!bStrike || Candidate.DistanceSquared > FMath::Square(Arrival))) {
            Living->CancelHuskRequest(Entity);
            continue;
        }
        const auto Priority = bStartStrike ? EMythicHuskDemand::Strike : EMythicHuskDemand::Approach;
        if (!Living->RequestHusk(Entity, Attacker, Priority, Target.Viewer, Candidate.DistanceSquared,
                                 Now + Cadence->IntervalSeconds)) {
            if (!Candidate.bStriking) Brain->ReleaseStrike(Attacker);
            continue;
        }
        if (bStartStrike) Contenders[Reserved++] = Candidate;
    }
    Living->ServiceHusks(Manager, Now);
    for (int32 i = 0; i < Reserved; ++i) {
        const auto& Candidate = Contenders[i];
        auto* Body = Living->FindHusk(Candidate.Entity);
        if (Body && Body->TryStrike(Targets.Rows[Candidate.Target].Handle)) {
            Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Candidate.Entity).LastStrike = Now;
        } else if (Body || !Living->HasHuskDemand(Candidate.Entity)) {
            Brain->ReleaseStrike(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Candidate.Entity).GetEntityId());
        }
    }
}
