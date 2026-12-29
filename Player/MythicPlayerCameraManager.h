#pragma once

#include "Camera/PlayerCameraManager.h"
#include "MythicPlayerCameraManager.generated.h"

UCLASS()
class MYTHIC_API AMythicPlayerCameraManager : public APlayerCameraManager {
    GENERATED_BODY()

public:
    void RefreshPausedPreview();
    using Super::StartCameraShake;
    virtual UCameraShakeBase *StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass,
        const FAddCameraShakeParams &Params) override;

protected:
    virtual void ApplyCameraModifiers(float DeltaTime, FMinimalViewInfo &InOutPOV) override;
    virtual void UpdateViewTargetInternal(FTViewTarget &OutVT, float DeltaTime) override;

private:
    TWeakObjectPtr<const APawn> LastPawn;
    float ColourLoss = 0.f;
    float FieldAngle = 0.f;
    float Shoulder = 0.f;
    float DistanceScale = 1.f;
    bool bPreviewUpdate = false;
    uint64 PreviewFrame = MAX_uint64;
    TWeakObjectPtr<UCameraShakeBase> ActiveImpactShake;
};
