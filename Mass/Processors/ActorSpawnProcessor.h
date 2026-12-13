#pragma once

#include "CoreMinimal.h"
#include "Mass/MythicPopulationAdmission.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "ActorSpawnProcessor.generated.h"

class AMythicNPCCharacter;

struct FMythicResidentAdmission {
    static constexpr int32 MaxReturningSlots = 2;

    static bool IsNear(double DistanceSquared, double CellSize) {
        return CellSize > 0. && DistanceSquared <= FMath::Square(2. * CellSize);
    }

    static bool CanExchange(double IncomingDistanceSquared, double ActiveDistanceSquared, double CellSize) {
        return IsNear(IncomingDistanceSquared, CellSize) && ActiveDistanceSquared > FMath::Square(4. * CellSize);
    }

    static bool HasRefillSlot(int32 Active, int32 Limit, int32 NearReturning, bool bNear) {
        const int32 Reserved = bNear ? 0 : FMath::Clamp(NearReturning, 0, FMath::Min(MaxReturningSlots, FMath::Max(0, Limit)));
        return Active < Limit - Reserved;
    }
};

struct FMythicCreatureBodyBudget {
    int32 MaxBodies = 0;
    int32 ReservedLivestock = 0;
    int32 WildBodies = 0;
    int32 LivestockBodies = 0;

    static int32 ComputeLivestockReserve(int32 MaxBodies, int32 LivestockDemand, int32 AnchorCount = 1) {
        const int32 Cap = FMath::Max(0, MaxBodies);
        const int32 Baseline = FMath::DivideAndRoundUp(Cap, 3);
        const int32 DiverseReserve = FMath::Min(AnchorCount, FMath::DivideAndRoundUp(Cap, 2));
        return FMath::Clamp(LivestockDemand, 0, FMath::Max(Baseline, DiverseReserve));
    }

    static int32 ComputeLivestockAnchorLimit(int32 ReservedBodies, int32 AnchorCount) {
        return AnchorCount > 1 ? FMath::DivideAndRoundUp(ReservedBodies, AnchorCount) : MAX_int32;
    }

    bool CanAdmit(bool bLivestock) const {
        return WildBodies + LivestockBodies < MaxBodies && (bLivestock || WildBodies < MaxBodies - ReservedLivestock);
    }

    bool CanExchangeWildForLivestock() const {
        return LivestockBodies < ReservedLivestock && WildBodies > 0 && WildBodies + LivestockBodies == MaxBodies;
    }
};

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
        bool bRequireOutdoorSpace = false;
    };

    UPROPERTY(Transient)
    TSubclassOf<AMythicNPCCharacter> HumanoidClass;

    bool bClassesResolved = false;
    FMassEntityQuery SpawnRequests;
    FMassEntityQuery DespawnRequests;
    FMassEntityQuery ActiveBodies;
    FMythicPopulationAdmission Admission;
    TMap<FMassEntityHandle, FPendingBody> PendingBodies;
    TMap<FMassEntityHandle, double> RetryAfter;
    double NextResidentExchange = 0.;
    uint32 ResidentCandidateCursor = 0;
};
