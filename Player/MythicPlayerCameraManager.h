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

protected:
    virtual void UpdateViewTargetInternal(FTViewTarget &OutVT, float DeltaTime) override;

private:
    TWeakObjectPtr<const APawn> LastPawn;
    float FieldAngle = 0.f;
    float Shoulder = 0.f;
    float DistanceScale = 1.f;
    bool bWasFirstPerson = false;
    TWeakObjectPtr<UCameraShakeBase> ActiveImpactShake;
};
