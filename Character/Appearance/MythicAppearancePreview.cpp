#include "MythicAppearancePreview.h"
#include "MythicAppearanceCatalog.h"
#include "MythicAppearanceRenderer.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/TextureRenderTarget2D.h"
#include "PreviewScene.h"
#include "GameFramework/WorldSettings.h"
#include "TimerManager.h"
#include "World/Death/MythicCorpseConfig.h"

#if WITH_EDITOR
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "SceneInterface.h"

namespace {
// A deferred shader map can have no outstanding jobs and still draw the grey fallback.
// Request only this outfit's shaders, then let the editor compile them asynchronously.
enum class EOutfitDraw { Pending, Ready, Failed };

EOutfitDraw PrepareOutfit(const UMythicAppearanceRenderer& Renderer, EShaderPlatform Platform) {
    TArray<USkeletalMeshComponent*> Parts;
    Renderer.GetWorldParts(Parts);
    bool bReady = !Parts.IsEmpty();
    for (auto* Part : Parts) {
        for (int32 Index = 0; Index < Part->GetNumMaterials(); ++Index) {
            auto* Material = Part->GetMaterial(Index);
            auto* Resource = Material ? Material->GetMaterialResource(Platform) : nullptr;
            if (!Resource || Resource->IsGameThreadShaderMapComplete()) continue;
            if (!Resource->GetCompileErrors().IsEmpty()) return EOutfitDraw::Failed;
            Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
            bReady = false;
        }
        if (Part->IsPSOPrecaching()) bReady = false;
    }
    return bReady ? EOutfitDraw::Ready : EOutfitDraw::Pending;
}
}
#endif

