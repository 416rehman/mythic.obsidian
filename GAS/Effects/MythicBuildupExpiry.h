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
    static bool IsDue(double End, double Now) { return End > 0. && End <= Now; }
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Parameters,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};
