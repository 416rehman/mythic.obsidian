#include "Mass/Processors/MythicNpcPathProcessor.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "NavCorridor.h"
#include "NavigationSystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
void NextSegment(FMassNavMeshCachedPathFragment& Route, FMassNavMeshShortPathFragment& Segment, float Radius) {
    const uint8 Leading = Route.NavPathNextStartIndex ? Route.NumLeadingPoints : 0;
    Segment.RequestShortPath(Route.Corridor, Route.NavPathNextStartIndex, Leading, Radius);
    if (Segment.bPartialResult) {
        Route.NavPathNextStartIndex += Segment.NumPoints - Segment.NumPointsBeyondUpdate - Route.NumLeadingPoints;
    }
}
}

UMythicNpcPathProcessor::UMythicNpcPathProcessor() : Records(*this), Agents(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    // The first admission runs before any NPC has a movement archetype.
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UMythicTravelerRouteProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Tasks);
}

void UMythicNpcPathProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Records.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Records.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Records.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Records.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Records.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Records.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);

    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicDomesticFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FAgentHeightFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassNavMeshCachedPathFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcPathProcessor::Gather(FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcAgentCensus);
    Candidates.Reset();
    NextCandidate = 0;
    // Dormant chunks are disjoint even when several viewers stand in the same settlement.
    Records.ForEachEntityChunk(Context, [this](FMassExecutionContext& Chunk) {
        Candidates.Append(Chunk.GetEntities());
    });
}

void UMythicNpcPathProcessor::Admit(FMassEntityManager& Manager, FMassExecutionContext& Context, UNavigationSystemV1& Nav,
    const UMythicTerritoryGrid& Grid, const FMythicMassViewers& Viewers) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcAgentAdmission);
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& Placement = UMythicIdentitySettings::Get();
    TArray<MythicPedFactory::FAgentSite> Sites;
    int32 Remaining = Settings.Agents.ProjectionsPerFrame;
    while (Remaining-- > 0 && NextCandidate < Candidates.Num()) {
        const auto Entity = Candidates[NextCandidate++];
        if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity)
            || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity) || !Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(Entity)) continue;
        const auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        const bool bAtAnchor = Record.bHasSpawnOverride && Grid.WorldToCell(Record.SpawnOverridePos) == Record.Cell;
        FVector Point = bAtAnchor ? Record.SpawnOverridePos : Grid.CellToWorld(Record.Cell);
        if (!bAtAnchor) {
            const float Radius = FMath::Min(Placement.SpawnScatterRadius, Grid.GetCellSize() * .5f);
            Point += MythicPlacement::ScatterOffset(Record.GetNameSeed(), Radius);
        }
        if (!Viewers.WithinRange(Point, Settings.MaxPreparationDistance)) continue;
        if (bAtAnchor && Manager.DoesEntityHaveElement<FMythicPlacementFragment>(Entity)) {
            Sites.Add({Entity, Point});
            continue;
        }
        FNavLocation Floor;
        if (Nav.ProjectPointToNavigation(Point, Floor, Placement.NavProjectionExtent)) Sites.Add({Entity, Floor.Location});
    }
    if (!Sites.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredChangeCompositionCommand>([Sites = MoveTemp(Sites)](FMassEntityManager& Entities) {
            auto* Living = Entities.GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
            if (Living && Living->IsSystemActive()) MythicPedFactory::ActivateAgents(Entities, *Living, Sites);
        });
    }
}

void UMythicNpcPathProcessor::StartRoutes(FMassEntityManager& Manager, UNavigationSystemV1& Nav, const FMythicMassViewers& Viewers,
    double Now, double KeepRadius, TArray<FMassEntityHandle>& Release) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRouteStarts);
    const auto& Settings = UMythicPopulationSettings::Get().Agents;
    const auto Extent = UMythicIdentitySettings::Get().NavProjectionExtent;
    int32 Remaining = Settings.PathsPerFrame;
    while (!Waiting.IsEmpty() && Remaining > 0 && InFlight < Settings.PathsInFlight) {
        const auto Entity = Waiting.PopFrontValue();
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || !Agent->bQueued) continue;
        Agent->bQueued = false;
        if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity) || Manager.DoesEntityHaveElement<FMythicCognitiveTag>(Entity)) continue;
        const auto& Key = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
        if (!Agent->WantsRoute(Key)) continue;
        const auto Point = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
        if (!Viewers.WithinRange(Point, KeepRadius)) continue;
        --Remaining;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        FNavLocation Floor;
        if (!Nav.ProjectPointToNavigation(Point, Floor, Extent)) {
            Release.Add(Entity);
            continue;
        }
        if (!Agent->bEngaged && !Agent->bTravel) {
            Agent->Destination = Agent->Anchor + MythicPlacement::ScatterOffset(HashCombineFast(Key.Seed, Agent->Walk++), Agent->RoamRadius);
        }
        const FVector& Goal = Agent->bEngaged ? Agent->CombatGoal : Agent->Destination;
        if (!Viewers.WithinRange(Goal, KeepRadius)) {
            if (!Agent->bEngaged && Agent->bTravel) Release.Add(Entity);
            continue;
        }
        const float Radius = Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius;
        const float Height = Manager.GetFragmentDataChecked<FAgentHeightFragment>(Entity).Height;
        RequestPath(Nav, FNavAgentProperties(Radius, Height), Entity, *Agent, Floor.Location, Goal);
    }
}