UMythicAppearancePreview::UMythicAppearancePreview() = default;
UMythicAppearancePreview::~UMythicAppearancePreview() = default;
bool UMythicAppearancePreview::Start(USkeletalMesh* Mesh, const FMythicPortraitLens& Setup) {
    Stop();
    if (!Mesh || Setup.ZoomSteps <= 0 || Setup.BodyFill <= 0.f || Setup.FaceHeight <= 0.f || Setup.EyeLine <= 0.f) return false;
    Lens = Setup;
    Scene=MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false).SetTransactional(false)
        .SetForceMipsResident(false).AllowAudioPlayback(false).ShouldSimulatePhysics(false));
    auto* World=Scene->GetWorld();
    Avatar=World->SpawnActor<AActor>();
    BounceLight = NewObject<UDirectionalLightComponent>(Avatar, NAME_None, RF_Transient);
    Avatar->AddInstanceComponent(BounceLight);
    // Follow the viewer with diffuse fill. Keep highlights on the side lit by the lantern.
    Scene->DirectionalLight->SetSpecularScale(Lens.Highlights);
    BounceLight->SetCastShadows(false);
    BounceLight->SetSpecularScale(0.f);
    BounceLight->RegisterComponent();
    Driver=NewObject<USkeletalMeshComponent>(Avatar,NAME_None,RF_Transient);
    Avatar->SetRootComponent(Driver); Avatar->AddInstanceComponent(Driver);
    Driver->SetSkeletalMesh(Mesh);
    Driver->SetRelativeRotation(FRotator(0,-90,0));
    Driver->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Driver->SetCanEverAffectNavigation(false); Driver->SetGenerateOverlapEvents(false);
    Driver->bEnableUpdateRateOptimizations=false;
    Driver->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Driver->SetHiddenInGame(true,false); Driver->SetCastShadow(false); Driver->RegisterComponent();
    Renderer=NewObject<UMythicAppearanceRenderer>(Avatar,NAME_None,RF_Transient);
    Avatar->AddInstanceComponent(Renderer); Renderer->SetIsReplicated(false); Renderer->RegisterComponent();
    Target=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
    // Scene colour stores inverse opacity. Leave the unoccupied part of the portrait clear.
    Target->ClearColor = FLinearColor::Black;
    Target->bAutoGenerateMips = true;
    Target->MipsSamplerFilter = TF_Trilinear;
    Target->MipsAddressU = Target->MipsAddressV = TA_Clamp;
    Target->InitCustomFormat(768, 1024, PF_FloatRGBA, true);
    Capture=NewObject<USceneCaptureComponent2D>(Avatar,NAME_None,RF_Transient);
    Avatar->AddInstanceComponent(Capture); Capture->TextureTarget=Target;
    Capture->bCaptureEveryFrame=false; Capture->bCaptureOnMovement=false; Capture->bAlwaysPersistRenderingState=true;
    Capture->CaptureSource=ESceneCaptureSource::SCS_SceneColorHDR; Capture->FOVAngle = Lens.FieldOfView;
    Capture->PostProcessSettings.bOverride_AutoExposureMethod=true;
    Capture->PostProcessSettings.AutoExposureMethod=EAutoExposureMethod::AEM_Manual;
    Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure=true;
    Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure=false;
    Capture->PostProcessSettings.bOverride_AutoExposureBias=true; Capture->PostProcessSettings.AutoExposureBias=0;
    Capture->ShowFlags.SetMotionBlur(false); Capture->RegisterComponent();
    World->BeginPlay();
    if (!World->HasBegunPlay()) World->GetWorldSettings()->NotifyBeginPlay();
    if (!Avatar->HasActorBegunPlay() || !Renderer->HasBegunPlay()) { Stop(); return false; }
    ResetView();
    CameraYaw = Yaw;
    CameraZoom = ZoomLevel;
    return true;
}
void UMythicAppearancePreview::Apply(const FMythicAppearancePublicState& State) {
    if (!Scene || !Renderer) return;
    PendingState=State;
    bUpdateBody = false;
    if (Frame==State.Frame) { if(bIdleReady)Renderer->ApplyPreview(State,Driver); return; }
    Frame=State.Frame; const uint32 Expected=++Generation;
    bIdleReady = bIdleFailed = bFramed = false;
    Scene->GetWorld()->GetTimerManager().ClearTimer(IdleDeadline);
    if (IdleLoad) { IdleLoad->CancelHandle(); IdleLoad.Reset(); }
    auto* Catalog=UMythicAppearanceCatalog::Get(); const auto* Style=Catalog?Catalog->FindFrame(Frame):nullptr;
    if (!Style || Style->PreviewIdle.IsNull()) { bIdleFailed=true; return; }
    const auto Idle=Style->PreviewIdle;
    auto Ready=[this,Expected,Idle](){
        if(!Scene || !Driver || Generation!=Expected)return;
        Scene->GetWorld()->GetTimerManager().ClearTimer(IdleDeadline);
        if(!Idle.Get()){bIdleFailed=true;return;}
        Driver->PlayAnimation(Idle.Get(),true);bIdleReady=true;Renderer->ApplyPreview(PendingState,Driver);
    };
    if (Idle.Get()) Ready();
    else {
        Scene->GetWorld()->GetTimerManager().SetTimer(IdleDeadline,FTimerDelegate::CreateWeakLambda(this,[this,Expected](){if(Generation==Expected){bIdleFailed=true;if(IdleLoad){IdleLoad->CancelHandle();IdleLoad.Reset();}}}),5.f,false);
        IdleLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(Idle.ToSoftObjectPath(),FStreamableDelegate::CreateWeakLambda(this,Ready));
    }
}
void UMythicAppearancePreview::Tick(float Delta, float SettleSeconds) {
    if (!Scene || !Capture) return;
    Accumulator+=FMath::Clamp(Delta,0.f,0.1f);
    if (Accumulator<1.f/30.f) return;
    const float Step=Accumulator; Accumulator=0;
    const float Alpha = SettleSeconds > 0.f ? 1.f - FMath::Exp(-4.f * Step / SettleSeconds) : 1.f;
    CameraYaw = FMath::UnwindDegrees(CameraYaw + Alpha * FMath::FindDeltaAngleDegrees(CameraYaw, Yaw));
    CameraZoom = FMath::Lerp(CameraZoom, ZoomLevel, Alpha);
    if (bUpdateBody && bIdleReady && Renderer->IsVisualReady()) {
        Renderer->ApplyPreview(PendingState, Driver);
        bUpdateBody = false;
    }
    if (LightTime < LightDuration) AdvanceLight(Step);
    Scene->GetWorld()->Tick(LEVELTICK_All,Step);
    if (!bIdleReady || !Renderer->IsVisualReady() || Renderer->IsUsingFallback()) {
        bFramed = false;
        return;
    }
#if WITH_EDITOR
    if (!bFramed) {
        const auto State = PrepareOutfit(*Renderer, Scene->GetScene()->GetShaderPlatform());
        if (State == EOutfitDraw::Failed) bIdleFailed = true;
        if (State != EOutfitDraw::Ready) return;
    }
#endif
    bFramed = PlaceCamera();
    if (bFramed) Capture->CaptureScene();
}
void UMythicAppearancePreview::Light(const FMythicPortraitLight& Setup, float Seconds) {
    if (!Scene || !Scene->DirectionalLight || !BounceLight) return;
    const auto& Key = *Scene->DirectionalLight;
    From.Direction = Key.GetComponentRotation();
    From.Tint = Key.GetLightColor();
    From.Illuminance = Key.Intensity;
    From.Bounce = BounceLight->GetLightColor();
    From.Fill = BounceLight->Intensity;
    To = Setup;
    LightDuration = FMath::Max(0.f, Seconds);
    LightTime = 0.f;
    if (LightDuration == 0.f) AdvanceLight(0.f);
}

