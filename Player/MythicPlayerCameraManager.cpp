#include "Player/MythicPlayerCameraManager.h"

#include "Camera/CameraModifier_CameraShake.h"
#include "Camera/CameraShakeBase.h"
#include "CollisionShape.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "UI/MythicUIStyle.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraSystemEvaluator.h"
#include "GameFramework/IGameplayCameraSystemHost.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "Misc/App.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlayerCameraManager)

void AMythicPlayerCameraManager::ApplyCameraModifiers(float DeltaTime, FMinimalViewInfo &InOutPOV) {
    // The base call clears the previous frame's post-process blends.
    Super::ApplyCameraModifiers(DeltaTime, InOutPOV);
    if (!PCOwner || !PCOwner->IsLocalController()) return;
    const APawn *Pawn = PCOwner->GetPawn();
    if (!Pawn || GetViewTarget() != Pawn) return;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    const bool bDown = Life && Life->IsDowned();
    const bool bDead = Life && Life->GetLifeState().IsDead();
    if (!bDown && !bDead && ColourLoss == 0.f) return;
    const auto &Style = FMythicUIStyle::Get();
    const auto *Settings = UMythicUserSettings::Get();
    const auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(PCOwner->GetLocalPlayer());
    float Target = 0.f;
    if (Settings && Settings->UseFallenColour(Draft)) {
        if (bDead) Target = 1.f;
        else if (bDown) Target = FMath::Lerp(Style.RescueColourLoss, 1.f, Life->GetBleedOutFraction(UMythicClockSubsystem::Now(*GetWorld())));
    }
    if (Target == 0.f && ColourLoss == 0.f) return;
    ColourLoss = Style.RescueFadeSeconds > 0.f
        ? FMath::FInterpConstantTo(ColourLoss, Target, DeltaTime, 1.f / Style.RescueFadeSeconds) : Target;
    FPostProcessSettings Grade;
    Grade.bOverride_ColorSaturation = true;
    Grade.ColorSaturation.W = 0.f;
    Grade.bOverride_SceneColorTint = true;
    Grade.SceneColorTint = Style.FallenLight;
    AddCachedPPBlend(Grade, ColourLoss, VTBlendOrder_Override);
}

void AMythicPlayerCameraManager::RefreshPausedPreview() {
    if (PreviewFrame == GFrameCounter || !PCOwner) return;
    PreviewFrame = GFrameCounter;
    TGuardValue<bool> Updating(bPreviewUpdate, true);
    PCOwner->UpdateCameraManager(0.f);
}

void AMythicPlayerCameraManager::UpdateViewTargetInternal(FTViewTarget &OutVT, float DeltaTime) {
    Super::UpdateViewTargetInternal(OutVT, DeltaTime);
    if (!PCOwner || !PCOwner->IsLocalController()) return;
    const APawn *Pawn = PCOwner->GetPawn();
    if (!Pawn || Pawn != OutVT.Target) return;

    const auto *Intent = PCOwner->FindComponentByClass<UMythicAbilityIntentComponent>();
    const auto *Settings = UMythicUserSettings::Get();
    const auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(PCOwner->GetLocalPlayer());
    if (!Intent || !Settings || !Draft) return;
    if (bPreviewUpdate) {
        DeltaTime = static_cast<float>(FApp::GetDeltaTime());
        auto *Host = IGameplayCameraSystemHost::FindActiveHost(PCOwner);
        auto *Camera = Host ? Cast<UGameplayCameraComponentBase>(Host->GetAsObject()) : nullptr;
        auto Context = Camera ? Camera->GetEvaluationContext() : nullptr;
        auto System = Camera ? Camera->GetCameraSystemEvaluator() : nullptr;
        if (Context && System) {
            // Evaluation clears pose flags each frame. Without the paused component tick, a new rig starts at the origin.
            auto &Initial = Context->GetInitialResult();
            Initial.CameraPose.SetTransform(Camera->GetComponentTransform(), true);
            Initial.bIsCameraCut = false;
            Initial.bIsValid = true;
            UE::Cameras::FCameraSystemEvaluationParams Params;
            Params.DeltaTime = DeltaTime;
            System->Update(Params);
            if (System->GetEvaluatedResult().bIsValid) System->GetEvaluatedCameraView(OutVT.POV);
        }
    }
    const auto Mode = Intent->GetPresentedCameraMode();
    if (!Mode.CameraRig || Mode.AbilityAimPolicy != EMythicAbilityAimPolicy::ViewCenter) {
        LastPawn.Reset();
        return;
    }
    auto &View = OutVT.POV;
    if (View.ProjectionMode != ECameraProjectionMode::Perspective) return;
    const bool bFirst = Mode.bHideOwnerHead;
    const bool bImmediate = LastPawn.Get() != Pawn || bGameCameraCutThisFrame
        || Settings->GetReducedInterfaceMotion() || DeltaTime <= 0.f;
    LastPawn = Pawn;
    const float Alpha = bImmediate ? 1.f : 1.f - FMath::Exp(-DeltaTime / Mode.PreferenceResponse);
    const float Angle = bFirst ? Settings->GetFirstPersonFOV(*Draft) : Settings->GetThirdPersonFOV(*Draft);
    FieldAngle = FMath::Lerp(FieldAngle, Angle, Alpha);
    View.FOV = FieldAngle;
    View.DesiredFOV = FieldAngle;

    Shoulder = FMath::Lerp(Shoulder, bFirst ? 0.f : Settings->GetSignedShoulderOffset(*Draft), Alpha);
    DistanceScale = FMath::Lerp(DistanceScale, bFirst ? 1.f : Settings->GetThirdPersonDistance(*Draft), Alpha);
    // Scale the rig's evaluated arm. Mouse-wheel zoom, the orbit pivot and the aim direction remain intact.
    const FVector Eye = Pawn->GetPawnViewLocation();
    const FVector Forward = View.Rotation.Vector();
    const double Length = FVector::DotProduct(Eye - View.Location, Forward);
    if (Length <= Mode.LensRadius) return;
    const FVector Right = View.Rotation.RotateVector(FVector::RightVector);
    // Bring the shoulder in with the boom instead of stepping sideways on the first frame past the eyes.
    const double StandOff = FMath::SmoothStep(double(Mode.LensRadius), double(Pawn->GetSimpleCollisionHalfHeight()), Length);
    const FVector Target = View.Location + StandOff * (Right * Shoulder - Forward * (Length * (DistanceScale - 1.f)));

    // The rig has already tested its own path. Sweep the new line, including the shoulder shift.
    FHitResult Obstacle;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicShoulderView), false, Pawn);
    const auto Lens = FCollisionShape::MakeSphere(Mode.LensRadius);
    if (!GetWorld()->SweepSingleByChannel(Obstacle, Eye, Target, FQuat::Identity, ECC_Camera, Lens, Query)) {
        View.Location = Target;
    } else if (!Obstacle.bStartPenetrating) {
        View.Location = Obstacle.Location;
    }
}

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
