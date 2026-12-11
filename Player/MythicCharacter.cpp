#include "MythicCharacter.h"
#include "Mythic/Mythic.h"
#include "MythicPlayerState.h"
#include "MythicPlayerController.h"
#include "MythicAbilityIntentComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "LoadingProcessTask.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Input/MythicInputComponent.h"
#include "Input/MythicInputConfig.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"

namespace {
const FName ModularBodyTag(TEXT("Mythic.Character.Body"));
const FName OwnerHeadTag(TEXT("Mythic.Character.OwnerHead"));
constexpr float SpawnGroundingInterval = 0.2f;
constexpr float SpawnGroundingQueryRadius = 1000.0f;
constexpr float SpawnGroundingSearchDepth = 500.0f;
constexpr float SpawnGroundingSweepStartHeight = 25.0f;
constexpr float SpawnGroundingFloorGap = 2.0f;
constexpr float SpawnGroundingAnchorTolerance = 2.0f;
constexpr double SpawnGroundingAlternateInterval = 1.0;
constexpr uint8 MaxSpawnGroundingAlternateChecks = 4;
constexpr double SlowSpawnGroundingWarningSeconds = 45.0;
// A pawn with no Defense set takes plain fall damage; reading the absent attribute would answer 0 and make it immune.
float ResolveFallDamageTaken(const UAbilitySystemComponent &ASC) {
    const FGameplayAttribute Attribute = UMythicAttributeSet_Defense::GetFallDamageTakenAttribute();
    return ASC.HasAttributeSetForAttribute(Attribute) ? FMath::Max(0.0f, ASC.GetNumericAttribute(Attribute)) : 1.0f;
}
}

AMythicCharacter::AMythicCharacter(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) {
    bReplicates = true;
}

void AMythicCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicCharacter, bIsSneaking);
    DOREPLIFETIME_CONDITION(AMythicCharacter, SpawnGrounding, COND_OwnerOnly);
}

void AMythicCharacter::BeginSpawnGrounding() {
    if (!HasAuthority() || bHasStartedSpawnGrounding) {
        return;
    }
    bHasStartedSpawnGrounding = true;
    SpawnGrounding.Anchor = GetActorLocation();
    SpawnGrounding.bPending = true;
    SpawnGroundingStartedAt = GetWorld()->GetTimeSeconds();
    bClientSpawnGroundingConfirmed = false;
    bLoggedSlowSpawnGrounding = false;
    WaitForSpawnGrounding();
    ForceNetUpdate();
}

bool AMythicCharacter::GetPendingSpawnGroundingAnchor(FVector &OutAnchor) const {
    if (!SpawnGrounding.bPending) {
        return false;
    }
    OutAnchor = SpawnGrounding.Anchor;
    return true;
}

void AMythicCharacter::Restart() {
    Super::Restart();
    if (SpawnGrounding.bPending) {
        GetCharacterMovement()->StopMovementImmediately();
        GetCharacterMovement()->DisableMovement();
    }
}

void AMythicCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopWaitingForSpawnGrounding();
    Super::EndPlay(EndPlayReason);
}

void AMythicCharacter::OnRep_SpawnGrounding() {
    if (SpawnGrounding.bPending) {
        bClientSpawnGroundingConfirmed = false;
        WaitForSpawnGrounding();
    } else {
        StopWaitingForSpawnGrounding();
    }
}

void AMythicCharacter::WaitForSpawnGrounding() {
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
    GetWorldTimerManager().SetTimer(SpawnGroundingTimer, this, &ThisClass::TickSpawnGrounding, SpawnGroundingInterval, true);
}

void AMythicCharacter::StopWaitingForSpawnGrounding() {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(SpawnGroundingTimer);
    }
    if (SpawnGroundingLoadingTask) {
        SpawnGroundingLoadingTask->Unregister();
        SpawnGroundingLoadingTask = nullptr;
    }
}

