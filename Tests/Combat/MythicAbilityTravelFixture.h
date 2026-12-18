#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"

namespace MythicAbilityTravel {
constexpr float Step = 1.f / 60.f;

inline AActor *Box(UWorld *World, const FVector &Location, const FVector &Extent) {
    auto *Actor = World->SpawnActor<AActor>();
    auto *Shape = NewObject<UBoxComponent>(Actor);
    Actor->SetRootComponent(Shape);
    Actor->AddInstanceComponent(Shape);
    Shape->SetBoxExtent(Extent);
    Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Shape->SetCollisionObjectType(ECC_WorldStatic);
    Shape->SetCollisionResponseToAllChannels(ECR_Block);
    Shape->RegisterComponent();
    Actor->SetActorLocation(Location);
    return Actor;
}

inline bool Begin(ACharacter &Avatar, float Radius) {
    auto *World = Avatar.GetWorld();
    Box(World, FVector(0, 0, -50), FVector(Radius, Radius, 50));
    if (!Avatar.IsLocallyControlled()) {
        Avatar.SetAutonomousProxy(true);
        if (!Avatar.HasAuthority() || Avatar.GetRemoteRole() != ROLE_AutonomousProxy) return false;
    }
    World->GetWorldSettings()->NotifyBeginPlay();
    if (!World->HasBegunPlay() || !Avatar.HasActorBegunPlay()) return false;
    auto *Capsule = Avatar.GetCapsuleComponent();
    Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Capsule->SetCollisionResponseToAllChannels(ECR_Block);
    Avatar.SetActorLocationAndRotation(FVector(0, 0, Capsule->GetScaledCapsuleHalfHeight() + 2), FRotator::ZeroRotator);
    Avatar.GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    return true;
}

inline bool Advance(ACharacter &Avatar) {
    // Without a client sending moves the server would never advance the root motion source.
    if (!Avatar.IsLocallyControlled() && !Avatar.GetCharacterMovement()->ForcePositionUpdate(Step)) return false;
    Avatar.GetWorld()->Tick(LEVELTICK_All, Step);
    return true;
}
}

#endif
