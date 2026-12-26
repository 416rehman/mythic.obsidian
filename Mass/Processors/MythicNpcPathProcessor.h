#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/RingBuffer.h"
#include "Engine/HitResult.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcFlightPath.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "Tasks/Task.h"
#include "MythicNpcPathProcessor.generated.h"

class ANavigationData;
class UMythicTerritoryGrid;
class UMythicLivingWorldSubsystem;
class UNavigationQueryFilter;
class UNavigationSystemV1;
class FMythicMassViewers;
struct FMythicNpcAgentSettings;
struct FNavCorridor;

UCLASS()
class MYTHIC_API UMythicNpcPathProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcPathProcessor();

private:
    struct FReply {
        FMassEntityHandle Entity;
        uint32 Request;
        FNavPathSharedPtr Path;
        TSharedPtr<FNavCorridor> Corridor;
        /** Where the path first enters a closed door. */
        TOptional<FVector> Door;
        /** Another thread works out the space along the path. */
        UE::Tasks::FTask Prepared;
    };
    /** An NPC whose turn has come to ask for a route. */
    struct FStart {
        FMassEntityHandle Entity;
        FNavAgentProperties Body;
        const ANavigationData* Data = nullptr;
        FVector Point;
        FVector Goal;
        /** Point and Goal on the walkable surface. */
        FNavLocation Floor;
        FNavLocation End;
        bool bOnFloor = false;
        bool bHasEnd = false;
    };
    /** What a thread found out about an NPC that only the game thread can act on. */
    struct FNotice {
        FMassEntityHandle Entity;
        bool bLeaves = false;
        bool bChangesPace = false;
        bool bCrossedCell = false;
        bool bMeetsDoor = false;
        bool bWantsRoute = false;

        bool IsSet() const { return bLeaves || bChangesPace || bCrossedCell || bMeetsDoor || bWantsRoute; }
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;
    void Gather(FMassExecutionContext& Context, const UMythicTerritoryGrid& Grid,
        const FMythicMassViewers& Viewers, double PreparationDistance);
    void Admit(FMassEntityManager& Manager, FMassExecutionContext& Context, UNavigationSystemV1& Nav,
        const UMythicTerritoryGrid& Grid, const FMythicMassViewers& Viewers, const UMythicLivingWorldSubsystem& Population);
    void StartRoutes(FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living, UNavigationSystemV1& Nav, const FMythicMassViewers& Viewers,
        double Now, double KeepRadius, TArray<FMassEntityHandle>& Release);
    void RequestPath(UNavigationSystemV1& Nav, const FStart& Start, FMythicNpcAgentFragment& Agent, TSubclassOf<UNavigationQueryFilter> Filter);
    void ReceivePath(uint32 Request, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path, FMassEntityHandle Entity);
    void ApplyPaths(FMassEntityManager& Manager, const FMythicNpcAgentSettings& Settings, double Now);

    FMassEntityQuery Records;
    FMassEntityQuery Agents;
    TRingBuffer<FMassEntityHandle> Waiting;
    TArray<FMassEntityHandle> Candidates;
    TArray<FStart> Starts;
    TArray<FReply> Replies;
    // Threads fill it in.
    TArray<FNotice> Notices;
    double LastCensus = 0.;
    int32 NextCandidate = 0;
    int32 InFlight = 0;
};

struct MYTHIC_API FMythicNpcJumpArc {
    FMythicNpcFlightPath Path;
    MythicNpcSpawner::FAgentSite Landing;

    bool Launch(const FVector& From, const MythicNpcSpawner::FAgentSite& To, double Now, double Height, double GravityZ);
};

/** Moves every NPC whose turn it is, puts its feet on the ground and shows players where it stands. */
UCLASS()
class MYTHIC_API UMythicNpcGroundProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcGroundProcessor();

private:
    struct FFloorCheck {
        FMassEntityHandle Entity;
        FVector Point;
        double Depth;
        bool bFound = false;
        FHitResult Hit;
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Moving;
    FMassEntityQuery Motion;
    /** Declares what moves with a rider, so that no other processor reads it at the same time. */
    FMassEntityQuery Mounts;
    TArray<FMythicNpcJumpArc> Flights;
    TRingBuffer<FMassEntityHandle> Pending;
    // Those who want to jump or have their floor checked. Threads fill it in.
    TArray<FMassEntityHandle> Asking;
    TArray<FFloorCheck> FloorChecks;
};
