#include "GAS/Cues/MythicCue.h"

#include "Camera/CameraShakeBase.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "GameFramework/ForceFeedbackEffect.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GAS/MythicEffectContext.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "System/MythicAssetManager.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicCue)

#define LOCTEXT_NAMESPACE "MythicCue"

namespace {
USceneComponent *CueRoot(const AActor &Body) {
    if (auto *Mesh = Body.FindComponentByClass<USkeletalMeshComponent>()) return Mesh;
    return Body.GetRootComponent();
}

const APawn *PawnOf(const AActor *Actor) {
    if (const auto *Player = Cast<APlayerState>(Actor)) return Player->GetPawn();
    if (const auto *Controller = Cast<AController>(Actor)) return Controller->GetPawn();
    return Cast<APawn>(Actor);
}
}

FMythicCueParameters::FMythicCueParameters(const FMythicEffectContextHandle &Context) : Instigator(Context.GetInstigator()) {
    if (const auto *Hit = Context.GetHitResult(); Hit && Hit->bBlockingHit) {
        Location = Hit->ImpactPoint;
        Normal = Hit->ImpactNormal;
    }
}

UNiagaraComponent *UMythicCueDefinition::Play(const FGameplayTag &Cue, AActor &Body, const FMythicCueParameters &Parameters, bool bHeld) {
    auto *World = Body.GetWorld();
    auto *Viewer = World && !World->IsNetMode(NM_DedicatedServer) ? World->GetFirstPlayerController() : nullptr;
    if (!Viewer || !Viewer->IsLocalController()) return nullptr;
    const auto *Definition = UMythicAssetManager::Get().FindCue(Cue);
    if (!Definition) return nullptr;
    FScene Scene;
    Scene.Location = Parameters.Location.IsZero() ? Body.GetActorLocation() : FVector(Parameters.Location);
    Scene.Normal = Parameters.Normal;
    Scene.Body = &Body;
    Scene.Instigator = Parameters.Instigator;
    const APawn *Pawn = Viewer->GetPawn();
    Scene.bTarget = Pawn && Pawn == PawnOf(&Body);
    Scene.bSource = Pawn && Pawn == PawnOf(Parameters.Instigator);
    Scene.bHeld = bHeld;
    return Definition->Play(*Viewer, Scene);
}

UNiagaraComponent *UMythicCueDefinition::Play(APlayerController &Viewer, const FScene &Scene) const {
    auto *World = Viewer.GetWorld();
    FRotator Rotation = Facing == EMythicCueFacing::World ? FRotator::ZeroRotator : Scene.Normal.Rotation();
    if (Facing == EMythicCueFacing::Heading) Rotation = FRotator(0.f, Rotation.Yaw, 0.f);

    UNiagaraComponent *Shown = nullptr;
    if (auto *System = Particles.Get()) {
        const bool bNamesCharacters = !InstigatorParameter.IsNone() || !TargetParameter.IsNone();
        const auto Pooling = Scene.bHeld || bNamesCharacters ? ENCPoolMethod::None : ENCPoolMethod::AutoRelease;
        if (Place != EMythicCuePlace::Location && Scene.Body) {
            const bool bOnBody = Place == EMythicCuePlace::Body;
            Shown = UNiagaraFunctionLibrary::SpawnSystemAttached(System, CueRoot(*Scene.Body), NAME_None,
                bOnBody ? FVector::ZeroVector : Scene.Location, bOnBody ? FRotator::ZeroRotator : Rotation,
                bOnBody ? EAttachLocation::SnapToTarget : EAttachLocation::KeepWorldPosition, true, !bNamesCharacters, Pooling);
        } else {
            Shown = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, Scene.Location, Rotation, FVector::OneVector,
                true, !bNamesCharacters, Pooling);
        }
        if (Shown && bNamesCharacters) {
            if (!InstigatorParameter.IsNone()) Shown->SetVariableObject(InstigatorParameter, Scene.Instigator);
            if (!TargetParameter.IsNone()) Shown->SetVariableObject(TargetParameter, Scene.Body);
            Shown->Activate(true);
        }
    }
    if (auto *Loaded = Sound.Get()) UGameplayStatics::PlaySoundAtLocation(World, Loaded, Scene.Location);
    if (auto *Material = Mark.Get(); Material && !Scene.Normal.IsZero()) {
        if (auto *Decal = UGameplayStatics::SpawnDecalAtLocation(World, Material, MarkSize, Scene.Location, (-Scene.Normal).Rotation())) {
            Decal->SetFadeOut(MarkSeconds, MarkFadeSeconds, false);
        }
    }
    if (bRumbleSource ? Scene.bSource : Scene.bTarget) {
        if (auto *Loaded = Rumble.Get()) Viewer.ClientPlayForceFeedback(Loaded);
    }

    auto *Loaded = Shake.Get();
    if (!Loaded || !Viewer.PlayerCameraManager || ShakeScale <= 0.f) return Shown;
    float Scale = (bShakeSource ? Scene.bSource : Scene.bTarget) ? ShakeScale : 0.f;
    if (OuterRadius > 0.f) {
        const APawn *Pawn = Viewer.GetPawn();
        const float Distance = Pawn ? FVector::Distance(Pawn->GetActorLocation(), Scene.Location) : OuterRadius;
        if (Distance >= OuterRadius) return Shown;
        const float Blend = Distance <= InnerRadius ? 1.f : (OuterRadius - Distance) / (OuterRadius - InnerRadius);
        Scale = ShakeScale * FMath::Pow(Blend, Falloff);
    }
    if (Scale > 0.f) Viewer.PlayerCameraManager->StartCameraShake(Loaded, Scale);
    return Shown;
}

