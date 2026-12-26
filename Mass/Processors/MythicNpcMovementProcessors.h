#pragma once

#include "Mass/MythicNpcStances.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcMovementProcessors.generated.h"

class UMassMovingAvoidanceProcessor;
struct FMassExecutionContext;
struct FMassMovementParameters;
struct FMythicNpcAgentFragment;

namespace MythicNpcSpawner {
    FVector SeparationOffset(const FVector& Delta, float CombinedRadius, float OtherRadius, bool bFirst);
    float PassingOffset(const FVector& Goal, const FVector& Delta, const FVector& OtherVelocity,
        float CombinedRadius, float Horizon);
    FVector IntegrateStride(const FMassMovementParameters& Gait, const FMythicNpcAgentFragment& Agent, const FVector& Previous,
        const FVector& Force, float Step, float Override);
    /** Everything that steering and walking read and write. Skips the dead, mounts under a rider and NPCs whose turn has not come. */
    void ConfigureMovement(FMassEntityQuery& Agents);
    /** Takes one step along the forces from steering and avoidance. NPCs too far away to be seen stand on their route point. */
    void MoveAgents(FMassExecutionContext& Chunk, double Now);
}

/** Works out where NPCs want to go, then keeps those near a player off each other and off walls. */
UCLASS()
class MYTHIC_API UMythicNpcSteeringProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcSteeringProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
    FMassEntityQuery Everyone;
    FMythicNpcStances Stances;
    /** One for each block, because Unreal's step cannot run twice at the same time. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMassMovingAvoidanceProcessor>> Avoidance;
};
