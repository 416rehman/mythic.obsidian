#include "Mass/Processors/MythicNpcPathProcessor.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/Party/PartySubsystem.h"
#include "Async/ParallelFor.h"
#include "Avoidance/MassAvoidanceFragments.h"
#include "Landscape.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicNpcBlocks.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "Misc/ScopeExit.h"
#include "NavCorridor.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "Steering/MassSteeringFragments.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Switches/MythicDoorArea.h"
#include <atomic>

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

void NextSegment(FMassNavMeshCachedPathFragment& Route, FMassNavMeshShortPathFragment& Segment, FMassNavigationEdgesFragment& Walls,
    float Radius) {
    const uint8 Leading = Route.NavPathNextStartIndex ? Route.NumLeadingPoints : 0;
    Segment.RequestShortPath(Route.Corridor, Route.NavPathNextStartIndex, Leading, Radius);
    if (Segment.bPartialResult) {
        Route.NavPathNextStartIndex += Segment.NumPoints - Segment.NumPointsBeyondUpdate - Route.NumLeadingPoints;
    }
    // Unreal's own step measures these for the whole crowd every frame, although they only change here.
    auto& Edges = Walls.AvoidanceEdges;
    Edges.Reset();
    // The corridor is already narrowed by the width of the body.
    Walls.bExtrudedEdges = true;
    const auto AddWall = [&Edges](const FVector& Start, const FVector& End) {
        if (Edges.Num() < FMassNavigationEdgesFragment::MaxEdgesCount && !Start.Equals(End)) Edges.Emplace(Start, End);
    };
    for (int32 i = 0; i + 1 < Segment.NumPoints; ++i) {
        const auto& From = Segment.Points[i];
        const auto& To = Segment.Points[i + 1];
        // Avoidance expects the walkable side on the left of a wall.
        AddWall(To.Left, From.Left);
        AddWall(From.Right, To.Right);
    }
}

/** Moves the point that the NPC walks towards along the segment, and measures how far the body has come. */
void FollowSegment(FMassNavMeshShortPathFragment& Segment, FMassMoveTargetFragment& Target, const FVector& Body, float Step) {
    if (Target.GetCurrentAction() != EMassMovementAction::Move || Segment.IsDone() || Segment.NumPoints < 2) return;
    if (!Target.bSteeringFallingBehind) Segment.MoveTargetProgressDistance += Target.DesiredSpeed.Get() * Step;
    const auto& Points = Segment.Points;
    // The last points of a partial segment only lead into the next one.
    const int32 End = Segment.NumPoints - (Segment.bPartialResult ? Segment.NumPointsBeyondUpdate : 1);
    const float Length = Points[End].Distance.Get();

    int32 Nearest = 0;
    double Closest = TNumericLimits<double>::Max();
    for (int32 i = 0; i < End; ++i) {
        const double Distance = FMath::PointDistToSegmentSquared(Body, Points[i].Position, Points[i + 1].Position);
        if (Distance >= Closest) continue;
        Closest = Distance;
        Nearest = i;
    }
    const auto FindAdvance = [&Points, &Body](int32 From) {
        return static_cast<float>(FVector::DotProduct(Body - Points[From].Position,
            (Points[From + 1].Position - Points[From].Position).GetSafeNormal()));
    };
    Target.EntityDistanceToGoal = FMath::Max(0.f, Length - Points[Nearest].Distance.Get() - FMath::Max(0.f, FindAdvance(Nearest)));

    const float Progress = FMath::Clamp(Segment.MoveTargetProgressDistance, 0.f, Length);
    int32 From = 0;
    while (From + 1 < End && Progress > Points[From + 1].Distance.Get()) ++From;
    const auto& Behind = Points[From];
    const auto& Ahead = Points[From + 1];
    const float Gap = Ahead.Distance.Get() - Behind.Distance.Get();
    const float Share = Gap > 0.f ? FMath::Clamp((Progress - Behind.Distance.Get()) / Gap, 0.f, 1.f) : 1.f;
    Target.Center = FMath::Lerp(Behind.Position, Ahead.Position, Share);
    Target.Forward = FMath::Lerp(Behind.Tangent.GetVector(), Ahead.Tangent.GetVector(), Share).GetSafeNormal();
    Target.DistanceToGoal = Length - Progress;

    const float LastTurn = Points[End - 1].Distance.Get();
    // The body has to arrive itself, or cross the finish line beside it.
    Segment.bDone = Segment.bPartialResult ? Segment.MoveTargetProgressDistance > Length
        : FVector::DistSquared(Body, Points[End].Position) < FMath::Square(Segment.EndReachedDistance)
            || (Progress > LastTurn && FindAdvance(End - 1) > Length - LastTurn - Segment.EndReachedDistance);
}
}

UMythicNpcPathProcessor::UMythicNpcPathProcessor() : Records(*this), Agents(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    // The first admission runs before any NPC has a movement archetype.
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UMythicTravelerRouteProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
}

void UMythicNpcPathProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Records.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Records.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Records.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Records.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Records.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    Records.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);

    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicSocialFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicSaddleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicDomesticFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicPlacementFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassNavMeshCachedPathFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassNavigationEdgesFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSimulationVariableTickFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
    Agents.SetParallelCommandBufferEnabled(false);
}

void UMythicNpcPathProcessor::Gather(FMassExecutionContext& Context, const UMythicTerritoryGrid& Grid,
                                     const FMythicMassViewers& Viewers, double PreparationDistance) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcAgentCensus);
    Candidates.Reset();
    NextCandidate = 0;
    const double SearchRadius = PreparationDistance + Grid.GetCellSize();
    Records.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        for (int32 Index = 0; Index < Identities.Num(); ++Index) {
            if (Viewers.WithinRange(Grid.CellToWorld(Identities[Index].Cell), SearchRadius)) {
                Candidates.Add(Chunk.GetEntity(Index));
            }
        }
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
    struct FArrival {
        FMassEntityHandle Entity;
        FVector Point;
        const FMythicIdentityFragment* Record;
        FHitResult Floor;
        bool bAtAnchor;
        bool bFits = false;
    };
    TArray<MythicNpcSpawner::FAgentSite> Sites;
    TArray<FArrival, TInlineAllocator<16>> Arrivals;
    int32 Remaining = Settings.Agents.ProjectionsPerFrame;
    while (Remaining-- > 0 && NextCandidate < Candidates.Num()) {
        const auto Entity = Candidates[NextCandidate++];
        if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity)
            || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity) || !Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(Entity)) continue;
        auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        bool bAtAnchor;
        const FVector Point = Record.NextAdmissionPoint(Grid, Placement.SpawnScatterRadius, bAtAnchor);
        if (!Viewers.WithinRange(Point, Settings.MaxPreparationDistance)) continue;
        if (bAtAnchor && Manager.DoesEntityHaveElement<FMythicPlacementFragment>(Entity)) {
            Sites.Add({Entity, Point});
            continue;
        }
        Arrivals.Add({Entity, Point, &Record, {}, bAtAnchor});
    }
    // The other threads read the shelters that this publishes.
    UMythicInfluenceSubsystem::Read(*Manager.GetWorld());
    // Room and cover take many traces, and nobody appears before all of them are done.
    ParallelFor(TEXT("MythicNpcAdmission"), Arrivals.Num(), 1, [&](int32 Index) {
        auto& Arrival = Arrivals[Index];
        Arrival.bFits = FindSupport(*Data, Arrival.Point, Placement.NavProjectionExtent, Settings.Agents.FloorTolerance, WalkableZ, Arrival.Floor)
            && (Arrival.bAtAnchor || MythicNpcSpawner::CanIntroduce(Manager, Population, Arrival.Entity, *Arrival.Record, Arrival.Floor.ImpactPoint));
    });
    for (const auto& Arrival : Arrivals) {
        const auto& Floor = Arrival.Floor;
        if (Arrival.bFits) Sites.Add({Arrival.Entity, Floor.ImpactPoint, FVector3f(Floor.ImpactNormal), SupportingLandscape(Floor)});
    }
    if (!Sites.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredChangeCompositionCommand>([Sites = MoveTemp(Sites)](FMassEntityManager& Entities) {
            auto* Living = Entities.GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
            if (Living && Living->IsSystemActive()) MythicNpcSpawner::ActivateAgents(Entities, *Living, Sites);
        });
    }
}