void UMythicCueDefinition::Stop(UNiagaraComponent &Shown) const {
    if (InstigatorParameter.IsNone() && TargetParameter.IsNone()) Shown.Deactivate();
    else Shown.DestroyComponent();
}

void UMythicCueDefinition::AppendAssets(TArray<FSoftObjectPath> &Out) const {
    const FSoftObjectPath Paths[] = {Particles.ToSoftObjectPath(), Sound.ToSoftObjectPath(), Mark.ToSoftObjectPath(),
        Shake.ToSoftObjectPath(), Rumble.ToSoftObjectPath()};
    for (const auto &Path : Paths) {
        if (Path.IsValid()) Out.AddUnique(Path);
    }
}

FPrimaryAssetId UMythicCueDefinition::GetPrimaryAssetId() const {
    return FPrimaryAssetId(UMythicAssetManager::CueDefinitionType, GetFName());
}

#if WITH_EDITOR
EDataValidationResult UMythicCueDefinition::IsDataValid(FDataValidationContext &Context) const {
    if (!Cue.IsValid()) Context.AddError(LOCTEXT("NoTag", "Cue: choose the tag gameplay sends to play this."));
    if (const auto *Other = UMythicAssetManager::Get().FindCue(Cue); Other && Other != this) {
        Context.AddError(FText::Format(LOCTEXT("TakenTag", "Cue: {0} already uses this tag."), FText::FromString(Other->GetName())));
    }
    TArray<FSoftObjectPath> Assets;
    AppendAssets(Assets);
    if (Assets.IsEmpty()) Context.AddError(LOCTEXT("Empty", "Choose particles, a sound, a mark, a camera shake or a vibration."));
    if (OuterRadius > 0.f && InnerRadius > OuterRadius) {
        Context.AddError(LOCTEXT("Radii", "Inner Radius: keep it at or below Outer Radius."));
    }
    if ((!InstigatorParameter.IsNone() || !TargetParameter.IsNone()) && Particles.IsNull()) {
        Context.AddError(LOCTEXT("NoBeam", "Particles: choose the Niagara system that has the two character parameters."));
    }
    const auto Result = Super::IsDataValid(Context);
    return Context.GetNumErrors() > 0 ? EDataValidationResult::Invalid : CombineDataValidationResults(Result, EDataValidationResult::Valid);
}

void UMythicCueDefinition::PostEditChangeProperty(FPropertyChangedEvent &Event) {
    Super::PostEditChangeProperty(Event);
    UMythicAssetManager::Get().ForgetCues();
}
#endif

#undef LOCTEXT_NAMESPACE