void UMythicAppearancePreview::AdvanceLight(float Step) {
    LightTime = FMath::Min(LightTime + Step, LightDuration);
    const float Alpha = LightDuration > 0.f ? FMath::SmoothStep(0.f, LightDuration, LightTime) : 1.f;
    auto& Key = *Scene->DirectionalLight;
    Key.SetWorldRotation(FMath::Lerp(From.Direction, To.Direction, Alpha));
    Key.SetLightColor(FMath::Lerp(From.Tint, To.Tint, Alpha));
    Key.SetIntensity(FMath::Lerp(From.Illuminance, To.Illuminance, Alpha));
    BounceLight->SetLightColor(FMath::Lerp(From.Bounce, To.Bounce, Alpha));
    BounceLight->SetIntensity(FMath::Lerp(From.Fill, To.Fill, Alpha));
}

void UMythicAppearancePreview::Orbit(float Degrees) { Yaw = FMath::UnwindDegrees(Yaw + Degrees); }
void UMythicAppearancePreview::Zoom(float Steps) {
    ZoomLevel = NextZoom(Steps);
}
void UMythicAppearancePreview::TryBody(const FMythicBodyShape& Shape) {
    if (PendingState.Body == Shape) return;
    PendingState.Body = Shape;
    bUpdateBody = true;
}

void UMythicAppearancePreview::FrameFace(bool bClose) {
    bInspectFace = bClose;
    ResetView();
}

void UMythicAppearancePreview::ResetView() {
    Yaw = bInspectFace ? Lens.FaceYaw : Lens.BodyYaw;
    ZoomLevel = bInspectFace ? Lens.ZoomSteps : 0.f;
}

FMythicPortraitView FMythicPortraitLens::Compose(const FVector& Pivot, double EyeHeight, float Zoom) const {
    const float Figure = EyeHeight + Crown;
    const float Full = Figure / BodyFill;
    // Equal wheel steps give equal changes of magnification. Keep enough room for the crown at the last stop.
    const float Height = FMath::Max(Crown / EyeLine, Full * FMath::Pow(FaceHeight / Full, Zoom / ZoomSteps));
    const float Close = FMath::GetMappedRangeValueClamped(FVector2f(Full, FaceHeight), FVector2f(0.f, 1.f), Height);
    const FVector Standing = FVector::UpVector * (Figure * .5);
    const FVector Face(Pivot.X, Pivot.Y, EyeHeight - Height * (.5f - EyeLine));
    return {FMath::Lerp(Standing, Face, Close), Height};
}

FVector2f FMythicPortraitView::FloorUV(const FVector& Foot, const FVector& TowardCamera, float Width, float Distance) const {
    // The fitting room's floor passes through the origin. The near foot sits lower on the screen as the lens turns.
    const FVector Offset = FVector(Foot.X, Foot.Y, 0.) - Focus;
    const double Depth = Distance - FVector::DotProduct(Offset, TowardCamera);
    if (Depth <= UE_DOUBLE_SMALL_NUMBER) return FVector2f(-1.f, -1.f);
    const double Scale = Distance / Depth;
    const FVector Right = FVector::CrossProduct(TowardCamera, FVector::UpVector);
    return FVector2f(FVector2D(.5 + FVector::DotProduct(Offset, Right) * Scale / Width, .5 - Offset.Z * Scale / Height));
}