void UMythicNpcPathProcessor::StartRoutes(FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living, UNavigationSystemV1& Nav,
    const FMythicMassViewers& Viewers,
    double Now, double KeepRadius, TArray<FMassEntityHandle>& Release) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRouteStarts);
    const auto& Settings = UMythicPopulationSettings::Get().Agents;
    const FVector& Reach = UMythicIdentitySettings::Get().NavProjectionExtent;
    const FVector Step(Reach.X, Reach.Y, Settings.FloorTolerance);
    Starts.Reset();
    const int32 Room = FMath::Min(Settings.PathsPerFrame, Settings.PathsInFlight - InFlight);
    while (!Waiting.IsEmpty() && Starts.Num() < Room) {
        const auto Entity = Waiting.PopFrontValue();
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || !Agent->bQueued) continue;
        Agent->bQueued = false;
        if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
        const auto& Key = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
        if (!Agent->WantsRoute(Key)) continue;
        auto Point = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
        if (Agent->Floor.bSampled) Point.Z = Agent->Floor.NavigationZ;
        if (!Viewers.WithinRange(Point, KeepRadius)) continue;
        Agent->bRefresh = false;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        if (!Agent->bEngaged && !Agent->bEscaping && !Agent->bTravel) {
            Agent->Destination = Agent->Anchor + MythicPlacement::ScatterOffset(HashCombineFast(Key.Seed, Agent->Walk++), Agent->RoamRadius);
        }
        const FVector& Goal = Agent->bEngaged || Agent->bEscaping ? Agent->CombatGoal : Agent->Destination;
        if (!Viewers.WithinRange(Goal, KeepRadius)) {
            if (!Agent->bEngaged && !Agent->bEscaping && Agent->bTravel) Release.Add(Entity);
            continue;
        }
        const FNavAgentProperties Body(Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius,
            Manager.GetFragmentDataChecked<FAgentHeightFragment>(Entity).Height);
        Starts.Add({Entity, Body, Nav.GetNavDataForProps(Body, Point), Point, Goal});
    }
    ParallelFor(TEXT("MythicNpcStart"), Starts.Num(), 1, [this, &Nav, &Step, &Reach](int32 Index) {
        auto& Start = Starts[Index];
        Start.bOnFloor = Nav.ProjectPointToNavigation(Start.Point, Start.Floor, Step);
        Start.bHasEnd = Start.bOnFloor && Start.Data && Nav.ProjectPointToNavigation(Start.Goal, Start.End, Reach, Start.Data);
    });
    for (const auto& Start : Starts) {
        if (!Start.bOnFloor) {
            Release.Add(Start.Entity);
            continue;
        }
        auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Start.Entity);
        const auto* Kind = Living.FindKind(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Start.Entity).GetKindTag());
        TSubclassOf<UNavigationQueryFilter> Filter;
        if (!Kind || !Kind->HasHands()) Filter = UMythicNoDoorsFilter::StaticClass();
        else if (Agent.LockedOutUntil > Now) Filter = UMythicNoLocksFilter::StaticClass();
        RequestPath(Nav, Start, Agent, Filter);
    }
}

void UMythicNpcPathProcessor::RequestPath(UNavigationSystemV1& Nav, const FStart& Start, FMythicNpcAgentFragment& Agent,
    TSubclassOf<UNavigationQueryFilter> Filter) {
    if (!Start.Data) return;
    if (!Start.bHasEnd) {
        Agent.bNoRoute = true;
        return;
    }
    if (FVector::DistSquaredXY(Start.Floor.Location, Start.End.Location) <= FMath::Square(Start.Body.AgentRadius)) return;
    FPathFindingQuery Query(this, *Start.Data, Start.Floor.Location, Start.End.Location,
        UNavigationQueryFilter::GetQueryFilter(*Start.Data, this, Filter));
    Query.SetAllowPartialPaths(false);
    Agent.Request = Nav.FindPathAsync(Start.Body, Query, FNavPathQueryDelegate::CreateUObject(this, &ThisClass::ReceivePath, Start.Entity));
    if (Agent.Request != INVALID_NAVQUERYID) ++InFlight;
}

namespace {
/** Where a path first enters a closed door. Paths have a point wherever the kind of ground changes. */
const FNavPathPoint* FindDoor(const ARecastNavMesh& Mesh, TConstArrayView<FNavPathPoint> Path) {
    const int32 Closed = Mesh.GetAreaID(UMythicDoorArea::StaticClass());
    const int32 Locked = Mesh.GetAreaID(UMythicLockedDoorArea::StaticClass());
    return Path.FindByPredicate([Closed, Locked](const FNavPathPoint& Point) {
        const int32 Area = FNavMeshNodeFlags(Point.Flags).Area;
        return Area == Closed || Area == Locked;
    });
}
}

void UMythicNpcPathProcessor::ReceivePath(uint32 Request, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path, FMassEntityHandle Entity) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPathReplies);
    --InFlight;
    auto& Reply = Replies.Add_GetRef({Entity, Request, Result == ENavigationQueryResult::Success ? MoveTemp(Path) : nullptr});
    if (!Reply.Path || !Reply.Path->IsValid() || Reply.Path->IsPartial()) return;
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    const auto Row = Mass ? FMassEntityView::TryMakeView(Mass->GetEntityManager(), Entity) : FMassEntityView();
    const auto* Agent = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    if (!Agent || Request != Agent->Request) return;
    const auto* Mesh = Cast<ARecastNavMesh>(Reply.Path->GetNavigationDataUsed());
    if (const auto* Door = Mesh ? FindDoor(*Mesh, Reply.Path->GetPathPoints()) : nullptr) Reply.Door = Door->Location;
    Reply.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
    if (Reply.Path->GetPathPoints().Num() < 2) return;
    Reply.Corridor = MakeShared<FNavCorridor>();
    // Unreal has changed the navigation mesh for this frame, so it stays as it is until the route step waits for this.
    Reply.Prepared = UE::Tasks::Launch(TEXT("MythicNpcCorridor"),
        [Path = Reply.Path, Corridor = Reply.Corridor, Width = Row.GetFragmentData<FMassMoveTargetFragment>().SlackRadius * 2.f] {
            FNavCorridorParams Params;
            Params.SetFromWidth(Width);
            Corridor->BuildFromPath(*Path, Path->GetFilter(), Params);
        });
}

