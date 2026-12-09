#pragma once

#include "CoreMinimal.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "ActorSpawnProcessor.generated.h"

class AMythicNPCCharacter;
class AMythicCreatureCharacter;

UCLASS()
class MYTHIC_API UMythicActorSpawnProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicActorSpawnProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
    struct FPendingBody {
        TWeakObjectPtr<AMythicNPCCharacter> Actor;
        FMythicCellCoord Cell;
        double PreparedAt = 0.0;
    };

    UPROPERTY(Transient)
    TSubclassOf<AMythicNPCCharacter> HumanoidClass;

    UPROPERTY(Transient)
    TSubclassOf<AMythicCreatureCharacter> CreatureClass;

    bool bClassesResolved = false;
    FMassEntityQuery SpawnRequests;
    FMassEntityQuery DespawnRequests;
    FMassEntityQuery ActiveBodies;
    TMap<FMassEntityHandle, FPendingBody> PendingBodies;
    TMap<FMassEntityHandle, double> RetryAfter;
};
