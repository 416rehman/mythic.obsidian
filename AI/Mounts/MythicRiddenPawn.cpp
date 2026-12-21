#include "AI/Mounts/MythicRiddenPawn.h"

#include "AbilitySystemComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Components/CapsuleComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Mass/MythicNpcPresentation.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

AMythicRiddenPawn::AMythicRiddenPawn() {
    bReplicateUsingRegisteredSubObjectList = true;
    AutoPossessAI = EAutoPossessAI::Disabled;
    AIControllerClass = nullptr;
    bUseControllerRotationYaw = false;
    GetCharacterMovement()->bOrientRotationToMovement = true;
    GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AMythicRiddenPawn::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicRiddenPawn, Seat);
}

bool AMythicRiddenPawn::CanRide(const AMythicCharacter_Player& Rider, FText* Reason) {
    const auto* ASC = Rider.GetAbilitySystemComponent();
    if (!ASC || ASC->HasMatchingGameplayTag(TAG_GAS_State_Mounted)
        || ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED) || ASC->HasMatchingGameplayTag(GAS_STATE_DEAD)
        || ASC->HasMatchingGameplayTag(GAS_STATE_DYING)) {
        if (Reason) *Reason = NSLOCTEXT("Mount", "RiderUnavailable", "You can't ride right now.");
        return false;
    }
    if (ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT)) {
        if (Reason) *Reason = NSLOCTEXT("Mount", "RiderFighting", "Leave combat before calling your mount.");
        return false;
    }
    FVector Anchor;
    if (Rider.GetPendingSpawnGroundingAnchor(Anchor) || !Rider.GetCharacterMovement()->IsMovingOnGround()) {
        if (Reason) *Reason = NSLOCTEXT("Mount", "RiderAirborne", "Stand on solid ground to call your mount.");
        return false;
    }
    return true;
}

