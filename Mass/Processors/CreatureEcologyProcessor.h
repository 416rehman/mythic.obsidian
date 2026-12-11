
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "World/Entity/MythicEntityId.h"
#include "CreatureEcologyProcessor.generated.h"

struct FMythicCellCoord;
struct FMythicCreatureFragment;

UCLASS()
class MYTHIC_API UMythicCreatureEcologyProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    static constexpr float HungerPerSecond = .003f;

    UMythicCreatureEcologyProcessor();

    static float ComputeTerritorialAggression(float BaseAggression, bool bNearDen, float TerritorialBoost);
    static bool IsNearDen(const FMythicCreatureFragment &Creature, const FMythicCellCoord &Cell);
    static float InitialHunger(const FMythicEntityId &Entity);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery CreatureQuery;

    FMassEntityQuery HydratedCreatureQuery;

    float TimeSinceLastTick = 0.0f;
};