void UMythicNpcPathProcessor::ApplyPaths(FMassEntityManager& Manager, const FMythicNpcAgentSettings& Settings, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcApplyPaths);
    for (auto& Reply : Replies) {
        if (Reply.Prepared.IsValid()) Reply.Prepared.Wait();
        const auto Entity = Reply.Entity;
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || Reply.Request != Agent->Request) continue;
        Agent->Request = INVALID_NAVQUERYID;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        if (Agent->bReplan || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
        Agent->bNoRoute = !Reply.Path || !Reply.Path->IsValid() || Reply.Path->IsPartial();
        if (Agent->bNoRoute) continue;
        Agent->bDoorAhead = Reply.Door.IsSet();
        if (Reply.Door) Agent->Door = *Reply.Door;
        if (!Reply.Corridor || !Reply.Corridor->IsValid()) continue;
        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        auto& Route = Manager.GetFragmentDataChecked<FMassNavMeshCachedPathFragment>(Entity);
        auto& Segment = Manager.GetFragmentDataChecked<FMassNavMeshShortPathFragment>(Entity);
        Route.NavPath = MoveTemp(Reply.Path);
        Route.Corridor = MoveTemp(Reply.Corridor);
        Route.PathSource = EMassNavigationPathSource::NavMesh;
        Route.NavPathNextStartIndex = 0;
        NextSegment(Route, Segment, Manager.GetFragmentDataChecked<FMassNavigationEdgesFragment>(Entity), Target.SlackRadius);
        Agent->bRunning = Agent->bEngaged || Agent->bEscaping || Agent->bUrgent || Agent->bHurries || (Agent->bTravel && (Agent->bInParty || Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity)));
        Agent->BlockedTime = 0.f;
        Agent->ProgressAt = 0.f;
        Agent->RetryAt = Now;
        Target.DesiredSpeed.Set(Agent->RouteSpeed());
        Target.IntentAtGoal = EMassMovementAction::Stand;
        Target.bSteeringFallingBehind = false;
        if (Target.GetCurrentAction() != EMassMovementAction::Move) Target.CreateNewAction(EMassMovementAction::Move, *Manager.GetWorld());
        // It walks from this update on.
        FollowSegment(Segment, Target, Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation(), 0.f);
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
        Gather(Context, *Grid, Viewers, Population.MaxPreparationDistance);
    }
    if (Nav && Viewers.NumPlayers() && NextCandidate < Candidates.Num()) Admit(Manager, Context, *Nav, *Grid, Viewers, *Living);
    auto *Parties = World.GetSubsystem<UMythicPartySubsystem>();
    if (Parties) Parties->UpdateRoutes(Manager);

    auto* Registry = Living->GetPersistentNPCRegistry();
    const double KeepRadius = Population.MaxPreparationDistance + Population.BodyRetentionMarginCells * Grid->GetCellSize();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    TArray<FMassEntityHandle> Release;
    Notices.SetNumUninitialized(Agents.GetNumMatchingEntities(), EAllowShrinking::No);
    std::atomic<int32> NumNotices = 0;
    const bool bActive = Nav && Viewers.NumPlayers();
    FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcRoutes"), Agents, Context, [&](FMassExecutionContext& Chunk) {
        const bool bDead = Chunk.DoesArchetypeHaveTag<FMythicDeadTag>();
        if (!bActive || bDead) {
            for (const auto Entity : Chunk.GetEntities()) {
                if (!bActive || !Views || !Views->Lingers(Entity)) Notices[NumNotices++] = {Entity, true};
            }
            return;
        }
        const bool bRidden = Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>();
        // Unreal puts the body right on the route at this distance, so it cannot fall behind.
        const bool bOffLOD = Chunk.DoesArchetypeHaveTag<FMassOffLODTag>();
        if (!bRidden && !FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame(Chunk)) return;
        const auto Saddles = Chunk.GetFragmentView<FMythicSaddleFragment>();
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
        auto Walls = Chunk.GetMutableFragmentView<FMassNavigationEdgesFragment>();
        const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
        const auto Schedules = Chunk.GetFragmentView<FMythicScheduleFragment>();
        const auto Minds = Chunk.GetFragmentView<FMythicSocialFragment>();
        const auto Posts = Chunk.GetFragmentView<FMythicPlacementFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Agent = Movement[i];
            if (Agent.IsAirborne() && !bRidden) continue;
            FNotice Notice{Chunk.GetEntity(i)};
            auto& Record = Records[i];
            auto& Key = Animation[i];
            auto& Target = Targets[i];
            auto& Route = Routes[i];
            auto& Segment = Segments[i];
            auto& Transform = Transforms[i].GetMutableTransform();
            ON_SCOPE_EXIT {
                if (bOffLOD) Target.bSteeringFallingBehind = false;
                FollowSegment(Segment, Target, Transform.GetLocation(), Ticks[i].DeltaTime);
                if (Notice.IsSet()) Notices[NumNotices++] = Notice;
            };
            Notice.bChangesPace = Agent.SpeedValidUntil <= Now;
            if (bRidden) {
                if (const auto* Seat = Saddles[i].Seat.Get()) {
                    Transform = Seat->GroundPose();
                    Velocities[i].Value = Seat->GetVelocity();
                    Target.Center = Transform.GetLocation();
                }
            }
            const FVector Point = Transform.GetLocation();
            if (!bRidden && !Viewers.WithinRange(Point, KeepRadius)) {
                Notice.bLeaves = true;
                continue;
            }
            if (!Schedules.IsEmpty()) {
                const auto &Schedule = Schedules[i];
                auto Activity = Schedule.Phase;
                if (!Minds.IsEmpty() && !Agent.bInParty && !Agent.bTravel && !Agent.bEngaged && !Agent.bEscaping
                    && Schedule.Phase != EMythicSchedulePhase::Travel) {
                    const auto &Intention = Minds[i].Intention;
                    if (Intention.IsActive(Now)) {
                        if (Intention.Type == EMythicDesireType::Rest) Activity = EMythicSchedulePhase::Rest;
                        else if (Intention.Type == EMythicDesireType::Socialize) Activity = EMythicSchedulePhase::Social;
                        else if (Intention.Type == EMythicDesireType::Patrol) Activity = EMythicSchedulePhase::Work;
                    }
                }
                if (Key.Activity != Activity) {
                    Key.Activity = Activity;
                    Key.StartedAt = Now;
                    Agent.bReplan = true;
                }
            }
            const auto Cell = Grid->WorldToCell(Point);
            if (Cell != Record.Cell) {
                Record.Cell = Cell;
                Significance[i].bDirty = true;
                Notice.bCrossedCell = true;
            }

            if (bRidden) continue;
            const bool bInvalid = Route.NavPath && !Route.NavPath->IsValid();
            // One step ahead of the body, so a fast runner does not pass through between two updates.
            const double DoorReach = 2. * Radii[i].Radius + Agent.RouteSpeed() * Chunk.GetDeltaTimeSeconds();
            if (Agent.bDoorAhead && Route.NavPath && !bInvalid && FVector::DistSquaredXY(Point, Agent.Door) <= FMath::Square(DoorReach)) {
                Agent.bDoorAhead = false;
                Target.CreateNewAction(EMassMovementAction::Stand, World);
                Target.Center = Point;
                Target.DistanceToGoal = 0.f;
                Route = {};
                Segment.Reset();
                Agent.Request = INVALID_NAVQUERYID;
                Agent.RetryAt = Now + Settings.RetrySeconds;
                Notice.bMeetsDoor = true;
                continue;
            }
            if (Agent.IsAwayFromPost(Point, Radii[i].Radius)) Agent.TravelTo(Agent.Anchor);
            if (Agent.bReplan || bInvalid || Segment.bDone) {
                if (Segment.bDone && Segment.bPartialResult && !Agent.bReplan && !bInvalid) {
                    NextSegment(Route, Segment, Walls[i], Radii[i].Radius);
                    Agent.ProgressAt = Agent.BlockedTime = 0.f;
                    continue;
                }
                if (Target.GetCurrentAction() == EMassMovementAction::Move) {
                    Target.CreateNewAction(EMassMovementAction::Stand, World);
                    Target.Center = Point;
                    Target.DistanceToGoal = 0.f;
                    if (Segment.bDone && !Agent.bEngaged && !Agent.bEscaping && Agent.bTravel && !Agent.bReplan) {
                        Agent.bTravel = false;
                        const bool bAtPost = Agent.Destination == Agent.Anchor;
                        if (!bAtPost) Agent.Anchor = Point;
                        else if (!Posts.IsEmpty()) Target.Forward = FRotator(0., Posts[i].Facing, 0.).Vector();
                        if (!Agent.bErrand && !Homes.IsEmpty() && !Homes[i].Site.IsValid()) Homes[i].Center = Point;
                    }
                    Route = {};
                    Segment.Reset();
                    Agent.RetryAt = Agent.bEngaged || Agent.bEscaping ? Now : Now + Settings.RestSeconds;
                }
                if (Agent.bReplan) {
                    Agent.bReplan = Agent.bRefresh = false;
                    Agent.Request = INVALID_NAVQUERYID;
                    Agent.RetryAt = Now;
                }
            }
            if (Route.NavPath) Target.DesiredSpeed.Set(Agent.RouteSpeed());
            if (Agent.bQueued || Agent.Request || (Route.NavPath && !Agent.bRefresh) || Now < Agent.RetryAt || Agent.IsWatching(Now)) continue;
            if (!Agent.WantsRoute(Key)) continue;
            Notice.bWantsRoute = true;
            Agent.bQueued = true;
        }
    });
    auto Noticed = MakeArrayView(Notices.GetData(), NumNotices);
    // The threads finish in any order, and who asks first should not depend on that.
    Noticed.Sort([](const FNotice& A, const FNotice& B) { return A.Entity.AsNumber() < B.Entity.AsNumber(); });
    for (const auto& Notice : Noticed) {
        if (Notice.bLeaves) {
            Release.Add(Notice.Entity);
            continue;
        }
        const FMassEntityView Row(Manager, Notice.Entity);
        const auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        const auto& Record = Row.GetFragmentData<FMythicIdentityFragment>();
        if (Notice.bChangesPace) {
            Living->RefreshAgentMovement(Notice.Entity, Row.GetFragmentData<FMythicConditionFragment>(), Now);
            if (Row.GetFragmentData<FMassNavMeshCachedPathFragment>().NavPath) {
                Row.GetFragmentData<FMassMoveTargetFragment>().DesiredSpeed.Set(Agent.RouteSpeed());
            }
        }
        if (Notice.bCrossedCell) {
            Census->NotifyEntityMoved(Notice.Entity, Record.Cell);
            if (Registry) Registry->UpdateResidentCell(Record.GetEntityId(), Record.Cell);
        }
        if (Notice.bMeetsDoor && Brain) Brain->MeetDoor(Record.GetEntityId(), Agent.Door);
        if (Notice.bWantsRoute) Waiting.Add(Notice.Entity);
    }
    if (bActive) StartRoutes(Manager, *Living, *Nav, Viewers, Now, KeepRadius, Release);
    else Waiting.Reset();
    // An NPC that asked for a route keeps waiting for it above, so its reply can come last.
    ApplyPaths(Manager, Settings, Now);
    if (!Release.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredSetCommand>([Release = MoveTemp(Release)](FMassEntityManager& Entities) {
            MythicNpcSpawner::ReleaseAgents(Entities, Release);
        });
    }
}

