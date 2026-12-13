
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "AI/Creatures/MythicCreatureAnimInstance.h"
#include "AI/Creatures/MythicCreatureMovementComponent.h"
#include "Animation/AnimSequenceBase.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Engine/SkeletalMesh.h"
#include "GAS/MythicTags_GAS.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"

AMythicCreatureCharacter::AMythicCreatureCharacter(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UMythicCreatureMovementComponent>(CharacterMovementComponentName)) {
    PrimaryActorTick.bCanEverTick = false;
    CreatureKind = AI_KIND_CREATURE;
}

void AMythicCreatureCharacter::BeginPlay() {
    if (HasAuthority() && AuthoredSpeciesId != 0) {
        SpeciesId = AuthoredSpeciesId;
        ResolveSpeciesPresentation(true);
    }
    if (const FMythicCreaturePresentationRow *Tuning = FindPresentation(SpeciesId > 0 ? SpeciesId : AuthoredSpeciesId)) {
        AnimationWalkSpeed = Tuning->WalkSpeed;
        AnimationRunSpeed = Tuning->RunSpeed;
        MeshForwardYawOffset = Tuning->MeshForwardYaw;
        if (Tuning->RunAnimation && GetMesh()->GetSkeletalMeshAsset()
            && Tuning->RunAnimation->GetSkeleton() == GetMesh()->GetSkeletalMeshAsset()->GetSkeleton()) {
            RunAnimation = Tuning->RunAnimation;
        }
    }
    Super::BeginPlay();
    if (IdleAnimation) {
        bUseControllerRotationYaw = false;
        UCharacterMovementComponent *Movement = GetCharacterMovement();
        Movement->bOrientRotationToMovement = true;
        Movement->bUseControllerDesiredRotation = false;
        Movement->RotationRate = FRotator(0.0f, 520.0f, 0.0f);
        Movement->GetNavMovementProperties()->bUseAccelerationForPaths = true;
        Movement->MaxAcceleration = FMath::Max(400.0f, 3.0f * GetAnimationRunSpeed());
        Movement->BrakingDecelerationWalking = 4.0f * GetAnimationRunSpeed();
        Movement->MaxWalkSpeed = GetAnimationWalkSpeed();
        ApplyIndividualVariation(false);
    }
    if (bStartsConfined) {
        SetConfined(true);
    }
    if (IdleAnimation) {
        if (IsNetMode(NM_DedicatedServer)) {
            GetMesh()->SetComponentTickEnabled(false);
        } else {
            GetMesh()->bEnableUpdateRateOptimizations = true;
            GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
            GetMesh()->SetAnimInstanceClass(UMythicCreatureAnimInstance::StaticClass());
        }
    }
}

bool AMythicCreatureCharacter::HasPreparedCreatureMesh() const {
    USkeletalMeshComponent *Body = GetMesh();
    return Body && Body->GetSkeletalMeshAsset() && (Body->GetAnimClass() || (IdleAnimation && WalkAnimation && RunAnimation))
        && Body->IsVisible() && !Body->bHiddenInGame;
}

bool AMythicCreatureCharacter::CanUseEmbodimentClass(const UClass *ActorClass) {
    if (!ActorClass || !ActorClass->IsChildOf(StaticClass()) || ActorClass->HasAnyClassFlags(CLASS_Abstract)) {
        return false;
    }
    const AMythicCreatureCharacter *CDO = ActorClass->GetDefaultObject<AMythicCreatureCharacter>();
    return CDO && CDO->HasPreparedCreatureMesh();
}

EMythicNPCBodyStatus AMythicCreatureCharacter::GetPreparedBodyStatus() const {
    return HasPreparedCreatureMesh() ? EMythicNPCBodyStatus::Ready : EMythicNPCBodyStatus::Invalid;
}

void AMythicCreatureCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicCreatureCharacter, SpeciesId);
    DOREPLIFETIME(AMythicCreatureCharacter, PackId);
    DOREPLIFETIME(AMythicCreatureCharacter, StrikeStartedAt);
    DOREPLIFETIME(AMythicCreatureCharacter, IndividualSeed);
}

void AMythicCreatureCharacter::OnRep_CreatureIdentity() {
    if (SpeciesId != 0) {
        ResolveSpeciesPresentation();
        OnCreatureInitialized(SpeciesId, PackId);
    } else {
        SpeciesTag = FGameplayTag();
    }
    ApplyIndividualVariation(false);
}

void AMythicCreatureCharacter::ResolveSpeciesPresentation(bool bUseBaseAggression) {
    const UGameInstance *GameInstance = GetGameInstance();
    const auto *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const FMythicCreatureSpeciesRow *Species = LivingWorld ? LivingWorld->FindCreatureSpecies(SpeciesId) : nullptr;
    if (Species) {
        if (bUseBaseAggression) {
            CurrentAggression = Species->BaseAggression;
        }
        SpeciesTag = Species->SpeciesTag;
        if (HasAuthority()) {
            HarvestYields = Species->HarvestYields;
            PublicIdentityDefinitionId = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Species->PublicIdentityDefinition);
        }
    }
}

void AMythicCreatureCharacter::InitializeFromMassEntity(const FMassEntityHandle &InEntityHandle, const FMythicEmbodimentRole &InRole) {
    if (!HasAuthority()) {
        return;
    }

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    UMassEntitySubsystem *EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    if (!EntitySubsystem || !EntitySubsystem->GetEntityManager().IsEntityValid(InEntityHandle)) {
        return;
    }

    const FMassEntityManager &EntityManager = EntitySubsystem->GetEntityManager();
    CreatureMassHandle = InEntityHandle;

    const FMythicCreatureFragment *CreatureFrag = EntityManager.GetFragmentDataPtr<FMythicCreatureFragment>(InEntityHandle);
    if (CreatureFrag) {
        SpeciesId = CreatureFrag->SpeciesId;
        PackId = static_cast<int32>(CreatureFrag->PackId);
        LivestockRadius = CreatureFrag->LivestockRadius;
        CurrentAggression = CreatureFrag->IsDomestic() ? 0.0f : CreatureFrag->CurrentAggression;
        const auto *Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(InEntityHandle);
        if (CreatureFrag->IsDomestic()) {
            LivestockAnchor = Identity && Identity->bHasSpawnOverride ? Identity->SpawnOverridePos : GetActorLocation();
        } else if (TerritorialDefenseDistance > 0.0f) {
            const UGameInstance *GameInstance = GetGameInstance();
            const auto *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
            const auto *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr;
            if (Grid && Grid->IsValidCoord(CreatureFrag->DenCell)) {
                CreatureHome = Grid->CellToWorld(CreatureFrag->DenCell);
            }
        }
        ResolveSpeciesPresentation();
        if (Identity) {
            const bool bDebugPed = FMassEntityView(EntityManager, InEntityHandle).HasTag<FMythicDebugPedTag>();
            InitializeIndividual(Identity->EntityId, bDebugPed ? TOptional<uint32>(Identity->NameSeed) : TOptional<uint32>());
        }
    }

    // Common identity, brain, appearance, status, and combat initialization must execute exactly once for creatures.
    Super::InitializeFromMassEntity(InEntityHandle, InRole);

    OnCreatureInitialized(SpeciesId, PackId);
}

void AMythicCreatureCharacter::OnReturnedToPool() {
    SpeciesId = 0;
    SpeciesTag = FGameplayTag();
    PublicIdentityDefinitionId = FPrimaryAssetId();
    PackId = 0;
    CurrentAggression = 0.0f;
    HarvestYields.Reset();
    StrikeStartedAt = -1.0;
    LivestockRadius = 0.0f;
    bConfined = false;
    Super::OnReturnedToPool();
    CreatureMassHandle.Reset();
    CreatureHome.Reset();
    DirectHungerUpdatedAt = -1.0;
    IndividualSeed = 0;
    ApplyIndividualVariation(false);
}

