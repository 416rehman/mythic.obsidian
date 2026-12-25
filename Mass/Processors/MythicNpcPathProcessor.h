#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/RingBuffer.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcFlightPath.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcPathProcessor.generated.h"

class UMythicTerritoryGrid;
class UMythicLivingWorldSubsystem;
class UNavigationQueryFilter;
class UNavigationSystemV1;
class FMythicMassViewers;
struct FMythicNpcAgentSettings;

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
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;
    void Gather(FMassExecutionContext& Context, const UMythicTerritoryGrid& Grid,
        const FMythicMassViewers& Viewers, double PreparationDistance);
    void Admit(FMassEntityManager& Manager, FMassExecutionContext& Context, UNavigationSystemV1& Nav,
        const UMythicTerritoryGrid& Grid, const FMythicMassViewers& Viewers, const UMythicLivingWorldSubsystem& Population);
    void StartRoutes(FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living, UNavigationSystemV1& Nav, const FMythicMassViewers& Viewers,
        double Now, double KeepRadius, TArray<FMassEntityHandle>& Release);
    void RequestPath(UNavigationSystemV1& Nav, const FNavAgentProperties& Props, FMassEntityHandle Entity,
        FMythicNpcAgentFragment& Agent, const FVector& Start, const FVector& End, TSubclassOf<UNavigationQueryFilter> Filter);
    void ReceivePath(uint32 Request, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path, FMassEntityHandle Entity);
    void ApplyPaths(FMassEntityManager& Manager, const FMythicNpcAgentSettings& Settings, double Now);

    FMassEntityQuery Records;
    FMassEntityQuery Agents;
    TRingBuffer<FMassEntityHandle> Waiting;
    TArray<FMassEntityHandle> Candidates;
    TArray<FReply> Replies;
    double LastCensus = 0.;
    int32 NextCandidate = 0;
    int32 InFlight = 0;
};

struct MYTHIC_API FMythicNpcJumpArc {
    FMythicNpcFlightPath Path;
    MythicNpcSpawner::FAgentSite Landing;

    bool Launch(const FVector& From, const MythicNpcSpawner::FAgentSite& To, double Now, double Height, double GravityZ);
};

UCLASS()
class MYTHIC_API UMythicNpcGroundProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcGroundProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Moving;
    TArray<FNavigationProjectionWork> Probes;
    TArray<int32> Indices;
    TArray<FMythicNpcJumpArc> Flights;
    TRingBuffer<FMassEntityHandle> Pending;
};
