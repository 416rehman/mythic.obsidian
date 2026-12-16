#include "Mass/Processors/MythicNpcPathProcessor.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Landscape.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "NavCorridor.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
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
double MaxSlope(const ANavigationData& Data) {
    const auto* Mesh = Cast<ARecastNavMesh>(&Data);
    return Mesh ? FMath::DegreesToRadians(Mesh->AgentMaxSlope) : UE_DOUBLE_PI / 4.;
}

bool TraceFloor(const UWorld& World, const FVector& Point, double Above, double Below, double WalkableZ, FHitResult& Hit) {
    return World.LineTraceSingleByObjectType(Hit, Point + FVector::UpVector * Above, Point - FVector::UpVector * Below,
        FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(MythicNpcFloor), true))
        && !Hit.bStartPenetrating && Hit.ImpactNormal.Z >= WalkableZ;
}

// A streaming proxy can unload after a tile crossing. Keep the landscape that owns the tile lookup.
ALandscapeProxy* SupportingLandscape(const FHitResult& Hit) {
    auto* Proxy = Cast<ALandscapeProxy>(Hit.GetActor());
    if (!Proxy) return nullptr;
    if (auto* Landscape = Proxy->GetLandscapeActor()) return Landscape;
    return Proxy;
}

double SurfaceHeight(const FMythicNpcFloor& Floor, const FVector& Point, double Expected, double Tolerance) {
    const auto* Terrain = Floor.Terrain.Get();
    if (!Terrain) return Expected;
    const auto Z = Terrain->GetHeightAtLocation(Point, EHeightfieldSource::Complex);
    return Z.IsSet() && FMath::Abs(Expected - *Z) <= Tolerance ? *Z : Expected;
}

