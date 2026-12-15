#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureAIController.h"
#include "AI/NPCs/MythicNpcHusk.h"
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
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
struct FOpponent {
    FMythicStrikeTarget Handle;
    FPrimaryAssetId Definition;
    FMythicKindId Kind;
    FVector Position;
    FVector Forward;
    FVector Velocity;
    float Strength;
    FMassViewerHandle Viewer;
    double SupportArea = 0.;
    int32 Previous = INDEX_NONE;
};

struct FOpponents {
    TArray<FOpponent, TInlineAllocator<4>> Rows;
    TMap<FMythicCellCoord, int32> ByCell;
    int32 PlayerCount = 0;

    void Add(const FMythicCellCoord& Cell, FOpponent Entry) {
        auto& Head = ByCell.FindOrAdd(Cell, INDEX_NONE);
        Entry.Previous = Head;
        Head = Rows.Add(MoveTemp(Entry));
    }
};

void GatherPlayers(UWorld& World, const UMythicLivingWorldSubsystem& Living, FOpponents& Out) {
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
        Out.Rows.Add({Target, Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId,
            Living.GetKindRelations().Find(Presentation->GetAuthorityKind()), Pawn->GetActorLocation(),
            Pawn->GetActorForwardVector(), Pawn->GetVelocity(), Condition.Strength, Viewer.Handle});
    }
    Out.PlayerCount = Out.Rows.Num();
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

bool WantsFight(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const FMythicCreatureFragment& Kind, const FMythicNpcFightFragment& Fight, const FOpponent& Other,
    const FVector& Offset, double DistanceSquared, bool bStruck) {
    const auto& Relations = Living.GetKindRelations();
    const auto Stance = Relations.Get(Relations.FromSource(Kind.SpeciesId), Other.Kind);
    if (!bStruck && Stance.Predation <= 0.f && Stance.Competition <= 0.f) return false;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    FMythicEncounterUtilityInput Input;
    Input.bSeen = true;
    Input.bCanEngage = true;
    Input.bHitUs = bStruck;
    Input.Predation = Stance.Predation;
    Input.Competition = Stance.Competition;
    Input.Threat = bStruck ? FMath::Max(Stance.Threat, Rules.StruckThreat) : Stance.Threat;
    Input.Aggression = FMath::Clamp(Kind.CurrentAggression, 0.f, 1.f);
    Input.Temperament = Fight.Temperament;
    Input.Proximity = 1.f - FMath::Clamp(static_cast<float>(FMath::Sqrt(DistanceSquared)) / Fight.Pursuit, 0.f, 1.f);
    Input.Approach = FMath::Clamp(static_cast<float>(FVector::DotProduct(Other.Velocity, Offset.GetSafeNormal2D()))
        / Rules.FullApproachSpeed, 0.f, 1.f);
    float Thirst = 0.f;
    Living.ReadNpcNeeds(Entity, Identity.GetEntityId(), Input.Hunger, Thirst);
    if (const auto* Body = Living.FindHusk(Entity)) {
        const auto Self = MythicEncounter::ReadCondition(*Body, &Living, Rules.CapabilityExponent, Tuning);
        const auto Assessment = MythicEncounter::Assess(Input.Threat, Kind.EcologicalPressure, Self.Strength, Other.Strength, Tuning);
        Input.Readiness = Self.Readiness;
        Input.Advantage = Assessment.Advantage;
        Input.Risk = Assessment.Risk;
    }
    const auto Choice = ChooseMythicEncounterUtility(Input, Tuning);
    return Choice.Mode == EMythicEncounterMode::Hunt || Choice.Mode == EMythicEncounterMode::Defend
        || Choice.Mode == EMythicEncounterMode::Contest;
}

int32 SelectOpponent(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const FMythicCreatureFragment* Kind, const FMythicNpcFightFragment& Fight, const FVector& Center, const FVector& Anchor,
    const FOpponents& Targets, double Now) {
    if (Fight.Reach <= 0.f || Targets.Rows.IsEmpty()) return INDEX_NONE;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const bool bRecall = Now < Fight.RememberUntil;
    const bool bLeashed = FVector::DistSquaredXY(Anchor, Center) > FMath::Square(Rules.PursuitLeash);
    int32 Current = INDEX_NONE;
    int32 Best = INDEX_NONE;
    double Nearest = TNumericLimits<double>::Max();
    const auto Consider = [&](int32 i) {
        const auto& Other = Targets.Rows[i];
        const bool bKnown = Fight.Opponent == Other.Handle.Id;
        const bool bFocus = bRecall && Fight.Focus == Other.Handle.Id;
        if (!bFocus && (bLeashed || (bRecall && Fight.bOrdered) || (!Kind && !Fight.bHostile))) return false;
        const FVector Offset = Center - Other.Position;
        const double Dist = Offset.SizeSquared();
        const float Range = bFocus && Fight.bOrdered ? Fight.Pursuit * Rules.OrderedAwarenessScale
            : (bFocus || bKnown) ? Fight.Pursuit : Fight.Awareness;
        if (Dist > FMath::Square(Range) || (!bFocus && !bKnown && Dist >= Nearest)) return false;
        if (Kind && !(bFocus && Fight.bOrdered) && !WantsFight(Living, Entity, Identity, *Kind, Fight, Other, Offset, Dist, bFocus)) return false;
        if (!bKnown && !FMythicCombatQueryResolver::HasLineOfSight(*Living.GetWorld(), Center, Other.Position, nullptr,
            Other.Handle.GetActor())) return false;
        if (bFocus) return true;
        if (bKnown) {
            if (!bRecall || Fight.Focus == Fight.Opponent) return true;
            Current = i;
            return false;
        }
        Best = i;
        Nearest = Dist;
        return false;
    };
    for (int32 i = 0; i < Targets.PlayerCount; ++i) {
        if (Consider(i)) return i;
    }
    if (!Targets.ByCell.IsEmpty() && Kind && Living.GetKindRelations().HuntsSource(Kind->SpeciesId)) {
        const auto& Grid = *Living.GetTerritoryGrid();
        const auto Span = FVector(FMath::Max(Fight.Pursuit, Fight.Awareness));
        const auto Min = Grid.WorldToCell(Center - Span);
        const auto Max = Grid.WorldToCell(Center + Span);
        for (int32 X = Min.X; X <= Max.X; ++X) {
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y) {
                const auto* First = Targets.ByCell.Find({X, Y});
                for (int32 i = First ? *First : INDEX_NONE; i != INDEX_NONE; i = Targets.Rows[i].Previous) {
                    if (Consider(i)) return i;
                }
            }
        }
    }
    return Current != INDEX_NONE ? Current : Best;
}
}