bool AMythicCharacter::IsSpawnGroundStreamingReady(const FVector &Anchor) const {
    const UWorld *World = GetWorld();
    if (const UWorldPartitionSubsystem *Partition = World->GetSubsystem<UWorldPartitionSubsystem>();
        Partition && World->GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Anchor);
        Source.bUseGridLoadingRange = false;
        Source.Radius = SpawnGroundingQueryRadius;
        return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

bool AMythicCharacter::FindSafeSpawnGroundLocation(const FVector &Anchor, FVector &OutLocation) const {
    const UWorld *World = GetWorld();
    const UCapsuleComponent *Capsule = GetCapsuleComponent();
    const UCharacterMovementComponent *Movement = GetCharacterMovement();
    if (!World || !Capsule || !Movement) {
        return false;
    }
    const FVector Start = Anchor + FVector::UpVector * SpawnGroundingSweepStartHeight;
    const FVector End = Anchor - FVector::UpVector * SpawnGroundingSearchDepth;
    const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight());
    FHitResult Hit;
    if (!World->SweepSingleByObjectType(Hit, Start, End, FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldStatic), Shape,
        FCollisionQueryParams(SCENE_QUERY_STAT(MythicPlayerSpawnGround), false, this))
        || Hit.bStartPenetrating || !Movement->IsWalkable(Hit) || !Hit.Component.IsValid()
        || Hit.Component->GetCollisionResponseToChannel(Capsule->GetCollisionObjectType()) != ECR_Block) {
        return false;
    }
    OutLocation = Hit.Location + FVector::UpVector * SpawnGroundingFloorGap;
    return true;
}

bool AMythicCharacter::IsSpawnGroundLocationClear(const FVector &Location) const {
    const UCapsuleComponent *Capsule = GetCapsuleComponent();
    const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight());
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPlayerSpawnClearance), false, this);
    const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
    return !GetWorld()->OverlapBlockingTestByChannel(Location, FQuat::Identity, Capsule->GetCollisionObjectType(), Shape, Query, Responses);
}

void AMythicCharacter::TryAlternateSpawnGrounding() {
    const double Now = GetWorld()->GetTimeSeconds();
    if (SpawnGroundingAlternateChecks >= MaxSpawnGroundingAlternateChecks || Now < NextSpawnGroundingAlternateCheckAt) {
        return;
    }
    ++SpawnGroundingAlternateChecks;
    NextSpawnGroundingAlternateCheckAt = Now + SpawnGroundingAlternateInterval;

    const UCapsuleComponent *Capsule = GetCapsuleComponent();
    const float Step = Capsule->GetScaledCapsuleRadius() * 3.0f;
    const float Drop = Capsule->GetScaledCapsuleHalfHeight();
    const FVector Offsets[] = {
        FVector(0, 0, -Drop), FVector(Step, 0, -Drop), FVector(-Step, 0, -Drop),
        FVector(0, Step, -Drop), FVector(0, -Step, -Drop), FVector(0, 0, Drop),
        FVector(Step, 0, 0), FVector(-Step, 0, 0), FVector(0, Step, 0), FVector(0, -Step, 0)
    };
    for (const FVector &Offset : Offsets) {
        FVector AlternateLocation;
        if (FindSafeSpawnGroundLocation(SpawnGrounding.Anchor + Offset, AlternateLocation)
            && !AlternateLocation.Equals(SpawnGrounding.Anchor, SpawnGroundingAnchorTolerance)
            && IsSpawnGroundLocationClear(AlternateLocation)
            && IsSpawnGroundStreamingReady(AlternateLocation)
            && SetActorLocation(AlternateLocation, false, nullptr, ETeleportType::TeleportPhysics)) {
            SpawnGrounding.Anchor = GetActorLocation();
            bClientSpawnGroundingConfirmed = false;
            ForceNetUpdate();
            return;
        }
    }
}

