
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "PressureProcessor.generated.h"

class UMythicActionEventSubsystem;

/** Turns what NPCs witnessed into feelings, and lets those with strong ones act on them. */
UCLASS()
class MYTHIC_API UMythicPressureProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicPressureProcessor();

protected:
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    TWeakObjectPtr<UMythicActionEventSubsystem> CachedActionSubsystem;
};