bool FMythicNpcJumpArc::Launch(const FVector& From, const MythicNpcSpawner::FAgentSite& To,
    double Now, double Height, double GravityZ) {
    const double Rise = To.Position.Z - From.Z;
    if (!(To.FloorNormal.Z > 0.f && Height > 0. && GravityZ < 0. && FMath::Abs(Rise) <= Height)) return false;
    Landing = To;
    Path.Start = From;
    Path.End = To.Position;
    Path.Takeoff = Now;
    Path.Duration = FMath::Sqrt(-2. * Height / GravityZ) + FMath::Sqrt(-2. * (Height - Rise) / GravityZ);
    Path.Lift = -0.5 * GravityZ * Path.Duration * Path.Duration;
    return true;
}

namespace {
bool PlanJump(FMythicNpcJumpArc& Flight, FMassEntityHandle Entity, const ANavigationData& Data, const FMythicNpcAgentFragment& Agent,
              const FMythicCombatCapsuleFragment& Shape, const FMassMoveTargetFragment& Target,
              const FVector& Start, double Now, double WalkableZ, double Tolerance) {
    if (!Agent.Floor.bPrecise || Agent.TopSpeed() <= 0.f) return false;
    const auto& World = *Data.GetWorld();
    const double Gravity = World.GetGravityZ();
    const double Height = Agent.JumpHeight;
    if (!(Gravity < 0. && Height > 0.)) return false;

    // Keep a foot in contact with a sloping floor without mistaking the supporting plane for an obstacle.
    const double Lift = Shape.Radius * (1. / FMath::Max(WalkableZ, UE_DOUBLE_SMALL_NUMBER) - 1.);
    const auto Center = FVector::UpVector * (Shape.HalfHeight + Lift + UE_KINDA_SMALL_NUMBER);
    const auto Capsule = FCollisionShape::MakeCapsule(Shape.Radius, Shape.HalfHeight);
    const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicNpcJump), false);
    auto Blocked = [&](const FVector& A, const FVector& B) {
        return World.SweepTestByObjectType(A + Center, B + Center, FQuat::Identity, Solid, Capsule, Params);
    };
    if (Agent.Jump == EMythicNpcJump::Requested) {
        FVector Feet = Start;
        Feet.Z = SurfaceHeight(Agent.Floor, Start, Agent.Floor.HeightAt(Start), Tolerance);
        return !Blocked(Feet, Feet + FVector::UpVector * Height)
            && Flight.Launch(Feet, {Entity, Feet, Agent.Floor.Normal, Agent.Floor.Terrain}, Now, Height, Gravity);
    }

    // A stalled agent only jumps a solid obstruction along its current corridor. Other agents yield through avoidance.
    const double Range = 2. * FMath::Sqrt(-2. * Height / Gravity) * Agent.RouteSpeed();
    const double Advance = FMath::Min<double>(Range, Target.DistanceToGoal);
    if (Advance <= 2. * Shape.Radius) return false;
    const FVector Aim = Start + Target.Forward.GetSafeNormal2D() * Advance;
    FHitResult Hit;
    if (!FindSupport(Data, Aim, FVector(Shape.Radius, Shape.Radius, Height + Tolerance), Tolerance, WalkableZ, Hit)
        || FVector::DistSquaredXY(Aim, Hit.ImpactPoint) > FMath::Square(Shape.Radius)
        || !Blocked(Start, Hit.ImpactPoint)
        || !Flight.Launch(Start, {Entity, Hit.ImpactPoint, FVector3f(Hit.ImpactNormal), SupportingLandscape(Hit)},
            Now, Height, Gravity)) return false;

    // Bound the chord error by a fraction of the capsule radius. Only a stalled agent pays for these sweeps.
    const int32 Segments = FMath::Max(2, FMath::CeilToInt(FMath::Sqrt(Flight.Path.Lift / Shape.Radius)));
    FVector Last = Start;
    for (int32 Segment = 1; Segment <= Segments; ++Segment) {
        const auto Point = Flight.Path.Sample(Flight.Path.Takeoff + Flight.Path.Duration * Segment / Segments);
        if (Blocked(Last, Point)) return false;
        Last = Point;
    }
    return true;
}
}