void AMythicCharacter::TickSpawnGrounding() {
    const APlayerController *PC = Cast<APlayerController>(GetController());
    if (!SpawnGrounding.bPending || !PC) {
        return;
    }
    UCharacterMovementComponent *Movement = GetCharacterMovement();
    if (Movement->MovementMode != MOVE_None) {
        Movement->StopMovementImmediately();
        Movement->DisableMovement();
    }
    if (PC->IsLocalController() && !SpawnGroundingLoadingTask) {
        SpawnGroundingLoadingTask = ULoadingProcessTask::CreateLoadingScreenProcessTask(this, TEXT("Loading the player's spawn area"));
    }
    if (HasAuthority() && !GetActorLocation().Equals(SpawnGrounding.Anchor, SpawnGroundingAnchorTolerance)) {
        SpawnGrounding.Anchor = GetActorLocation();
        bClientSpawnGroundingConfirmed = false;
        NextSpawnGroundingAlternateCheckAt = 0.0;
        SpawnGroundingAlternateChecks = 0;
        ForceNetUpdate();
    }
    if (HasAuthority() && !bLoggedSlowSpawnGrounding && GetWorld()->GetTimeSeconds() - SpawnGroundingStartedAt >= SlowSpawnGroundingWarningSeconds) {
        UE_LOG(Myth, Warning, TEXT("SpawnGrounding: %s still waiting at %s (client ready=%d)"),
            *GetNameSafe(this), *SpawnGrounding.Anchor.ToCompactString(), bClientSpawnGroundingConfirmed);
        bLoggedSlowSpawnGrounding = true;
    }
    if ((!HasAuthority() && bClientSpawnGroundingConfirmed) || !IsSpawnGroundStreamingReady(SpawnGrounding.Anchor)) {
        return;
    }
    FVector GroundLocation;
    const bool bFoundGround = FindSafeSpawnGroundLocation(SpawnGrounding.Anchor, GroundLocation);
    if (!HasAuthority()) {
        if (bFoundGround) {
            bClientSpawnGroundingConfirmed = true;
            ServerConfirmSpawnGrounding(SpawnGrounding.Anchor);
        }
        return;
    }
    if (!bFoundGround || !IsSpawnGroundLocationClear(GroundLocation)) {
        TryAlternateSpawnGrounding();
        return;
    }
    if (!PC->IsLocalController() && !bClientSpawnGroundingConfirmed) {
        return;
    }
    SetActorLocation(GroundLocation, false, nullptr, ETeleportType::TeleportPhysics);
    if (!GetActorLocation().Equals(GroundLocation, SpawnGroundingAnchorTolerance)) {
        return;
    }
    SpawnGrounding.bPending = false;
    StopWaitingForSpawnGrounding();
    Movement->SetMovementMode(MOVE_Walking);
    ForceNetUpdate();
    UE_LOG(Myth, Log, TEXT("SpawnGrounding: %s ready at %s"), *GetNameSafe(this), *GroundLocation.ToCompactString());
}

void AMythicCharacter::ServerConfirmSpawnGrounding_Implementation(FVector_NetQuantize Anchor) {
    if (SpawnGrounding.bPending && Anchor.Equals(SpawnGrounding.Anchor, SpawnGroundingAnchorTolerance)) {
        bClientSpawnGroundingConfirmed = true;
    }
}

void AMythicCharacter::ServerSetSneaking_Implementation(bool bNewSneaking) {
    bIsSneaking = bNewSneaking;
}

float AMythicCharacter::ComputeFallDamage(float ImpactSpeed, float SafeSpeed, float DamagePerSpeed, float MaxDamage) {
    const float Excess = ImpactSpeed - SafeSpeed;
    if (Excess <= 0.0f || DamagePerSpeed <= 0.0f) {
        return 0.0f;
    }
    const float Damage = Excess * DamagePerSpeed;
    return MaxDamage > 0.0f ? FMath::Min(Damage, MaxDamage) : Damage;
}

void AMythicCharacter::Landed(const FHitResult &Hit) {
    Super::Landed(Hit);

    if (!HasAuthority()) {
        return;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    const UCharacterMovementComponent *Move = GetCharacterMovement();
    const float ImpactSpeed = Move ? FMath::Abs(Move->Velocity.Z) : 0.0f;

    float Damage = 0.0f;
    if (ASC && bEnableFallDamage && FallDamageEffect) {
        Damage = ComputeFallDamage(ImpactSpeed, SafeFallSpeed, FallDamagePerSpeed, MaxFallDamage) * ResolveFallDamageTaken(*ASC);
        if (Damage > 0.0f) {
            Damage = OnFallDamageComputed(ImpactSpeed, ModifyFallDamage(ImpactSpeed, Damage));
        }
    }
    const bool bPrevented = !ASC || ASC->HasMatchingGameplayTag(GAS_IMMUNE_FALLDAMAGE) || Damage <= 0.0f;
    OnFallDamageResolved.Broadcast(ImpactSpeed, Damage, bPrevented);
    if (bPrevented) {
        return;
    }

    FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
    Ctx.AddInstigator(this, this);
    if (FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(Ctx)) {
        MythicCtx->AddHitTag(GAS_HIT_FALL);
    }
    const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(FallDamageEffect, 1.0f, Ctx);
    if (Spec.IsValid()) {
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Damage);
        ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
    }
}