void AMythicCreatureCharacter::InitializeIndividual(const FMythicEntityId &EntityId, TOptional<uint32> GenerationSeed) {
    if (!EntityId.IsValid()) {
        return;
    }
    const FGuid &Guid = EntityId.GetAuthorityGuid();
    const uint32 Identity = GenerationSeed.IsSet() ? GenerationSeed.GetValue()
        : HashCombine(HashCombine(Guid.A, Guid.B), HashCombine(Guid.C, Guid.D));
    const uint32 Seed = HashCombine(Identity, HashCombine(static_cast<uint8>(EntityId.GetDomain()), SpeciesId));
    const uint32 StableSeed = Seed == 0 ? 1u : Seed;
    if (IndividualSeed != StableSeed) {
        IndividualSeed = StableSeed;
        if (!CreatureMassHandle.IsSet()) {
            DirectHunger = UMythicCreatureEcologyProcessor::InitialHunger(EntityId);
            DirectHungerUpdatedAt = UMythicClockSubsystem::Now(*GetWorld());
            if (TerritorialDefenseDistance > 0.0f) {
                CreatureHome = GetActorLocation();
            }
        }
        ApplyIndividualVariation(true);
    }
}

void AMythicCreatureCharacter::ApplyIndividualVariation(bool bKeepGroundContact) {
    if (!IdleAnimation) {
        return;
    }

    const FMythicCreaturePresentationRow *Tuning = FindPresentation(SpeciesId);
    const FMythicCreatureIndividual Variation = Tuning ? Tuning->Variation.Roll(IndividualSeed) : FMythicCreatureIndividual{};
    const auto *Defaults = GetClass()->GetDefaultObject<AMythicCreatureCharacter>();
    UCapsuleComponent *Capsule = GetCapsuleComponent();
    const UCapsuleComponent *DefaultCapsule = Defaults->GetCapsuleComponent();
    const float PreviousHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    if (!FMath::IsNearlyEqual(Individual.BodyScale, Variation.BodyScale)) {
        Capsule->SetCapsuleSize(DefaultCapsule->GetUnscaledCapsuleRadius() * Variation.BodyScale,
            DefaultCapsule->GetUnscaledCapsuleHalfHeight() * Variation.BodyScale);
    }

    USkeletalMeshComponent *Body = GetMesh();
    const USkeletalMeshComponent *DefaultBody = Defaults->GetMesh();
    const FQuat Yaw(FVector::UpVector, FMath::DegreesToRadians(MeshForwardYawOffset));
    Body->SetRelativeLocation(Yaw.RotateVector(DefaultBody->GetRelativeLocation()) * Variation.BodyScale);
    Body->SetRelativeRotation(Yaw * DefaultBody->GetRelativeRotation().Quaternion());
    Body->SetRelativeScale3D(DefaultBody->GetRelativeScale3D() * Variation.BodyScale);
    CacheInitialMeshOffset(Body->GetRelativeLocation(), Body->GetRelativeRotation());
    if (bKeepGroundContact) {
        const float FloorDelta = Capsule->GetScaledCapsuleHalfHeight() - PreviousHalfHeight;
        if (!FMath::IsNearlyZero(FloorDelta)) {
            AddActorWorldOffset(FVector::UpVector * FloorDelta, false, nullptr, ETeleportType::TeleportPhysics);
        }
    }
    if (GetNetMode() != NM_DedicatedServer && Individual.CoatIndex != Variation.CoatIndex) {
        Body->EmptyOverrideMaterials();
        if (Tuning) {
            Tuning->Variation.ApplyCoat(*Body, Variation.CoatIndex);
        }
    }
    Individual = Variation;
}

