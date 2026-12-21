#pragma once

#include "GameplayEffect.h"
#include "GameplayEffectExecutionCalculation.h"
#include "MythicRestoreCondition.generated.h"

/** Set initial hunger and thirst rates on a reused NPC body. */
UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_RestoreCondition final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_RestoreCondition();
};

UCLASS()
class MYTHIC_API UMythicRestoreAttributes final : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()

public:
    static TConstArrayView<FGameplayAttribute> WritableAttributes();

private:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};