FTransform AMythicRiddenPawn::GroundPose() const {
    return FTransform(GetActorQuat(), GetActorLocation() - FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}

bool AMythicRiddenPawn::Enter(FMassEntityHandle Entity, const FMythicOccupiedSeat& Occupied) {
    auto* Rider = Occupied.Rider.Get();
    auto* PC = Rider->GetController<AMythicPlayerController>();
    if (!HasAuthority() || !PC || !CanRide(*Rider)) return false;
    Animal = Entity;
    Seat = Occupied;
    Rider->GetAbilitySystemComponent()->AddLooseGameplayTag(TAG_GAS_State_Mounted, 1, EGameplayTagReplicationState::CountToOwner);
    PC->Possess(this);
    if (PC->GetPawn() != this) {
        Rider->GetAbilitySystemComponent()->RemoveLooseGameplayTag(TAG_GAS_State_Mounted, 1, EGameplayTagReplicationState::CountToOwner);
        return false;
    }

    Rider->SetOwner(PC);
    Rider->GetCharacterMovement()->StopMovementImmediately();
    Rider->GetCharacterMovement()->DisableMovement();
    OnRep_Seat({});
    if (auto* Life = UMythicLifeComponent::FindHealthComponent(Rider)) {
        Life->OnDeathNative.AddUObject(this, &ThisClass::OnRiderFell);
        Life->OnDownedNative.AddUObject(this, &ThisClass::OnRiderFell);
    }
    Rider->ForceNetUpdate();
    return true;
}

void AMythicRiddenPawn::ApplySpeed(float TopSpeed) {
    Seat.Speed = TopSpeed;
    auto* Movement = GetCharacterMovement();
    Movement->MaxWalkSpeed = TopSpeed;
    if (TopSpeed <= 0.f) {
        Movement->StopMovementImmediately();
    } else if (Seat.Kind->Body.AccelerationSeconds > 0.f) {
        Movement->MaxAcceleration = Movement->BrakingDecelerationWalking = TopSpeed / Seat.Kind->Body.AccelerationSeconds;
    }
}

void AMythicRiddenPawn::OnRep_Seat(const FMythicOccupiedSeat& Previous) {
    if (!Seat.Rider || !Seat.Kind) return;
    if (Seat.bReleased) {
        if (bLeaving) return;
        auto* Rider = Seat.Rider.Get();
        const auto* Parent = Rider->GetAttachParentActor();
        if (Parent == this) Rider->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
        if (Parent == this || (!Parent && Rider->GetLocalRole() == ROLE_AutonomousProxy)) {
            // Character Movement only sends the on-foot transform to simulated proxies.
            Rider->SetActorLocationAndRotation(Seat.Landing, GetActorQuat(), false, nullptr, ETeleportType::TeleportPhysics);
            Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        }
        ClearSeat();
        return;
    }
    ApplySpeed(Seat.Speed);
    if (Previous.Rider == Seat.Rider && Previous.Kind == Seat.Kind) return;
    const auto& Kind = *Seat.Kind;
    const auto& Profile = Kind.Riding;
    const float Height = Kind.Body.HalfHeight * Profile.Scale;
    GetCapsuleComponent()->SetCapsuleSize(Kind.Body.Radius * Profile.Scale, Height);
    GetCapsuleComponent()->IgnoreActorWhenMoving(Seat.Rider, true);
    Seat.Rider->GetCapsuleComponent()->IgnoreActorWhenMoving(this, true);
    auto* Body = GetMesh();
    Body->SetSkeletalMesh(Kind.Body.Rig);
    auto Offset = Kind.MeshAtFeet(Profile.Scale);
    Offset.AddToTranslation(-FVector::UpVector * Height);
    Body->SetRelativeTransform(Offset);
    CacheInitialMeshOffset(Body->GetRelativeLocation(), Body->GetRelativeRotation());
    // The seat can arrive before the rider's attachment on its own network channel.
    if (!Seat.Rider->GetAttachParentActor()) {
        Seat.Rider->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Profile.SeatBone);
        Seat.Rider->GetRootComponent()->SetRelativeLocationAndRotation(Profile.Seat.GetLocation(), Profile.Seat.GetRotation());
    }
    if (GetNetMode() == NM_DedicatedServer) return;
    Kind.Presentation.Variation.ApplyCoat(*Body, Profile.Coat);
    if (auto* Rows = GetWorld()->GetSubsystem<UMythicNpcPresentationSubsystem>()) Rows->BeginRide(Seat.Instance, *this);
    Seat.Rider->ActivatePlayerCamera(Cast<APlayerController>(GetController()), InputComponent);
    if (Profile.Locomotion.IsValid() && Profile.RiderMotion.IsValid()) {
        StartAnimation();
    } else {
        Motion = UAssetManager::GetStreamableManager().RequestAsyncLoad(
            {Profile.Locomotion.ToSoftObjectPath(), Profile.RiderMotion.ToSoftObjectPath()},
            FStreamableDelegate::CreateUObject(this, &ThisClass::StartAnimation));
    }
}

void AMythicRiddenPawn::StartAnimation() {
    if (bLeaving || !IsValid(Seat.Rider)) return;
    const auto& Profile = Seat.Kind->Riding;
    if (!Profile.Locomotion.IsValid() || !Profile.RiderMotion.IsValid()) return;
    auto* Driver = Seat.Rider->GetMesh();
    if (!Walking) Walking = Driver->GetAnimClass();
    Driver->PlayAnimation(Profile.RiderMotion.Get(), true);
    GetMesh()->PlayAnimation(Profile.Locomotion.Get(), true);
    OnCharacterMovementUpdated.AddUniqueDynamic(this, &ThisClass::UpdateGait);
}

void AMythicRiddenPawn::UpdateGait(float, FVector, FVector) {
    if (auto* Gait = GetMesh()->GetSingleNodeInstance()) {
        Gait->SetBlendSpacePosition(FVector(GetVelocity().Size2D() / Seat.Kind->Riding.Scale, 0., 0.));
    }
}