const FMythicCreaturePresentationRow *AMythicCreatureCharacter::FindPresentation(uint8 Id) const {
    const UGameInstance *GameInstance = GetGameInstance();
    const auto *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return LivingWorld ? LivingWorld->FindCreaturePresentation(Id) : nullptr;
}

FMythicCreatureEcologyState AMythicCreatureCharacter::GetCreatureEcologyState() const {
    const UGameInstance *GameInstance = GetGameInstance();
    if (const auto *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr) {
        return LivingWorld->ReadCreatureEcology(*this);
    }
    FMythicCreatureEcologyState State;
    State.Aggression = CurrentAggression;
    return State;
}

float AMythicCreatureCharacter::GetStrikeLength() const {
    return StrikeAnimation ? StrikeAnimation->GetPlayLength() : 0.0f;
}

bool AMythicCreatureCharacter::IsIntrudingOnCreatureHome(const FVector &Position) const {
    return !bConfined && CreatureHome.IsSet()
        && FVector::DistSquared2D(*CreatureHome, Position) <= FMath::Square(TerritorialDefenseDistance)
        && FVector::DistSquared2D(*CreatureHome, GetActorLocation()) <= FMath::Square(TerritorialDefenseDistance * 2.0f);
}

void AMythicCreatureCharacter::RestoreMovementFromPool() {
    if (HasAuthority() && IndividualSeed == 0) {
        InitializeIndividual(GetNPCDataRef().EntityId);
    }
    if (bConfined) {
        ParkMovementForPool();
        return;
    }
    Super::RestoreMovementFromPool();
}

void AMythicCreatureCharacter::SetConfined(bool bNewConfined) {
    if (!HasAuthority() || bConfined == bNewConfined) {
        return;
    }
    bConfined = bNewConfined;
    if (!bConfined) {
        RestoreMovementFromPool();
        return;
    }
    ParkMovementForPool();
    if (UWorld *World = GetWorld()) {
        if (auto *Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>()) {
            Threats->ClearPublicThreat(this);
        }
    }
}

double AMythicCreatureCharacter::GetPresentationTime() const {
    const UWorld *World = GetWorld();
    const AGameStateBase *State = World ? World->GetGameState() : nullptr;
    return State ? State->GetServerWorldTimeSeconds() : (World ? World->GetTimeSeconds() : 0.0);
}

bool AMythicCreatureCharacter::ReleaseFromConfinement(AActor *ResponsibleActor) {
    if (!HasAuthority() || !bConfined || (ResponsibleActor && ResponsibleActor->GetWorld() != GetWorld())) {
        return false;
    }
    SetConfined(false);
    if (AttackAbility && CurrentAggression > 0.0f) {
        if (auto *Threats = GetWorld()->GetSubsystem<UMythicPublicThreatSubsystem>()) {
            Threats->DeclarePublicThreat(this, ResponsibleActor);
        }
    }
    return true;
}

void AMythicCreatureCharacter::StartStrikePresentation() {
    StrikeStartedAt = GetPresentationTime();
    ForceNetUpdate();
}

float AMythicCreatureCharacter::GetStrikePresentationTime() const {
    return StrikeStartedAt >= 0.0 ? static_cast<float>(FMath::Max(0.0, GetPresentationTime() - StrikeStartedAt)) : -1.0f;
}

void AMythicCreatureCharacter::BuildMassPublicIdentity(
    const FMythicIdentityFragment & /*Identity*/,
    FMythicPublicIdentitySnapshot &OutIdentity) const {
    OutIdentity.Reset();
    OutIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindCreature;
    OutIdentity.PublicIdentityDefinitionId = PublicIdentityDefinitionId;
}

void AMythicCreatureCharacter::BuildDirectPublicIdentity(
    FMythicPublicIdentitySnapshot &OutIdentity) const {
    OutIdentity.Reset();
    OutIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindCreature;
    OutIdentity.PublicIdentityDefinitionId = PublicIdentityDefinitionId;
}
