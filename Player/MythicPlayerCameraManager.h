#pragma once

#include "Camera/PlayerCameraManager.h"
#include "MythicPlayerCameraManager.generated.h"

UCLASS(Config = Game)
class MYTHIC_API AMythicPlayerCameraManager : public APlayerCameraManager {
    GENERATED_BODY()

public:
    using Super::StartCameraShake;
    virtual UCameraShakeBase *StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass,
        const FAddCameraShakeParams &Params) override;

private:
    /** Authored hit shakes share one playback slot, including cues driven by different effects. */
    UPROPERTY(Config)
    TArray<FName> ImpactShakePackages;

    /** Multiplier on authored hit amplitude before the local preference is applied. */
    UPROPERTY(Config)
    float ImpactShakeScale = 0.5f;

    TWeakObjectPtr<UCameraShakeBase> ActiveImpactShake;
};
