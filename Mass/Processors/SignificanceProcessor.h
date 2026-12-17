
#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "Mass/MythicPopulationAdmission.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "SignificanceProcessor.generated.h"

UCLASS()
class MYTHIC_API UMythicSignificanceProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicSignificanceProcessor();

    static float ComputeProximityScore(const FMythicCellCoord &EntityCell, TConstArrayView<FMythicCellCoord> PlayerCells, float SpawnRadius);

    static bool ShouldRescore(bool bDirty, EMythicSignificanceTier Tier);

    static bool QualifiesForPromotion(float Score, float Threshold, float Hysteresis);

    static bool QualifiesForDemotion(float Score, float Threshold, float Hysteresis);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery AllSignificanceQuery;

    struct FPromotion {
        FMassEntityHandle Entity;
        FMythicEntityId Identity;
        FMythicAdmissionRank Rank;
        bool bSpatial;
        bool bScheduled;
        bool bDebug;

        bool operator<(const FPromotion& Other) const {
            if (Rank < Other.Rank) return true;
            if (Other.Rank < Rank) return false;
            return Identity.GetAuthorityGuid() < Other.Identity.GetAuthorityGuid();
        }
    };
    struct FDemotionCandidate {
        FMassEntityHandle Entity;
        FMythicEntityId Identity;

        bool operator<(const FDemotionCandidate& Other) const {
            return Identity.GetAuthorityGuid() < Other.Identity.GetAuthorityGuid();
        }
    };

    TArray<FDemotionCandidate> DemotionCandidates;
    TArray<TArray<FPromotion>> PromotionsByViewer;
    int32 NextViewer = 0;
    int32 Waiting = 0;
    double NextCensus = 0.;
    double LastTime = 0.;
};
