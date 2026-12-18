#pragma once

#include "GameplayEffect.h"
#include "GameplayEffectExecutionCalculation.h"
#include "MythicRestoreCondition.generated.h"

/** The server restores gauges before a new presentation becomes visible. Recovery is neither a hit nor a heal. */
UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_RestoreCondition final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_RestoreCondition();
    static bool IsNeutralWrite(const struct FGameplayEffectModCallbackData &Data);
};

UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_PredationMeal final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_PredationMeal();
};

UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_VitalBoundary final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_VitalBoundary();
};

UCLASS()
class MYTHIC_API UMythicVitalBoundary final : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()

public:
    static TConstArrayView<FGameplayAttribute> WritableAttributes(bool bRestore);

private:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};