// Broad cell projections can select disconnected polygons above the landscape. Confirm the actual layer before admission.
bool FindSupport(const ANavigationData& Data, const FVector& Point, const FVector& Extent, double Tolerance,
    double WalkableZ, FHitResult& Hit) {
    FNavLocation NavFloor;
    if (!Data.ProjectPoint(Point, NavFloor, Extent)
        || !TraceFloor(*Data.GetWorld(), NavFloor.Location, Tolerance, Extent.Z, WalkableZ, Hit)) return false;
    if (FMath::Abs(NavFloor.Location.Z - Hit.ImpactPoint.Z) <= Tolerance) return true;
    // Keep the contact at this XY, not the edge of a different platform within the scatter extent.
    return Data.ProjectPoint(Hit.ImpactPoint, NavFloor, FVector(Tolerance))
        && NavFloor.Location.Equals(Hit.ImpactPoint, Tolerance);
}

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
    Agents.AddRequirement<FMythicSaddleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicDomesticFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly);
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
    const UMythicTerritoryGrid& Grid, const FMythicMassViewers& Viewers, const UMythicLivingWorldSubsystem& Population) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcAgentAdmission);
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& Placement = UMythicIdentitySettings::Get();
    const auto* Data = Nav.GetDefaultNavDataInstance();
    if (!Data) return;
    const double WalkableZ = FMath::Cos(MaxSlope(*Data));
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
        FHitResult Floor;
        if (FindSupport(*Data, Point, Placement.NavProjectionExtent, Settings.Agents.FloorTolerance, WalkableZ, Floor)) {
            if (!bAtAnchor && !MythicPedFactory::CanIntroduce(Manager, Population, Entity, Record, Floor.ImpactPoint)) continue;
            Sites.Add({Entity, Floor.ImpactPoint, FVector3f(Floor.ImpactNormal), SupportingLandscape(Floor)});
        }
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
    auto Extent = UMythicIdentitySettings::Get().NavProjectionExtent;
    Extent.Z = Settings.FloorTolerance;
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
        auto Point = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
        if (Agent->Floor.bSampled) Point.Z = Agent->Floor.NavigationZ;
        if (!Viewers.WithinRange(Point, KeepRadius)) continue;
        --Remaining;
        Agent->bRefresh = false;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        FNavLocation Floor;
        if (!Nav.ProjectPointToNavigation(Point, Floor, Extent)) {
            Release.Add(Entity);
            continue;
        }
        if (!Agent->bEngaged && !Agent->bEscaping && !Agent->bTravel) {
            Agent->Destination = Agent->Anchor + MythicPlacement::ScatterOffset(HashCombineFast(Key.Seed, Agent->Walk++), Agent->RoamRadius);
        }
        const FVector& Goal = Agent->bEngaged || Agent->bEscaping ? Agent->CombatGoal : Agent->Destination;
        if (!Viewers.WithinRange(Goal, KeepRadius)) {
            if (!Agent->bEngaged && !Agent->bEscaping && Agent->bTravel) Release.Add(Entity);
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
        Agent->bRunning = Agent->bEngaged || Agent->bEscaping || (Agent->bTravel && Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity));
        Agent->BlockedTime = 0.f;
        Agent->ProgressAt = 0.f;
        Agent->RetryAt = Now;
        Target.DesiredSpeed.Set(Agent->RouteSpeed());
        Target.IntentAtGoal = EMassMovementAction::Stand;
        Target.bSteeringFallingBehind = false;
        if (Target.GetCurrentAction() != EMassMovementAction::Move) Target.CreateNewAction(EMassMovementAction::Move, *Manager.GetWorld());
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
    if (Nav && Viewers.NumPlayers() && NextCandidate < Candidates.Num()) Admit(Manager, Context, *Nav, *Grid, Viewers, *Living);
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
        const bool bRidden = Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>();
        if (!bEmbodied && !bRidden && !FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame(Chunk)) return;
        const auto Saddles = Chunk.GetFragmentView<FMythicSaddleFragment>();
        auto Records = Chunk.GetMutableFragmentView<FMythicIdentityFragment>();
        auto Significance = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
        auto Homes = Chunk.GetMutableFragmentView<FMythicDomesticFragment>();
        const auto Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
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
            if (Agent.SpeedValidUntil <= Now) Living->RefreshAgentMovement(Entity, Conditions[i], Now);
            auto& Record = Records[i];
            auto& Key = Animation[i];
            auto& Target = Targets[i];
            auto& Route = Routes[i];
            auto& Segment = Segments[i];
            auto& Transform = Transforms[i].GetMutableTransform();
            if (bRidden) {
                if (const auto* Seat = Saddles[i].Seat.Get()) {
                    Transform = Seat->GroundPose();
                    Velocities[i].Value = Seat->GetVelocity();
                    Target.Center = Transform.GetLocation();
                }
            } else if (bEmbodied) {
                if (const auto* Body = Living->FindEmbodiedActor(Entity)) {
                    Transform.SetLocation(Body->GetActorLocation() - FVector::UpVector * (Heights[i].Height * .5f));
                    Transform.SetRotation(Body->GetActorQuat());
                    Velocities[i].Value = Body->GetVelocity();
                    Target.Center = Transform.GetLocation();
                }
            }
            const FVector Point = Transform.GetLocation();
            if (!bRidden && !Viewers.WithinRange(Point, KeepRadius)) {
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

            if (bRidden) continue;
            const bool bInvalid = Route.NavPath && !Route.NavPath->IsValid();
            if (Agent.bReplan || bEmbodied || bInvalid || Segment.bDone) {
                if (Segment.bDone && Segment.bPartialResult && !Agent.bReplan && !bEmbodied && !bInvalid) {
                    NextSegment(Route, Segment, Radii[i].Radius);
                    Agent.ProgressAt = Agent.BlockedTime = 0.f;
                    continue;
                }
                if (Target.GetCurrentAction() == EMassMovementAction::Move) {
                    Target.CreateNewAction(EMassMovementAction::Stand, World);
                    Target.Center = Point;
                    Target.DistanceToGoal = 0.f;
                    if (Segment.bDone && !Agent.bEngaged && !Agent.bEscaping && Agent.bTravel && !Agent.bReplan) {
                        Agent.bTravel = false;
                        Agent.Anchor = Point;
                        if (!Homes.IsEmpty() && !Homes[i].Site.IsValid()) Homes[i].Center = Point;
                    }
                    Route = {};
                    Segment.Reset();
                    Agent.RetryAt = Agent.bEngaged || Agent.bEscaping ? Now : Now + Settings.RestSeconds;
                }
                if (Agent.bReplan || bEmbodied) {
                    Agent.bReplan = Agent.bRefresh = false;
                    Agent.Request = INVALID_NAVQUERYID;
                    Agent.RetryAt = Now;
                }
            }
            if (Route.NavPath) Target.DesiredSpeed.Set(Agent.RouteSpeed());
            if (bEmbodied || Agent.bQueued || Agent.Request || (Route.NavPath && !Agent.bRefresh) || Now < Agent.RetryAt) continue;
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

UMythicNpcGroundProcessor::UMythicNpcGroundProcessor() : Moving(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
    ExecutionOrder.ExecuteBefore.Add(UMassNavigationObstacleGridProcessor::StaticClass()->GetFName());
}

void UMythicNpcGroundProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Moving.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Moving.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::None);
    Moving.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Moving.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcGroundProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassGround);
    UWorld& World = *Manager.GetWorld();
    const auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
    const auto* Data = Nav ? Nav->GetDefaultNavDataInstance() : nullptr;
    if (!Data) return;
    const auto& Rules = UMythicPopulationSettings::Get().Agents;
    const double Slope = MaxSlope(*Data);
    const double Grade = FMath::Tan(Slope);
    // Queue each nearby identity once. Resolve its latest contact when its turn comes, even if it has stopped.
    auto Queue = [&](FMassEntityHandle Entity, FMythicNpcFloor& Floor) {
        if (Floor.bPending) return;
        Pending.Add(Entity);
        Floor.bPending = true;
    };
    Moving.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        if (!FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame(Chunk)) return;
        auto Agents = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        auto Poses = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Velocities = Chunk.GetMutableFragmentView<FMassVelocityFragment>();
        auto Desired = Chunk.GetMutableFragmentView<FMassDesiredMovementFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const bool bNear = Chunk.DoesArchetypeHaveTag<FMassHighLODTag>() || Chunk.DoesArchetypeHaveTag<FMassMediumLODTag>();
        Probes.Reset();
        Indices.Reset();
        double Range = Rules.FloorStride;
        for (int32 i = 0; i < Agents.Num(); ++i) {
            auto& Floor = Agents[i].Floor;
            auto& Pose = Poses[i].GetMutableTransform();
            const bool bMoving = !Velocities[i].Value.IsNearlyZero();
            const bool bStopped = Floor.bMoving && !bMoving;
            Floor.bMoving = bMoving;
            auto Point = Pose.GetLocation();
            const double Travel = FVector::DistSquaredXY(Point, Floor.Contact);
            if (Floor.bSampled && !bStopped && Travel < FMath::Square(Rules.FloorStride)) {
                if (bNear && !Floor.bPrecise) Queue(Chunk.GetEntity(i), Floor);
                if (Travel > 0.) {
                    Point.Z = SurfaceHeight(Floor, Point, Floor.HeightAt(Point), Rules.FloorTolerance);
                    Pose.SetLocation(Point);
                }
                continue;
            }
            // Steering is planar. Search only the walkable layer reached by this step, including a long LOD step.
            Range = FMath::Max(Range, FMath::Sqrt(Travel));
            Indices.Add(i);
            if (Floor.bSampled) Point.Z = Floor.NavigationZ;
            Probes.Emplace_GetRef(Point).bHintProjection2D = true;
        }
        if (Probes.IsEmpty()) return;
        Data->BatchProjectPoints(Probes, FVector(Rules.FloorStride, Rules.FloorStride, Range * Grade + Rules.FloorTolerance));
        for (int32 j = 0; j < Probes.Num(); ++j) {
            const int32 i = Indices[j];
            auto& Agent = Agents[i];
            auto& Floor = Agent.Floor;
            auto& Pose = Poses[i].GetMutableTransform();
            const auto& Probe = Probes[j];
            FVector Contact = Probe.OutLocation.Location;
            if (!Probe.bResult || FVector::DistSquaredXY(Contact, Probe.Point) > FMath::Square(Radii[i].Radius)
                || FMath::Abs(Contact.Z - Floor.NavigationZ) > Rules.FloorTolerance + Grade * FVector::Dist2D(Probe.Point, Floor.Contact)) {
                Pose.SetLocation(Floor.Contact);
                Velocities[i].Value = Desired[i].DesiredVelocity = FVector::ZeroVector;
                Agent.bReplan = true;
                Floor.bMoving = false;
                Floor.bSampled = true;
                if (bNear && !Floor.bPrecise) Queue(Chunk.GetEntity(i), Floor);
                continue;
            }
            // Recast chooses the route and layer. Carry the last physical plane across tile height errors while a trace is queued.
            Floor.NavigationZ = Contact.Z;
            Floor.bSampled = true;
            const bool bTrack = bNear && Floor.bPrecise;
            const double Expected = bTrack ? Floor.HeightAt(Contact) : Contact.Z;
            Contact.Z = SurfaceHeight(Floor, Contact, Expected, Rules.FloorTolerance);
            if (!bTrack) {
                Floor.Contact = Contact;
                Floor.Normal = FVector3f::UpVector;
                Floor.bPrecise = false;
            }
            if (bNear) Queue(Chunk.GetEntity(i), Floor);
            Pose.SetLocation(Contact);
        }
    });
    const double WalkableZ = FMath::Cos(Slope);
    const double AcquireDepth = FMath::Max<double>(Rules.FloorTolerance, Data->GetConfig().AgentHeight);
    for (int32 Remaining = Rules.FloorChecksPerFrame; !Pending.IsEmpty() && Remaining > 0; --Remaining) {
        const auto Entity = Pending.PopFrontValue();
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || !Agent->Floor.bPending) continue;
        auto& Floor = Agent->Floor;
        Floor.bPending = false;
        if (Manager.DoesEntityHaveElement<FMythicCognitiveTag>(Entity) || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
        auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
        auto Point = Pose.GetLocation();
        FHitResult Hit;
        const double Depth = Floor.bPrecise ? Rules.FloorTolerance : AcquireDepth;
        if (!TraceFloor(World, Point, Rules.FloorTolerance, Depth, WalkableZ, Hit)) {
            if (Floor.bPrecise) {
                Pose.SetLocation(Floor.Contact);
                Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value = FVector::ZeroVector;
                Manager.GetFragmentDataChecked<FMassDesiredMovementFragment>(Entity).DesiredVelocity = FVector::ZeroVector;
                Floor.bMoving = false;
                Agent->bReplan = true;
            }
            continue;
        }
        Point.Z = Hit.ImpactPoint.Z;
        Floor.Contact = Point;
        Floor.Normal = FVector3f(Hit.ImpactNormal);
        Floor.Terrain = SupportingLandscape(Hit);
        Floor.bPrecise = true;
        Pose.SetLocation(Point);
    }
}