bool UMythicAppearancePreview::PlaceCamera() {
    // The animation driver and the final head have different proportions, even in the same idle pose.
    auto* Pose = Renderer->GetWorldPoseDriver();
    if (!Pose) {
        bPoseFailed = true;
        return false;
    }
    if (FittedPose.Get() != Pose) {
        FittedPose = Pose;
        Head = Pose->GetBoneIndex(Lens.Head);
        LeftEye = Pose->GetBoneIndex(Lens.LeftEye);
        RightEye = Pose->GetBoneIndex(Lens.RightEye);
        const auto& Feet = FMythicCorpseConfig::Get().Bones;
        LeftFoot = Pose->GetBoneIndex(Feet.LeftFoot);
        RightFoot = Pose->GetBoneIndex(Feet.RightFoot);
        bPoseFailed = Head == INDEX_NONE || LeftEye == INDEX_NONE || RightEye == INDEX_NONE;
    }
    if (bPoseFailed) return false;
    const auto& Bones = Pose->GetComponentSpaceTransforms();
    if (!Bones.IsValidIndex(Head) || !Bones.IsValidIndex(LeftEye) || !Bones.IsValidIndex(RightEye)) return false;
    const auto WorldPosition = [&](int32 Index) {
        return Pose->GetComponentTransform().TransformPosition(Bones[Index].GetLocation());
    };
    const double EyeHeight = (WorldPosition(LeftEye).Z + WorldPosition(RightEye).Z) * .5;
    if (EyeHeight <= 0.) return false;
    const auto View = Lens.Compose(WorldPosition(Head), EyeHeight, CameraZoom);
    const float Width = View.Height * Target->SizeX / Target->SizeY;
    const float Distance = Width * .5f / FMath::Tan(FMath::DegreesToRadians(Lens.FieldOfView * .5f));
    const FVector Axis = FVector::ForwardVector.RotateAngleAxis(CameraYaw, FVector::UpVector);
    const FRotator Facing = (-Axis).Rotation();
    const auto Contact = [&](int32 Foot) {
        return Bones.IsValidIndex(Foot) ? View.FloorUV(WorldPosition(Foot), Axis, Width, Distance) : FVector2f(-1.f, -1.f);
    };
    const FVector2f Left = Contact(LeftFoot);
    const FVector2f Right = Contact(RightFoot);
    Footprints = FLinearColor(Left.X, Left.Y, Right.X, Right.Y);
    Capture->SetWorldLocationAndRotation(View.Focus + Axis * Distance, Facing);
    BounceLight->SetWorldRotation(Facing + Lens.FillFromView);
    return true;
}

bool UMythicAppearancePreview::IsReady() const {
    return bFramed && bIdleReady && Renderer && Renderer->IsVisualReady() && !Renderer->IsUsingFallback();
}

bool UMythicAppearancePreview::HasFailed() const {
    return !Scene || bPoseFailed || bIdleFailed || (Renderer && Renderer->IsUsingFallback());
}
void UMythicAppearancePreview::Stop() {
    ++Generation;
    if (IdleLoad) {
        IdleLoad->CancelHandle();
        IdleLoad.Reset();
    }
    // FPreviewScene also releases its world on engine exit, before the widget may be destroyed.
    if (auto* World = Scene ? Scene->GetWorld() : nullptr) {
        World->GetTimerManager().ClearTimer(IdleDeadline);
        if (IsValid(Capture)) {
            Capture->TextureTarget = nullptr;
            Capture->SetComponentTickEnabled(false);
        }
        if (World->HasBegunPlay()) World->EndPlay(EEndPlayReason::RemovedFromWorld);
    }
    FittedPose.Reset();
    bFramed = bPoseFailed = bInspectFace = bUpdateBody = false;
    BounceLight = nullptr;
    LightTime = LightDuration = 0.f;
    Renderer=nullptr; Driver=nullptr; Capture=nullptr; Avatar=nullptr;
    Scene.Reset(); Target=nullptr; Frame=NAME_None; Accumulator=0;bIdleReady=false;bIdleFailed=false;PendingState={};
}
void UMythicAppearancePreview::BeginDestroy() { Stop(); Super::BeginDestroy(); }