UMythicNpcFightProcessor::UMythicNpcFightProcessor() : Agents(*this), Livestock(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UMythicNpcPathProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteBefore.Add(UMythicActorSpawnProcessor::StaticClass()->GetFName());
}

void UMythicNpcFightProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Livestock.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Livestock.AddRequirement<FMythicHusbandryFragment>(EMassFragmentAccess::ReadOnly);
    Livestock.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Livestock.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Livestock.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Livestock.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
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
    const double Until = Now + Cadence->IntervalSeconds;
    FOpponents Targets;
    GatherPlayers(World, *Living, Targets);
    const auto* Stock = Living->GetDomesticPopulation();
    if (Stock && Stock->HasSites() && Views) {
        const auto& Viewers = FMythicMassViewers::Read(World);
        const auto& Tuning = MythicEncounter::GetTuning();
        Livestock.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
            const auto Ids = Chunk.GetFragmentView<FMythicIdentityFragment>();
            const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
            const auto Velocity = Chunk.GetFragmentView<FMassVelocityFragment>();
            const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
            for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                const auto Row = Chunk.GetEntity(i);
                const auto* View = Views->Find(Row);
                if (!View || Views->HasCorpse(View->Frame.Instance)) continue;
                const auto& Pose = Transforms[i].GetTransform();
                auto Strength = FMythicEncounterCondition{}.Strength;
                if (const auto* Body = Living->FindHusk(Row)) {
                    if (Body->Health().IsDead()) continue;
                    Strength = MythicEncounter::ReadCondition(*Body, Living, Tuning.Utility.CapabilityExponent, Tuning).Strength;
                }
                const auto Center = Pose.GetLocation() + FVector::UpVector * Shapes[i].CenterHeightOffset;
                int32 Nearest = INDEX_NONE;
                Viewers.NearestSquared(Center, 0., &Nearest);
                const auto Viewer = Viewers.All().IsValidIndex(Nearest) ? Viewers.All()[Nearest].Handle : FMassViewerHandle{};
                Targets.Add(Living->GetTerritoryGrid()->WorldToCell(Center), {{Row, Ids[i].GetEntityId()}, View->Frame.Cover(),
                    Living->GetKindRelations().Find(Ids[i].GetKindTag()), Center, Pose.GetRotation().GetForwardVector(),
                    Velocity[i].Value, Strength, Viewer});
            }
        });
    }
    Contenders.Reset();
    const float Facing = GetDefault<UMythicCombatSettings>()->CreatureStrikeMinFacingDot;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const auto& Decisions = UMythicDecisionSettings::Get();
    const auto& Navigation = UMythicPopulationSettings::Get().Agents;
    TArray<int32, TInlineAllocator<4>> Demand;
    Demand.SetNumZeroed(Targets.Rows.Num());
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
            if (Fight.Reach <= 0.f && !Agent.bEngaged) continue;
            Fight.bAssessed = true;
            const auto Entity = Chunk.GetEntity(i);
            const auto& Identity = Identities[i];
            const auto& Attacker = Identity.GetEntityId();
            const auto& Frame = Transforms[i].GetTransform();
            const auto& Shape = Shapes[i];
            const FVector Center = Frame.GetLocation() + FVector::UpVector * Shape.CenterHeightOffset;
            const int32 Selected = SelectOpponent(*Living, Entity, Identity, Kinds.IsEmpty() ? nullptr : &Kinds[i],
                Fight, Center, Agent.Anchor, Targets, Now);
            if (Selected == INDEX_NONE) {
                if (Agent.bEngaged) {
                    Fight.Opponent.Reset();
                    Agent.bEngaged = Agent.bHold = false;
                    Agent.bReplan = true;
                    Brain->ReleaseStrike(Attacker);
                    Living->CancelHuskRequest(Entity);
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
            if (Views && !Kinds.IsEmpty() && !Agent.bEngaged) Views->Publish(Manager, *Living, Entity);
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
    // Reserve every role, including distant flanks, before giving the closest supporters any spare places.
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
                const float Speed = FMath::Max(Agent.RunSpeed, Agent.Speed);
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

        int32& Remaining = Demand[Candidate.Target];
        if (!bStrike && Remaining <= 0) {
            Living->CancelHuskRequest(Entity);
            continue;
        }
        if (!Living->RequestHusk(Entity, Attacker, bStrike ? EMythicHuskDemand::Strike : EMythicHuskDemand::Effect,
                                Target.Viewer, Candidate.DistanceSquared, Until)) {
            if (bStrike) Brain->ReleaseStrike(Attacker);
            continue;
        }
        if (!bStrike) --Remaining;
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
