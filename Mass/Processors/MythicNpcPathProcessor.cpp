#include "Mass/Processors/MythicNpcPathProcessor.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/Party/PartySubsystem.h"
#include "Landscape.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicMassRowEvents.h"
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
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Switches/MythicDoorArea.h"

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
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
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
    TArray<MythicNpcSpawner::FAgentSite> Sites;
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
        FHitResult Floor;
        if (FindSupport(*Data, Point, Placement.NavProjectionExtent, Settings.Agents.FloorTolerance, WalkableZ, Floor)) {
            if (!bAtAnchor && !MythicNpcSpawner::CanIntroduce(Manager, Population, Entity, Record, Floor.ImpactPoint)) continue;
            Sites.Add({Entity, Floor.ImpactPoint, FVector3f(Floor.ImpactNormal), SupportingLandscape(Floor)});
        }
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
    auto Extent = UMythicIdentitySettings::Get().NavProjectionExtent;
    Extent.Z = Settings.FloorTolerance;
    int32 Remaining = Settings.PathsPerFrame;
    while (!Waiting.IsEmpty() && Remaining > 0 && InFlight < Settings.PathsInFlight) {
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
        const auto* Kind = Living.FindKind(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetKindTag());
        TSubclassOf<UNavigationQueryFilter> Filter;
        if (!Kind || !Kind->HasHands()) Filter = UMythicNoDoorsFilter::StaticClass();
        else if (Agent->LockedOutUntil > Now) Filter = UMythicNoLocksFilter::StaticClass();
        RequestPath(Nav, FNavAgentProperties(Radius, Height), Entity, *Agent, Floor.Location, Goal, Filter);
    }
}

void UMythicNpcPathProcessor::RequestPath(UNavigationSystemV1& Nav, const FNavAgentProperties& Props, FMassEntityHandle Entity,
    FMythicNpcAgentFragment& Agent, const FVector& Start, const FVector& End, TSubclassOf<UNavigationQueryFilter> Filter) {
    const auto* Data = Nav.GetNavDataForProps(Props, Start);
    if (!Data) return;
    FNavLocation Goal;
    if (!Nav.ProjectPointToNavigation(End, Goal, UMythicIdentitySettings::Get().NavProjectionExtent, Data)) {
        Agent.bNoRoute = true;
        return;
    }
    if (FVector::DistSquaredXY(Start, Goal.Location) <= FMath::Square(Props.AgentRadius)) return;
    FPathFindingQuery Query(this, *Data, Start, Goal.Location, UNavigationQueryFilter::GetQueryFilter(*Data, this, Filter));
    Query.SetAllowPartialPaths(false);
    Agent.Request = Nav.FindPathAsync(Props, Query, FNavPathQueryDelegate::CreateUObject(this, &ThisClass::ReceivePath, Entity));
    if (Agent.Request != INVALID_NAVQUERYID) ++InFlight;
}

