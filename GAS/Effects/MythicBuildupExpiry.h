#pragma once

#include "GameplayEffect.h"
#include "GameplayEffectExecutionCalculation.h"
#include "MythicBuildupExpiry.generated.h"

UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_BuildupExpiry final : public UGameplayEffect {
    GENERATED_BODY()
public:
    UMythicGE_BuildupExpiry();
};

UCLASS(NotBlueprintable)
class MYTHIC_API UMythicBuildupExpiry final : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()
public:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Parameters,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};
