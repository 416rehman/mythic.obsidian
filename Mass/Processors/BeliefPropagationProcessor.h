
#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "BeliefPropagationProcessor.generated.h"

struct FMythicBeliefSourcePass {
    explicit FMythicBeliefSourcePass(int32& Next, int32 Budget)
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
class MYTHIC_API UMythicBeliefPropagationProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicBeliefPropagationProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery HydratedSocialQuery;

    double LastPropagationTime = 0.0;
    int32 NextSource = 0;
    TMap<FMassEntityHandle, uint32> ReportsByTarget;
};