void AMythicRiddenPawn::PawnClientRestart() {
    Super::PawnClientRestart();
    if (Seat.Rider) Seat.Rider->ActivatePlayerCamera(Cast<APlayerController>(GetController()), InputComponent);
}

void AMythicRiddenPawn::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) {
    if (Seat.Rider) Seat.Rider->CalcCamera(DeltaTime, OutResult);
    else Super::CalcCamera(DeltaTime, OutResult);
}

void AMythicRiddenPawn::OnRiderFell(AActor*) {
    ReleaseRider();
}

void AMythicRiddenPawn::ServerDismount_Implementation() {
    Leave(false);
}

void AMythicRiddenPawn::ReleaseRider() {
    Leave(true);
}

void AMythicRiddenPawn::Leave(bool bForced) {
    if (bLeaving || !HasAuthority()) return;
    auto* PC = Cast<AMythicPlayerController>(GetController());
    auto* Rider = Seat.Rider.Get();
    if (!IsValid(Rider)) {
        UMythicDomesticPopulation::EndRide(Animal, *this);
        Destroy();
        return;
    }

    const auto Pose = GroundPose();
    FVector Landing;
    if (!MythicPlacement::FindStepDown(*this, *Rider, Landing)) {
        if (!bForced) {
            if (PC) {
                FMythicHudNotice Notice;
                Notice.Kind = EMythicNoticeKind::Warning;
                Notice.Text = NSLOCTEXT("Mount", "Blocked", "Move to open ground to dismount.");
                PC->ClientRaiseHudNotice(Notice);
            }
            return;
        }
        Landing = Pose.GetLocation() + FVector::UpVector * Rider->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    }

    bLeaving = true;
    if (auto* Life = UMythicLifeComponent::FindHealthComponent(Rider)) {
        Life->OnDownedNative.RemoveAll(this);
        Life->OnDeathNative.RemoveAll(this);
    }
    UMythicDomesticPopulation::EndRide(Animal, *this);
    SetActorEnableCollision(false);
    Rider->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    Rider->SetActorLocationAndRotation(Landing, Pose.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
    Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    if (PC) PC->Possess(Rider);
    if (auto* ASC = Rider->GetAbilitySystemComponent()) {
        ASC->RemoveLooseGameplayTag(TAG_GAS_State_Mounted, 1, EGameplayTagReplicationState::CountToOwner);
    }
    Rider->ForceNetUpdate();
    ClearSeat();
    if (!PC || !PC->GetNetConnection() || PC->GetPawn() != Rider) {
        Destroy();
        return;
    }

    // Keep the camera on the rider while the owning connection catches up with possession.
    Seat.Landing = Landing;
    Seat.bReleased = true;
    SetActorHiddenInGame(true);
    GetCharacterMovement()->DisableMovement();
    GetCharacterMovement()->SetComponentTickEnabled(false);
    SetActorTickEnabled(false);
    PC->RetireSeat(*this);
    ForceNetUpdate();
}

void AMythicRiddenPawn::ClearSeat() {
    bLeaving = true;
    if (Motion) Motion->CancelHandle();
    if (auto* Rows = GetWorld()->GetSubsystem<UMythicNpcPresentationSubsystem>()) Rows->EndRide(Seat.Instance, *this);
    if (auto* Rider = Seat.Rider.Get(); IsValid(Rider)) {
        Rider->GetCapsuleComponent()->IgnoreActorWhenMoving(this, false);
        const auto* Parent = Rider->GetAttachParentActor();
        if (Walking && (!Parent || Parent == this)) Rider->GetMesh()->SetAnimInstanceClass(Walking);
    }
}

void AMythicRiddenPawn::EndPlay(const EEndPlayReason::Type Reason) {
    if (!bLeaving && Seat.Rider) ClearSeat();
    Super::EndPlay(Reason);
}