UMythicNpcGroundProcessor::UMythicNpcGroundProcessor() : Moving(*this), Motion(*this), Mounts(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteBefore.Add(UMassNavigationObstacleGridProcessor::StaticClass()->GetFName());
}

void UMythicNpcGroundProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    MythicNpcSpawner::ConfigureMovement(Moving);
    Moving.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassSteeringFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddConstSharedRequirement<FMassSmoothOrientationParameters>();
    UMythicNpcReplicationSubsystem::ConfigureMotion(Motion);
    Mounts.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::All);
    Mounts.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Mounts.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Mounts.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcGroundProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassGround);
    UWorld& World = *Manager.GetWorld();
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    // Everybody is where they will be seen now. A mount follows its rider before both are shown.
    ON_SCOPE_EXIT {
        if (!Living || !Living->IsSystemActive()) return;
        Living->GetDomesticPopulation()->FollowRiders(Manager);
        if (Views) Views->Update(Motion, Context);
    };
    const double Now = UMythicClockSubsystem::Now(World);
    const auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
    const auto* Data = Nav ? Nav->GetDefaultNavDataInstance() : nullptr;
    const auto& Rules = UMythicPopulationSettings::Get().Agents;
    const double Slope = Data ? MaxSlope(*Data) : 0.;
    const double WalkableZ = FMath::Cos(Slope);
    const double Grade = FMath::Tan(Slope);
    Asking.SetNumUninitialized(Moving.GetNumMatchingEntities(), EAllowShrinking::No);
    std::atomic<int32> NumAsking = 0;
    const auto FindFloor = [&](FMassExecutionContext& Chunk) {
        auto Agents = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        auto Poses = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Velocities = Chunk.GetMutableFragmentView<FMassVelocityFragment>();
        auto Desired = Chunk.GetMutableFragmentView<FMassDesiredMovementFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const bool bNear = Chunk.DoesArchetypeHaveTag<FMassHighLODTag>() || Chunk.DoesArchetypeHaveTag<FMassMediumLODTag>();
        TArray<FNavigationProjectionWork> Probes;
        TArray<int32> Indices;
        const auto AskForCheck = [](FMythicNpcFloor& Floor) {
            if (Floor.Check == EMythicFloorCheck::None) Floor.Check = EMythicFloorCheck::Wanted;
        };
        double Range = Rules.FloorStride;
        for (int32 i = 0; i < Agents.Num(); ++i) {
            auto& Agent = Agents[i];
            if (Agent.IsAirborne()) continue;
            auto& Pose = Poses[i].GetMutableTransform();
            auto& Floor = Agent.Floor;
            const bool bMoving = !Velocities[i].Value.IsNearlyZero();
            const bool bStopped = Floor.bMoving && !bMoving;
            Floor.bMoving = bMoving;
            auto Point = Pose.GetLocation();
            const double Travel = FVector::DistSquaredXY(Point, Floor.Contact);
            if (Floor.bSampled && !bStopped && Travel < FMath::Square(Rules.FloorStride)) {
                if (bNear && !Floor.bPrecise) AskForCheck(Floor);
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
        if (!Probes.IsEmpty()) Data->BatchProjectPoints(Probes, FVector(Rules.FloorStride, Rules.FloorStride, Range * Grade + Rules.FloorTolerance));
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
                if (bNear && !Floor.bPrecise) AskForCheck(Floor);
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
            if (bNear) AskForCheck(Floor);
            Pose.SetLocation(Contact);
        }
        for (int32 i = 0; i < Agents.Num(); ++i) {
            auto& Agent = Agents[i];
            if (Agent.WantsJump() && !bNear) Agent.Jump = EMythicNpcJump::Grounded;
            if (Agent.WantsJump() || Agent.Floor.Check == EMythicFloorCheck::Wanted) Asking[NumAsking++] = Chunk.GetEntity(i);
        }
    };
    FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcWalk"), Moving, Context, [&](FMassExecutionContext& Chunk) {
        MythicNpcSpawner::MoveAgents(Chunk, Now);
        if (Data) FindFloor(Chunk);
    });
    for (int32 i = Flights.Num() - 1; i >= 0; --i) {
        const auto& Flight = Flights[i];
        const auto Entity = Flight.Landing.Entity;
        auto* Agent = Manager.IsEntityActive(Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity) : nullptr;
        if (Agent && Agent->IsAirborne()) {
            if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity) || Manager.DoesEntityHaveElement<FMythicRiddenTag>(Entity)) {
                Agent->Jump = EMythicNpcJump::Grounded;
            } else {
                auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
                Pose.SetLocation(Flight.Path.Sample(Now));
                if (Now >= Flight.Path.Takeoff && Now < Flight.Path.Takeoff + Flight.Path.Duration) continue;
                Agent->Jump = EMythicNpcJump::Grounded;
                // The navigation surface can sit above the physical landing on a slope.
                Flight.Landing.SetFloor(Agent->Floor);
                Agent->bReplan = true;
                MythicMassRowEvents::RecordForEntity(World, Entity, EMythicMassRowEventKind::Landing);
            }
        }
        Flights.RemoveAtSwap(i, 1, EAllowShrinking::No);
    }
    if (!Data) return;
    auto Asked = MakeArrayView(Asking.GetData(), NumAsking);
    // The threads finish in any order, and whose turn comes first should not depend on that.
    Asked.Sort([](FMassEntityHandle A, FMassEntityHandle B) { return A.AsNumber() < B.AsNumber(); });
    for (const auto Entity : Asked) {
        const FMassEntityView Row(Manager, Entity);
        auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        if (Agent.WantsJump()) {
            const auto& Pose = Row.GetFragmentData<FTransformFragment>().GetTransform();
            FMythicNpcJumpArc Flight;
            const bool bJumps = PlanJump(Flight, Entity, *Data, Agent, Row.GetFragmentData<FMythicCombatCapsuleFragment>(),
                Row.GetFragmentData<FMassMoveTargetFragment>(), Pose.GetLocation(), Now, WalkableZ, Rules.FloorTolerance);
            Agent.Jump = bJumps ? EMythicNpcJump::Airborne : EMythicNpcJump::Grounded;
            if (bJumps) {
                Flights.Add(Flight);
                if (Views) Views->BeginFlight(Entity, Flight.Path, Pose);
                Row.GetFragmentData<FMassVelocityFragment>().Value = Row.GetFragmentData<FMassDesiredMovementFragment>().DesiredVelocity
                    = (Flight.Landing.Position - Flight.Path.Start) / Flight.Path.Duration;
            }
        }
        // Each NPC waits in the queue once. Its latest contact counts when its turn comes, even if it has stopped.
        if (Agent.Floor.Check != EMythicFloorCheck::Wanted) continue;
        Pending.Add(Entity);
        Agent.Floor.Check = EMythicFloorCheck::Queued;
    }
    const double AcquireDepth = FMath::Max<double>(Rules.FloorTolerance, Data->GetConfig().AgentHeight);
    FloorChecks.Reset();
    for (int32 Remaining = Rules.FloorChecksPerFrame; !Pending.IsEmpty() && Remaining > 0; --Remaining) {
        const auto Entity = Pending.PopFrontValue();
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || Agent->Floor.Check != EMythicFloorCheck::Queued) continue;
        Agent->Floor.Check = EMythicFloorCheck::None;
        if (Agent->IsAirborne() || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
        FloorChecks.Add({Entity, Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation(),
            Agent->Floor.bPrecise ? Rules.FloorTolerance : AcquireDepth});
    }
    ParallelFor(TEXT("MythicNpcFloor"), FloorChecks.Num(), 1, [&](int32 Index) {
        auto& Check = FloorChecks[Index];
        Check.bFound = TraceFloor(World, Check.Point, Rules.FloorTolerance, Check.Depth, WalkableZ, Check.Hit);
    });
    for (const auto& Check : FloorChecks) {
        const FMassEntityView Row(Manager, Check.Entity);
        auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        auto& Floor = Agent.Floor;
        auto& Pose = Row.GetFragmentData<FTransformFragment>().GetMutableTransform();
        if (!Check.bFound) {
            if (Floor.bPrecise) {
                Pose.SetLocation(Floor.Contact);
                Row.GetFragmentData<FMassVelocityFragment>().Value = FVector::ZeroVector;
                Row.GetFragmentData<FMassDesiredMovementFragment>().DesiredVelocity = FVector::ZeroVector;
                Floor.bMoving = false;
                Agent.bReplan = true;
            }
            continue;
        }
        Floor.Contact = FVector(Check.Point.X, Check.Point.Y, Check.Hit.ImpactPoint.Z);
        Floor.Normal = FVector3f(Check.Hit.ImpactNormal);
        Floor.Terrain = SupportingLandscape(Check.Hit);
        Floor.bPrecise = true;
        Pose.SetLocation(Floor.Contact);
    }
}
