#pragma once

#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "MythicHusbandryProcessor.generated.h"

class UMythicNpcKindDefinition;
struct FMythicHusbandryProfile;

UCLASS()
class MYTHIC_API UMythicHusbandryProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicHusbandryProcessor();
    static FMassEntityHandle Admit(UMythicDomesticPopulation& Domestic, const FMythicPen& Pen,
        const UMythicNpcKindDefinition& Kind, const FMythicLivestockGenome& Genome = {});
    static bool FindParents(const FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Herd, double Now,
        FMassEntityHandle& First, FMassEntityHandle& Second);
    static bool Breed(UMythicDomesticPopulation& Domestic, const FMythicPen& Pen);
    static bool Accrue(FMythicHusbandryFragment& Feed, const FMythicHusbandryProfile& Kind, double Now, const FMythicBreedingParams& Breeding);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

private:
    FMassEntityQuery Animals;
    TSet<FMythicEntityId> Changed;
    double LastRunTime = -1.;
};
