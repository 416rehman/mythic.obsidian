#pragma once

#include "GameplayEffect.h"
#include "MythicRestoreCondition.generated.h"

/** The server restores gauges before a new presentation becomes visible. Recovery is neither a hit nor a heal. */
UCLASS(NotBlueprintable)
class MYTHIC_API UMythicGE_RestoreCondition final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_RestoreCondition();
    static bool IsRestore(const struct FGameplayEffectModCallbackData &Data);
};
