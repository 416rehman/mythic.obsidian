#include "Player/MythicPlayerCameraManager.h"

#include "Camera/CameraModifier_CameraShake.h"
#include "Camera/CameraShakeBase.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlayerCameraManager)

UCameraShakeBase *AMythicPlayerCameraManager::StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass,
    const FAddCameraShakeParams &Params) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCameraShake_Start);
    if (!PCOwner || !PCOwner->IsLocalController() || !ShakeClass || !FMath::IsFinite(Params.Scale) || Params.Scale <= 0.0f) {
        return nullptr;
    }

    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const float Preference = (Settings ? Settings : GetDefault<UMythicUserSettings>())->GetCameraShakeScale();
    if (Preference <= 0.0f) {
        return nullptr;
    }

    const UMythicControlsSettings *Controls = GetDefault<UMythicControlsSettings>();
    const bool bImpact = Controls && Controls->ImpactShakePackages.Contains(ShakeClass->GetOutermost()->GetFName());
    FAddCameraShakeParams Adjusted = Params;
    Adjusted.Scale *= Preference;
    if (bImpact) {
        if (const UCameraShakeBase *Current = ActiveImpactShake.Get(); Current && Current->IsActive() && !Current->IsFinished()) {
            return nullptr;
        }
        Adjusted.Scale *= FMath::Clamp(Controls->ImpactShakeScale, 0.0f, 1.0f);
        if (Adjusted.Scale <= 0.0f) {
            return nullptr;
        }
    }

    UCameraShakeBase *Shake = Super::StartCameraShake(ShakeClass, Adjusted);
    if (bImpact) {
        ActiveImpactShake = Shake;
    }
    return Shake;
}
