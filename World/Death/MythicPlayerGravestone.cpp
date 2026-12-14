#include "MythicPlayerGravestone.h"

#include "Itemization/MythicLootSettings.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerController.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"

AMythicPlayerGravestone::AMythicPlayerGravestone() {
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;
    bReplicateUsingRegisteredSubObjectList = true;
    const auto &Stake = GetDefault<UMythicLootSettings>()->DeathStake;
    SetNetCullDistanceSquared(FMath::Square(Stake.ReplicationDistance));

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    InteractionBounds = CreateDefaultSubobject<USphereComponent>(TEXT("InteractionBounds"));
    InteractionBounds->SetupAttachment(SceneRoot);
    InteractionBounds->InitSphereRadius(Stake.InteractionRadius);
    InteractionBounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    InteractionBounds->SetCollisionObjectType(ECC_WorldDynamic);
    InteractionBounds->SetCollisionResponseToAllChannels(ECR_Ignore);
    InteractionBounds->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

    GravestoneMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GravestoneMesh"));
    GravestoneMesh->SetupAttachment(SceneRoot);
    GravestoneMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AMythicPlayerGravestone::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicPlayerGravestone, OwnerDisplayName);
}

void AMythicPlayerGravestone::ShowStake(UMythicHarvestRewardEscrowComponent &Escrow, const FText &DisplayName) {
    ReservationOwner = &Escrow;
    OwnerDisplayName = DisplayName;
    OnGravestoneInitialized();
    SetNetDormancy(DORM_DormantAll);
}

void AMythicPlayerGravestone::OnRep_Init() {
    OnGravestoneInitialized();
}

void AMythicPlayerGravestone::FinishRecovery(AMythicPlayerController &Opener) {
    ReservationOwner.Reset();
    FlushNetDormancy();
    Multicast_OnRecovered(&Opener);
    Destroy();
}

void AMythicPlayerGravestone::Multicast_OnRecovered_Implementation(APlayerController *Recoverer) {
    OnStakeRecovered(Recoverer);
}

void AMythicPlayerGravestone::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(ResolveController(Interactor));
    if (!PC) {
        return;
    }

    if (HasAuthority()) {
        if (auto *Escrow = ReservationOwner.Get()) Escrow->TryRecoverStake(*this, *PC);
    }
    else {
        PC->ServerInteractPrimary(this);
    }
}

void AMythicPlayerGravestone::OnSecondaryInteract_Implementation(AActor *Interactor) {
}

USceneComponent *AMythicPlayerGravestone::GetWidgetAttachmentComponent_Implementation() const {
    return SceneRoot;
}

bool AMythicPlayerGravestone::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    OutInteractionData.PrimaryAction = InteractionAction;
    return true;
}

void AMythicPlayerGravestone::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicPlayerGravestone::OnUnfocused_Implementation(AActor *Interactor) {
}

bool AMythicPlayerGravestone::IsActorInRange(const AActor *Actor) const {
    const float Range = GetDefault<UMythicLootSettings>()->DeathStake.RecoveryDistance;
    return Actor && (Range <= 0.f || FVector::DistSquared(Actor->GetActorLocation(), GetActorLocation()) <= FMath::Square(Range));
}

AController *AMythicPlayerGravestone::ResolveController(AActor *Interactor) {
    if (AController *C = Cast<AController>(Interactor)) {
        return C;
    }
    if (const APawn *P = Cast<APawn>(Interactor)) {
        return P->GetController();
    }
    return nullptr;
}
