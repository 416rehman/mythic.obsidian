
#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticBitArray.h"
#include "World/Entity/MythicEntityId.h"
#include "Mass/MythicPopulationAdmission.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "SignificanceProcessor.generated.h"

class AMythicNPCCharacter;

struct FMythicSignificanceRescorePass {
    explicit FMythicSignificanceRescorePass(int32& Next, int32 Budget)
        : Remaining(Budget), ResumeAt(Next), NextIndex(Next) {
        NextIndex = 0;
    }

    int32 BeginChunk(int32 Count) {
        ChunkStart = ChunkEnd;
        ChunkEnd += Count;
        return FMath::Clamp(ResumeAt - ChunkStart, 0, Count);
    }

    void Consume(int32 Index) {
        if (--Remaining == 0) {
            NextIndex = ChunkStart + Index + 1;
        }
    }

    void Finish() {
        if (NextIndex >= ChunkEnd) {
            NextIndex = 0;
        }
    }

    int32 Remaining;
private:
    int32 ResumeAt;
    int32& NextIndex;
    int32 ChunkStart = 0;
    int32 ChunkEnd = 0;
};

UCLASS()
class MYTHIC_API UMythicSignificanceProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicSignificanceProcessor();

    static float ComputeProximityScore(const FMythicCellCoord &EntityCell, TConstArrayView<FMythicCellCoord> PlayerCells, float SpawnRadius);

    static bool ShouldRescore(bool bDirty, EMythicSignificanceTier Tier);

    static bool QualifiesForPromotion(float Score, float Threshold, float Hysteresis);

    static bool QualifiesForDemotion(float Score, float Threshold, float Hysteresis);
    static bool HasActiveBodyUse(const AMythicNPCCharacter* Body);


protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery AllSignificanceQuery;
    FMassEntityQuery HydratedCountQuery;
    FMassEntityQuery DomesticFallbackQuery;
    int32 NextRescoreIndex = 0;

    struct FPromotion {
        FMassEntityHandle Entity;
        FMythicEntityId Identity;
        FMythicAdmissionRank Rank;
        bool bHydrate;
        bool bRequest;
        bool bSpatial;
        bool bSpecies;
        bool bDebug;
        bool bLivestock;
        bool bLocalLivestock;
    };
    struct FDemotionCandidate {
        FMassEntityHandle Entity;
        FMythicEntityId Identity;
        int32 Viewer = INDEX_NONE;
        float Score = 0.0f;
        bool bChunkIsCreature = false;
        bool bDebugPed = false;
        bool bLivestock = false;
        bool bLocalLivestock = false;
        bool bTier2 = false;
    };
    struct FEmbodiedDecisionSnapshot {
        FVector Location = FVector::ZeroVector;
        bool bActiveBodyUse = false;
    };
    struct FPlayerDemand {
        int32 Modular = 0;
        int32 Species = 0;
        int32 Promotions = 0;
    };
    TArray<FPromotion> Promotions;
    TArray<FDemotionCandidate> DemotionCandidates;
    TMap<FMassEntityHandle, FEmbodiedDecisionSnapshot> EmbodiedSnapshot;
    TArray<FPlayerDemand> Demand;
    double NextCensus = 0.;
    double LastTime = 0.;


};