void UMythicNpcPathProcessor::ReceivePath(uint32 Request, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path, FMassEntityHandle Entity) {
    --InFlight;
    Replies.Add({Entity, Request, Result == ENavigationQueryResult::Success ? MoveTemp(Path) : nullptr});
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

void UMythicNpcPathProcessor::ApplyPaths(FMassEntityManager& Manager, const FMythicNpcAgentSettings& Settings, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPathReplies);
    for (auto& Reply : Replies) {
        const auto Entity = Reply.Entity;
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || Reply.Request != Agent->Request) continue;
        Agent->Request = INVALID_NAVQUERYID;
        Agent->RetryAt = Now + Settings.RetrySeconds;
        if (Agent->bReplan || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
        Agent->bNoRoute = !Reply.Path || !Reply.Path->IsValid() || Reply.Path->IsPartial();
        if (Agent->bNoRoute) continue;
        const auto* Mesh = Cast<ARecastNavMesh>(Reply.Path->GetNavigationDataUsed());
        const auto* Door = Mesh ? FindDoor(*Mesh, Reply.Path->GetPathPoints()) : nullptr;
        Agent->bDoorAhead = Door != nullptr;
        if (Door) Agent->Door = Door->Location;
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
        Agent->bRunning = Agent->bEngaged || Agent->bEscaping || Agent->bUrgent || (Agent->bTravel && (Agent->bInParty || Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity)));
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
        Gather(Context, *Grid, Viewers, Population.MaxPreparationDistance);
    }
    if (Nav && Viewers.NumPlayers() && NextCandidate < Candidates.Num()) Admit(Manager, Context, *Nav, *Grid, Viewers, *Living);
    auto *Parties = World.GetSubsystem<UMythicPartySubsystem>();
    if (Parties) Parties->UpdateRoutes(Manager);
    ApplyPaths(Manager, Settings, Now);

    auto* Registry = Living->GetPersistentNPCRegistry();
    const double KeepRadius = Population.MaxPreparationDistance + Population.BodyRetentionMarginCells * Grid->GetCellSize();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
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
        const bool bRidden = Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>();
        if (!bRidden && !FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame(Chunk)) return;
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
        const auto Minds = Chunk.GetFragmentView<FMythicSocialFragment>();
        const auto Posts = Chunk.GetFragmentView<FMythicPlacementFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            const auto Entity = Chunk.GetEntity(i);
            auto& Agent = Movement[i];
            if (Agent.IsAirborne() && !bRidden) continue;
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
            }
            const FVector Point = Transform.GetLocation();
            if (!bRidden && !Viewers.WithinRange(Point, KeepRadius)) {
                Release.Add(Entity);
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
                Census->NotifyEntityMoved(Entity, Cell);
                if (Registry) Registry->UpdateResidentCell(Record.GetEntityId(), Cell);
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
                if (Brain) Brain->MeetDoor(Record.GetEntityId(), Agent.Door);
                continue;
            }
            if (Agent.IsAwayFromPost(Point, Radii[i].Radius)) Agent.TravelTo(Agent.Anchor);
            if (Agent.bReplan || bInvalid || Segment.bDone) {
                if (Segment.bDone && Segment.bPartialResult && !Agent.bReplan && !bInvalid) {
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
            if (Agent.bQueued || Agent.Request || (Route.NavPath && !Agent.bRefresh) || Now < Agent.RetryAt) continue;
            if (!Agent.WantsRoute(Key)) continue;
            Waiting.Add(Entity);
            Agent.bQueued = true;
        }
    });
    if (Nav && Viewers.NumPlayers()) StartRoutes(Manager, *Living, *Nav, Viewers, Now, KeepRadius, Release);
    else Waiting.Reset();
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

UMythicNpcGroundProcessor::UMythicNpcGroundProcessor() : Moving(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
    ExecutionOrder.ExecuteBefore.Add(UMassNavigationObstacleGridProcessor::StaticClass()->GetFName());
}

void UMythicNpcGroundProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Moving.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Moving.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Moving.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite);
    Moving.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
    Moving.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcGroundProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassGround);
    UWorld& World = *Manager.GetWorld();
    const double Now = UMythicClockSubsystem::Now(World);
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
    const auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
    const auto* Data = Nav ? Nav->GetDefaultNavDataInstance() : nullptr;
    if (!Data) return;
    const auto& Rules = UMythicPopulationSettings::Get().Agents;
    const double Slope = MaxSlope(*Data);
    const double WalkableZ = FMath::Cos(Slope);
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
        const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        const auto Targets = Chunk.GetFragmentView<FMassMoveTargetFragment>();
        const bool bNear = Chunk.DoesArchetypeHaveTag<FMassHighLODTag>() || Chunk.DoesArchetypeHaveTag<FMassMediumLODTag>();
        Probes.Reset();
        Indices.Reset();
        double Range = Rules.FloorStride;
        for (int32 i = 0; i < Agents.Num(); ++i) {
            auto& Agent = Agents[i];
            if (Agent.IsAirborne()) continue;
            auto& Pose = Poses[i].GetMutableTransform();
            if (Agent.Jump != EMythicNpcJump::Grounded) {
                FMythicNpcJumpArc Flight;
                if (bNear && PlanJump(Flight, Chunk.GetEntity(i), *Data, Agent, Shapes[i], Targets[i],
                    Pose.GetLocation(), Now, WalkableZ, Rules.FloorTolerance)) {
                    Flights.Add(Flight);
                    if (auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
                        Views->BeginFlight(Flight.Landing.Entity, Flight.Path, Pose);
                    }
                    Agent.Jump = EMythicNpcJump::Airborne;
                    Velocities[i].Value = Desired[i].DesiredVelocity = (Flight.Landing.Position - Flight.Path.Start) / Flight.Path.Duration;
                    continue;
                }
                Agent.Jump = EMythicNpcJump::Grounded;
            }
            auto& Floor = Agent.Floor;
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
    const double AcquireDepth = FMath::Max<double>(Rules.FloorTolerance, Data->GetConfig().AgentHeight);
    for (int32 Remaining = Rules.FloorChecksPerFrame; !Pending.IsEmpty() && Remaining > 0; --Remaining) {
        const auto Entity = Pending.PopFrontValue();
        if (!Manager.IsEntityActive(Entity)) continue;
        auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
        if (!Agent || !Agent->Floor.bPending) continue;
        auto& Floor = Agent->Floor;
        Floor.bPending = false;
        if (Agent->IsAirborne() || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) continue;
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
