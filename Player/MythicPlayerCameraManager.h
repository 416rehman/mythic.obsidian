#pragma once

#include "Camera/PlayerCameraManager.h"
#include "MythicPlayerCameraManager.generated.h"

UCLASS()
class MYTHIC_API AMythicPlayerCameraManager : public APlayerCameraManager {
    GENERATED_BODY()

public:
    using Super::StartCameraShake;
    virtual UCameraShakeBase *StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass,
        const FAddCameraShakeParams &Params) override;

private:
    TWeakObjectPtr<UCameraShakeBase> ActiveImpactShake;
};