void AMythicCharacter::BeginPlay() {
    Super::BeginPlay();

    InitializeASC();
    InitializeModularBodyPresentation();
}

void AMythicCharacter::PossessedBy(AController *NewController) {
    Super::PossessedBy(NewController);

    if (Cast<APlayerController>(NewController) && GetWorld()->GetWorldPartition()) {
        BeginSpawnGrounding();
    }
    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::UnPossessed() {
    Super::UnPossessed();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnRep_Controller() {
    Super::OnRep_Controller();

    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnRep_PlayerState() {
    Super::OnRep_PlayerState();

    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnMovementModeChanged(EMovementMode PrevMovementMode, uint8 PreviousCustomMode) {
    Super::OnMovementModeChanged(PrevMovementMode, PreviousCustomMode);
    OnMythicMovementModeChange.Broadcast(PrevMovementMode, PreviousCustomMode);
}

void AMythicCharacter::SetupPlayerInputComponent(UInputComponent *PlayerInputComponent) {
    Super::SetupPlayerInputComponent(PlayerInputComponent);

    UMythicInputComponent *MythicIC = Cast<UMythicInputComponent>(PlayerInputComponent);
    if (!MythicIC) {
        UE_LOG(Myth, Error, TEXT("AMythicCharacter::SetupPlayerInputComponent: Input Component is not UMythicInputComponent. Check Project Settings."));
        return;
    }

    if (!InputConfig) {
        UE_LOG(Myth, Warning, TEXT("AMythicCharacter::SetupPlayerInputComponent: InputConfig is null."));
        return;
    }

    if (BoundAbilityInputComponent.IsValid()) BoundAbilityInputComponent->RemoveBinds(AbilityInputBindHandles);
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->ClearAbilityInput();
    BoundAbilityInputComponent=MythicIC;
    if (const auto* PC=Cast<AMythicPlayerController>(GetController()); !PC || !PC->ControlsComponent)
        MythicIC->BindAbilityActions(InputConfig, this, &ThisClass::Input_AbilityInputTagPressed, &ThisClass::Input_AbilityInputTagReleased, &ThisClass::Input_AbilityInputTagCanceled, AbilityInputBindHandles);

    UE_LOG(Myth, Log, TEXT("SetupPlayerInputComponent: Bound %d Ability Actions"), AbilityInputBindHandles.Num());
}

void AMythicCharacter::Input_AbilityInputTagCanceled(FGameplayTag InputTag) {
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->AbilityInputTagCanceled(InputTag);
}

void AMythicCharacter::Input_AbilityInputTagPressed(FGameplayTag InputTag) {
    UE_LOG(Myth, Log, TEXT("AMythicCharacter::Input_AbilityInputTagPressed: Tag=%s, Character=%s"),
           *InputTag.ToString(),
           *GetName());
    if (UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) {
        MythicASC->AbilityInputTagPressed(InputTag);
    }
    else {
        UE_LOG(Myth, Error, TEXT("  -> FAILED: No ASC found!"));
    }
}

void AMythicCharacter::Input_AbilityInputTagReleased(FGameplayTag InputTag) {
    if (UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) {
        MythicASC->AbilityInputTagReleased(InputTag);
    }
    else {
        UE_LOG(Myth, Error, TEXT("  -> FAILED: No ASC found!"));
    }
}

void AMythicCharacter::PostInitializeComponents() {
    Super::PostInitializeComponents();

    CachedInventory = FindComponentByClass<UMythicInventoryComponent>();
    CachedLife = FindComponentByClass<UMythicLifeComponent>();
}

UAbilitySystemComponent* AMythicCharacter::GetCachedASC() const {
    return GetAbilitySystemComponent();
}

UMythicInventoryComponent* AMythicCharacter::GetCachedInventory() const {
    return CachedInventory;
}

UMythicLifeComponent* AMythicCharacter::GetCachedLife() const {
    return CachedLife;
}

void AMythicCharacter::ApplyLocalEquipmentMesh(USkeletalMesh* EquipmentMesh, EInventorySlotType Slot) {
    if (!EquipmentMesh || !GetMesh()) {
        return;
    }

    RemoveLocalEquipmentMesh(Slot);

    USkeletalMeshComponent* NewMeshComp = NewObject<USkeletalMeshComponent>(this);
    if (!NewMeshComp) {
        return;
    }

    NewMeshComp->RegisterComponent();
    NewMeshComp->SetSkeletalMeshAsset(EquipmentMesh);

    if (Slot == EInventorySlotType::OffHand) {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetIncludingScale, FName("OffHandWeapon"));
    } else if (Slot == EInventorySlotType::MainHand) {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetIncludingScale, FName("Weapon"));
    } else {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::KeepRelativeTransform);
        NewMeshComp->SetLeaderPoseComponent(GetMesh());
    }

    EquippedVisualMeshes.Add(Slot, NewMeshComp);
}

void AMythicCharacter::RemoveLocalEquipmentMesh(EInventorySlotType Slot) {
    TObjectPtr<USkeletalMeshComponent> FoundMeshComp;
    if (EquippedVisualMeshes.RemoveAndCopyValue(Slot, FoundMeshComp)) {
        if (FoundMeshComp) {
            FoundMeshComp->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
            FoundMeshComp->UnregisterComponent();
            FoundMeshComp->DestroyComponent();
        }
    }
}

void AMythicCharacter::InitializeModularBodyPresentation() {
    if (!GetMesh()) return;
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    bool bHasBody=false;
    for (auto* Part:Parts) {
        if (Part==GetMesh() || !Part->ComponentHasTag(ModularBodyTag) || !Part->GetSkeletalMeshAsset()) continue;
        bHasBody=true;
        Part->bEnableUpdateRateOptimizations=false;
        // Retarget once on the body source, then copy that pose into its modular children.
        Part->AddTickPrerequisiteComponent(GetMesh());
        if (auto* PoseParent=Cast<USkeletalMeshComponent>(Part->GetAttachParent()))
            Part->AddTickPrerequisiteComponent(PoseParent);
        Part->SetTickGroup(TG_PostPhysics);
        Part->SetComponentTickEnabled(GetNetMode()!=NM_DedicatedServer);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
    }
    if (bHasBody) {
        // Copy Pose can read the driver's cached URO pose before its interpolation.
        // Keep this player-only assembly on one evaluated pose, including observer clients.
        GetMesh()->bEnableUpdateRateOptimizations=false;
        GetMesh()->SetHiddenInGame(true,false);
        GetMesh()->SetVisibility(false,false);
        GetMesh()->SetCastShadow(false);
        GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        if (GetNetMode()==NM_DedicatedServer) GetMesh()->SetDisablePostProcessBlueprint(true);
    }
    RefreshModularBodyVisibility();
}

void AMythicCharacter::RefreshModularBodyVisibility() {
    const auto* PC=Cast<APlayerController>(GetController());
    const auto* Intent=PC && PC->IsLocalController() ? PC->FindComponentByClass<UMythicAbilityIntentComponent>() : nullptr;
    const bool bHideHead=Intent && Intent->GetSelectedCameraMode().bHideOwnerHead;
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    for (auto* Part:Parts) if (Part->ComponentHasTag(ModularBodyTag))
        Part->SetOwnerNoSee(bHideHead && Part->ComponentHasTag(OwnerHeadTag));
}

void AMythicCharacter::GatherAbilityPoseMeshes(TArray<USkeletalMeshComponent*>& Out) const {
    Out.Reset();
    if (GetMesh() && GetMesh()->IsVisible() && !GetMesh()->bHiddenInGame) Out.Add(GetMesh());
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    Parts.Sort([](const USkeletalMeshComponent& A,const USkeletalMeshComponent& B) { return A.GetFName().LexicalLess(B.GetFName()); });
    for (auto* Part:Parts) if (Part->ComponentHasTag(ModularBodyTag) && Part->IsVisible() && !Part->bHiddenInGame) Out.AddUnique(Part);
    for (const auto& Pair:EquippedVisualMeshes) if (IsValid(Pair.Value) && Pair.Value->IsVisible() && !Pair.Value->bHiddenInGame) Out.AddUnique(Pair.Value);
}