void UMythicNpcPathProcessor::RequestPath(UNavigationSystemV1& Nav, const FNavAgentProperties& Props, FMassEntityHandle Entity,
    FMythicNpcAgentFragment& Agent, const FVector& Start, const FVector& End) {
    const auto* Data = Nav.GetNavDataForProps(Props, Start);
    if (!Data) return;
    FNavLocation Goal;
    if (!Nav.ProjectPointToNavigation(End, Goal, UMythicIdentitySettings::Get().NavProjectionExtent, Data)
        || FVector::DistSquaredXY(Start, Goal.Location) <= FMath::Square(Props.AgentRadius)) return;
    FPathFindingQuery Query(this, *Data, Start, Goal.Location);
    Query.SetAllowPartialPaths(false);
    Agent.Request = Nav.FindPathAsync(Props, Query, FNavPathQueryDelegate::CreateUObject(this, &ThisClass::ReceivePath, Entity));
    if (Agent.Request != INVALID_NAVQUERYID) ++InFlight;
}

void UMythicNpcPathProcessor::ReceivePath(uint32 Request, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path, FMassEntityHandle Entity) {
    --InFlight;
    Replies.Add({Entity, Request, Result == ENavigationQueryResult::Success ? MoveTemp(Path) : nullptr});
}

void UMythicNpcPathProcessor::ApplyPaths(FMassEntityManager& Manager, const FMythicNpcAgentSettings& Settings, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPathReplies);
    for (auto& Reply : Replies) {
        const auto Entity = Reply.Entity;
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || Reply.Request != Agent->Request) continue;
        Agent->Request = INVALID_NAVQUERYID;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        if (Agent->bReplan || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)
            || Manager.DoesEntityHaveElement<FMythicCognitiveTag>(Entity)
            || !Reply.Path || !Reply.Path->IsValid() || Reply.Path->IsPartial()) continue;
        Reply.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
        if (Reply.Path->GetPathPoints().Num() < 2) continue;

        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        auto& Route = Manager.GetFragmentDataChecked<FMassNavMeshCachedPathFragment>(Entity);
        auto& Segment = Manager.GetFragmentDataChecked<FMassNavMeshShortPathFragment>(Entity);
        FNavCorridorParams Params;
        Params.SetFromWidth(Target.SlackRadius * 2.f);
        auto Corridor = MakeShared<FNavCorridor>();
        Corridor->BuildFromPath(*Reply.Path, Reply.Path->GetFilter(), Params);
        if (!Corridor->IsValid()) continue;
        Route.NavPath = MoveTemp(Reply.Path);
        Route.Corridor = MoveTemp(Corridor);
        Route.PathSource = EMassNavigationPathSource::NavMesh;
        Route.NavPathNextStartIndex = 0;
        NextSegment(Route, Segment, Target.SlackRadius);
        const bool bRun = Agent->bEngaged || (Agent->bTravel && Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity));
        Target.DesiredSpeed.Set(bRun ? FMath::Max(Agent->RunSpeed, Agent->Speed) : Agent->Speed);
        Target.IntentAtGoal = EMassMovementAction::Stand;
        Target.bSteeringFallingBehind = false;
        Target.CreateNewAction(EMassMovementAction::Move, *Manager.GetWorld());
    }
    Replies.Reset();
}

void UMythicNpcPathProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRoutes);
    UWorld& World = *Manager.GetWorld();
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Census = World.GetSubsystem<UMythicPopulationCensusSubsystem>();
    auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
    const auto* Grid = Living && Living->IsSystemActive() ? Living->GetTerritoryGrid() : nullptr;
    if (!Census || !Grid) return;
    const auto& Viewers = FMythicMassViewers::Read(World);
    const auto& Population = UMythicPopulationSettings::Get();
    const auto& Settings = Population.Agents;
    const auto* Clock = GetDefault<UMythicClockSettings>();
    const double Now = UMythicClockSubsystem::Now(World);
    if (Nav && Viewers.NumPlayers() && NextCandidate >= Candidates.Num() && UMythicClockSubsystem::TryStepCadence(&World, Clock->AdmissionCadenceId, LastCensus)) {
        Gather(Context);
    }
    if (Nav && Viewers.NumPlayers() && NextCandidate < Candidates.Num()) Admit(Manager, Context, *Nav, *Grid, Viewers);
    ApplyPaths(Manager, Settings, Now);

    auto* Registry = Living->GetPersistentNPCRegistry();
    auto* Interest = World.GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    const double KeepRadius = Population.MaxPreparationDistance + Population.BodyRetentionMarginCells * Grid->GetCellSize();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    TArray<FMassEntityHandle> Release;
    Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        if (!Nav || !Viewers.NumPlayers()) {
            Release.Append(Chunk.GetEntities());
            return;
        }
        if (Chunk.DoesArchetypeHaveTag<FMythicDeadTag>()) {
            for (const auto Entity : Chunk.GetEntities()) {
                if (!Views || !Views->Lingers(Entity)) Release.Add(Entity);
            }
            return;
        }
        const bool bEmbodied = Chunk.DoesArchetypeHaveTag<FMythicCognitiveTag>();
        if (!bEmbodied && !FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame(Chunk)) return;
        auto Records = Chunk.GetMutableFragmentView<FMythicIdentityFragment>();
        auto Significance = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
        auto Homes = Chunk.GetMutableFragmentView<FMythicDomesticFragment>();
        auto Movement = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        auto Animation = Chunk.GetMutableFragmentView<FMythicNpcAnimationFragment>();
        auto Transforms = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Velocities = Chunk.GetMutableFragmentView<FMassVelocityFragment>();
        auto Targets = Chunk.GetMutableFragmentView<FMassMoveTargetFragment>();
        auto Routes = Chunk.GetMutableFragmentView<FMassNavMeshCachedPathFragment>();
        auto Segments = Chunk.GetMutableFragmentView<FMassNavMeshShortPathFragment>();
        const auto Schedules = Chunk.GetFragmentView<FMythicScheduleFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const auto Heights = Chunk.GetFragmentView<FAgentHeightFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            const auto Entity = Chunk.GetEntity(i);
            auto& Agent = Movement[i];
            auto& Record = Records[i];
            auto& Key = Animation[i];
            auto& Target = Targets[i];
            auto& Route = Routes[i];
            auto& Segment = Segments[i];
            auto& Transform = Transforms[i].GetMutableTransform();
            if (bEmbodied) {
                if (const auto* Body = Living->FindEmbodiedActor(Entity)) {
                    Transform.SetLocation(Body->GetActorLocation() - FVector::UpVector * (Heights[i].Height * .5f));
                    Transform.SetRotation(Body->GetActorQuat());
                    Velocities[i].Value = Body->GetVelocity();
                    Target.Center = Transform.GetLocation();
                }
            }
            const FVector Point = Transform.GetLocation();
            if (!Viewers.WithinRange(Point, KeepRadius)) {
                Release.Add(Entity);
                continue;
            }
            if (!Schedules.IsEmpty() && Key.Activity != Schedules[i].Phase) {
                Key.Activity = Schedules[i].Phase;
                Key.StartedAt = Now;
            }
            const auto Cell = Grid->WorldToCell(Point);
            if (Cell != Record.Cell) {
                Record.Cell = Cell;
                Significance[i].bDirty = true;
                Census->NotifyEntityMoved(Entity, Cell);
                if (Registry) Registry->UpdateResidentCell(Record.GetEntityId(), Cell);
                if (Interest) Interest->Forget(Entity);
            }

            const bool bInvalid = Route.NavPath && !Route.NavPath->IsValid();
            if (Agent.bReplan || bEmbodied || bInvalid || Segment.bDone) {
                if (Segment.bDone && Segment.bPartialResult && !Agent.bReplan && !bEmbodied && !bInvalid) {
                    NextSegment(Route, Segment, Radii[i].Radius);
                    continue;
                }
                if (Target.GetCurrentAction() == EMassMovementAction::Move) {
                    Target.CreateNewAction(EMassMovementAction::Stand, World);
                    Target.Center = Point;
                    Target.DistanceToGoal = 0.f;
                    if (Segment.bDone && !Agent.bEngaged && Agent.bTravel && !Agent.bReplan) {
                        Agent.bTravel = false;
                        Agent.Anchor = Point;
                        if (!Homes.IsEmpty() && !Homes[i].Site.IsValid()) Homes[i].Center = Point;
                    }
                    Route = {};
                    Segment.Reset();
                    Agent.RetryAt = Agent.bEngaged ? Now : Now + Settings.RestSeconds;
                }
                if (Agent.bReplan || bEmbodied) {
                    Agent.bReplan = false;
                    Agent.Request = INVALID_NAVQUERYID;
                    Agent.RetryAt = Now;
                }
            }
            if (bEmbodied || Agent.bQueued || Agent.Request || Route.NavPath || Now < Agent.RetryAt) continue;
            if (!Agent.WantsRoute(Key)) continue;
            Waiting.Add(Entity);
            Agent.bQueued = true;
        }
    });
    if (Nav && Viewers.NumPlayers()) StartRoutes(Manager, *Nav, Viewers, Now, KeepRadius, Release);
    else Waiting.Reset();
    if (!Release.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredSetCommand>([Release = MoveTemp(Release)](FMassEntityManager& Entities) {
            MythicPedFactory::ReleaseAgents(Entities, Release);
        });
    }
}
