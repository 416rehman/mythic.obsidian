// Copyright Epic Games, Inc. All Rights Reserved.

#include "MythicCharacter_Player.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Settings/MythicIdentitySettings.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Input/MythicTraversalComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"

#include "MythicPlayerState.h"
#include "Mythic.h"
#include "UObject/ConstructorHelpers.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "CineCameraComponent.h"
#include "Core/CameraSystemEvaluator.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "EnhancedInputComponent.h"
#include "Materials/Material.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "MythicPlayerController.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"

AMythicCharacter_Player::AMythicCharacter_Player() {
    AppearanceRenderer=CreateDefaultSubobject<UMythicAppearanceRenderer>(TEXT("AppearanceRenderer"));
    GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);

    LifeComponent = CreateDefaultSubobject<UMythicLifeComponent>(TEXT("LifeComponent"));
    TraversalComponent=CreateDefaultSubobject<UMythicTraversalComponent>(TEXT("TraversalComponent"));
    EntityPresentationComponent =
        CreateDefaultSubobject<UMythicEntityPresentationComponent>(
            TEXT("EntityPresentationComponent"));

    bUseControllerRotationPitch = false;
    bUseControllerRotationYaw = false;
    bUseControllerRotationRoll = false;

    GetCharacterMovement()->bOrientRotationToMovement = true;
    GetCharacterMovement()->RotationRate = FRotator(0.f, 640.f, 0.f);
    GetCharacterMovement()->bConstrainToPlane = true;
    GetCharacterMovement()->bSnapToPlaneAtStart = true;
}


void AMythicCharacter_Player::PreInitializeComponents() {
    if (GetWorld()->IsGameWorld()) {
        if (auto *Camera = FindComponentByClass<UGameplayCameraComponent>(); Camera && Camera->bAutoActivate) {
            // The rig binds look input once when it starts. A replicated pawn can begin play before it has local input.
            Camera->bAutoActivate = false;
            Camera->DefaultPlayer = EAutoReceiveInput::Disabled;
            PlayerCamera = Camera;
        }
    }
    Super::PreInitializeComponents();
}

void AMythicCharacter_Player::PawnClientRestart() {
    Super::PawnClientRestart();
    InitializeASC();
    ActivatePlayerCamera(Cast<APlayerController>(GetController()), InputComponent);
}

void AMythicCharacter_Player::ActivatePlayerCamera(APlayerController* PC, UInputComponent* Input) {
    auto *Camera = PlayerCamera.Get();
    if (!Camera || !PC || !PC->GetLocalPlayer() || !Cast<UEnhancedInputComponent>(Input)) {
        return;
    }
    if (Camera->HasEvaluationContext()) {
        if (CameraInput.Get() == Input && Camera->GetEvaluationContext()->GetPlayerController() == PC) {
            return;
        }
        Camera->Deactivate();
    }
    // The rig starts from the component's rotation, which follows the seat bone during attachment.
    if (CameraViewer.Get() == PC && PC->PlayerCameraManager && !Camera->IsUsingAbsoluteRotation()) {
        RigRotation = Camera->GetRelativeRotation();
        Camera->SetUsingAbsoluteRotation(true);
        Camera->SetWorldRotation(PC->PlayerCameraManager->GetCameraRotation());
    }
    CameraViewer = PC;
    Camera->ActivateCameraForPlayerController(PC, false);
    // Reactivation reuses the output that Deactivate switched off. CalcCamera only sees active cameras.
    if (auto* Output = Camera->GetOutputCameraComponent()) Output->Activate();
    CameraInput = Input;
}

void AMythicCharacter_Player::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) {
    Super::CalcCamera(DeltaTime, OutResult);
    if (!RigRotation || !PlayerCamera.IsValid()) return;
    auto* Camera = PlayerCamera.Get();
    const auto Evaluator = Camera->GetCameraSystemEvaluator();
    if (!Evaluator || !Evaluator->GetEvaluatedResult().bIsValid) return;
    Camera->SetUsingAbsoluteRotation(false);
    Camera->SetRelativeRotation(*RigRotation);
    RigRotation.Reset();
}

void AMythicCharacter_Player::NotifyControllerChanged() {
    if (auto *Camera = PlayerCamera.Get(); Camera && Camera->HasEvaluationContext()) {
        const auto* Viewer = Camera->GetEvaluationContext()->GetPlayerController();
        const auto* Seat = Viewer ? Viewer->GetPawn<AMythicRiddenPawn>() : nullptr;
        // The client's old controller can clear after the seat has already taken the camera.
        if (!Viewer || (Viewer != GetController() && (!Seat || Seat->GetOccupant().Rider != this))) {
            Camera->Deactivate();
            CameraInput.Reset();
        }
    }
    if (!GetController()) InterruptWeapon();
    Super::NotifyControllerChanged();
}

void AMythicCharacter_Player::InitializeASC() {
    if (bInitializingASC) return;
    TGuardValue<bool> InitializingGuard(bInitializingASC, true);
    if (AppearanceRenderer) AppearanceRenderer->RefreshBinding();
    auto *State = GetPlayerState<AMythicPlayerState>();
    if (!State) {
        if (const AController *Ctrl = GetController()) {
            State = Ctrl->GetPlayerState<AMythicPlayerState>();
        }
    }
    UAbilitySystemComponent *ResolvedASC = State ? State->GetAbilitySystemComponent() : nullptr;
    if (!ResolvedASC) {
        if (const auto *Interface = Cast<IAbilitySystemInterface>(GetController())) {
            ResolvedASC = Interface->GetAbilitySystemComponent();
        }
    }
    if (!ResolvedASC && ASC_Ref && ASC_Ref->GetAvatarActor() == this) {
        ResolvedASC = ASC_Ref;
    }
    if (!State && ResolvedASC) {
        State = Cast<AMythicPlayerState>(ResolvedASC->GetOwnerActor());
    }
    AActor *OwnerActor = State ? static_cast<AActor *>(State) : (ResolvedASC ? ResolvedASC->GetOwnerActor() : nullptr);
    if (!OwnerActor || !ResolvedASC || !ResolvedASC->HasBeenInitialized()) return;
    ASC_Ref = ResolvedASC;
    const bool bMatchesActorInfo = ASC_Ref->AbilityActorInfo.IsValid()
        && ASC_Ref->GetOwnerActor() == OwnerActor
        && ASC_Ref->GetAvatarActor() == this
        && ASC_Ref->AbilityActorInfo->PlayerController.Get() == Cast<APlayerController>(GetController());
    if (HasAuthority() || !bMatchesActorInfo) {
        ASC_Ref->InitAbilityActorInfo(OwnerActor, this);
    }
    if (LifeComponent && !LifeComponent->IsInitialized()) LifeComponent->InitializeWithAbilitySystem(ASC_Ref);
    if (HasAuthority()) {
        // Saved effects resume on the character's Mass record, so the record comes first.
        TryActivateEntityPresentation();
        auto *Game = GetGameInstance();
        const auto *Saves = Game ? Game->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr;
        if (State && Saves && Saves->IsCharacterLoadedBy(State->GetPersistentCharacterId(), State)) {
            auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
            if (Living && !Living->RestorePlayerCondition(*State)) return;
        }
        if (EntityPresentationComponent) EntityPresentationComponent->AuthorityBindAbilitySystem(ASC_Ref);
    }
    if (TraversalComponent) TraversalComponent->InitializeAbilitySystem(Cast<UMythicAbilitySystemComponent>(ASC_Ref));
}

void AMythicCharacter_Player::NotifyAbilitySystemActorInfo(UAbilitySystemComponent *InASC) {
    if (!InASC || InASC->GetAvatarActor() != this) return;
    if (!ASC_Ref || ASC_Ref->GetAvatarActor() != this) ASC_Ref = InASC;
    InitializeASC();
}

void AMythicCharacter_Player::BeginPlay() {
    Super::BeginPlay();
    if (EntityPresentationComponent) {
        EntityPresentationComponent->SetPresentationAnchor(
            GetRootComponent(), FVector(0.0f, 0.0f, 125.0f));
    }
    if (HasAuthority() && LifeComponent && !bBoundLifePresentation) {
        LifeComponent->OnDowned.AddDynamic(
            this, &ThisClass::HandlePlayerDowned);
        LifeComponent->OnRevived.AddDynamic(
            this, &ThisClass::HandlePlayerRevived);
        LifeComponent->OnDeath.AddDynamic(
            this, &ThisClass::HandlePlayerDeath);
        bBoundLifePresentation = true;
    }
    BindPersistentEntityIdentity();
    TryActivateEntityPresentation();
}

void AMythicCharacter_Player::EndPlay(
    const EEndPlayReason::Type EndPlayReason) {
    InterruptWeapon();
    UnbindPersistentEntityIdentity();
    if (LifeComponent && bBoundLifePresentation) {
        LifeComponent->OnDowned.RemoveDynamic(
            this, &ThisClass::HandlePlayerDowned);
        LifeComponent->OnRevived.RemoveDynamic(
            this, &ThisClass::HandlePlayerRevived);
        LifeComponent->OnDeath.RemoveDynamic(
            this, &ThisClass::HandlePlayerDeath);
        bBoundLifePresentation = false;
    }
    if (HasAuthority() && EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
    }
    Super::EndPlay(EndPlayReason);
}

void AMythicCharacter_Player::PossessedBy(AController *NewController) {
    Super::PossessedBy(NewController);
    BindPersistentEntityIdentity();
    TryActivateEntityPresentation();
}

void AMythicCharacter_Player::UnPossessed() {
    InterruptWeapon();
    if (HasAuthority() && LifeComponent && LifeComponent->IsDead()) {
        UnbindPersistentEntityIdentity();
        if (EntityPresentationComponent) EntityPresentationComponent->AuthorityDeactivateEmbodiment();
        LifeComponent->UninitializeFromAbilitySystem();
        ASC_Ref = nullptr;
        SetActorHiddenInGame(true);
        SetActorEnableCollision(false);
    }
    Super::UnPossessed();
}

void AMythicCharacter_Player::OnRep_PlayerState() {
    Super::OnRep_PlayerState();
    if (EntityPresentationComponent) {
        EntityPresentationComponent->SetPresentationAnchor(
            GetRootComponent(), FVector(0.0f, 0.0f, 125.0f));
    }
}

UAbilitySystemComponent *AMythicCharacter_Player::GetAbilitySystemComponent() const {
    return this->ASC_Ref;
}

void AMythicCharacter_Player::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(AMythicCharacter_Player, ASC_Ref);
    DOREPLIFETIME(AMythicCharacter_Player, SwingPlayback);
}

void AMythicCharacter_Player::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AMythicPlayerController *ReviverPC = Cast<AMythicPlayerController>(Interactor);
    if (!ReviverPC) {
        return;
    }
    if (HasAuthority()) {
        if (!LifeComponent) {
            return;
        }
        bool bReviverDowned = false;
        if (const APawn *ReviverPawn = ReviverPC->GetPawn()) {
            if (const UMythicLifeComponent *ReviverLife = UMythicLifeComponent::FindHealthComponent(ReviverPawn)) {
                bReviverDowned = ReviverLife->IsDowned();
            }
        }
        if (UMythicLifeComponent::CanReviveTarget(LifeComponent->IsDowned(), bReviverDowned)) {
            LifeComponent->ServerBeginReviveChannel(ReviverPC->GetPawn());
        }
        return;
    }
    if (ReviverPC->IsLocalController()) {
        ReviverPC->ServerInteractPrimary(this);
    }
}

void AMythicCharacter_Player::OnSecondaryInteract_Implementation(AActor *Interactor) {
}

USceneComponent *AMythicCharacter_Player::GetWidgetAttachmentComponent_Implementation() const {
    return GetRootComponent();
}

bool AMythicCharacter_Player::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    if (!LifeComponent || !LifeComponent->IsDowned()) {
        return false;
    }
    OutInteractionData.PrimaryAction = ReviveAction;
    return true;
}

void AMythicCharacter_Player::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicCharacter_Player::OnUnfocused_Implementation(AActor *Interactor) {
}

UMythicEntityPresentationComponent *
AMythicCharacter_Player::GetEntityPresentationComponent_Implementation() const {
    return EntityPresentationComponent;
}

void AMythicCharacter_Player::GatherContextActions_Implementation(
    AController *RequestingController, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer> &OutOffers) const {
    if (!HasAuthority() || !EntityPresentationComponent->RepresentsInstance(Subject) || !ReviveContextActionDefinition
        || !LifeComponent || !LifeComponent->IsDowned()) {
        return;
    }

    FMythicContextActionOffer Offer;
    Offer.Definition = ReviveContextActionDefinition;
    Offer.SourceRevision = static_cast<int64>(ContextActionRevision);
    FGameplayTag FailureReason;
    Offer.Availability = ValidateReviveContextAction(
        RequestingController, Subject,
        ReviveContextActionDefinition->ActionTag,
        Offer.SourceRevision, FailureReason)
        ? EMythicContextActionAvailability::Available
        : EMythicContextActionAvailability::UnavailableWithReason;
    Offer.UnavailableReasonTag = FailureReason;
    OutOffers.Add(MoveTemp(Offer));
}

bool AMythicCharacter_Player::CanExecuteContextAction_Implementation(
    AController *RequestingController, FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) const {
    return ValidateReviveContextAction(
        RequestingController, Subject, ActionTag,
        ObservedOfferRevision, OutFailureReason);
}

bool AMythicCharacter_Player::ExecuteContextAction_Implementation(
    AController *RequestingController, FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) {
    if (!ValidateReviveContextAction(
            RequestingController, Subject, ActionTag,
            ObservedOfferRevision, OutFailureReason)) {
        return false;
    }

    APawn *ReviverPawn = RequestingController
        ? RequestingController->GetPawn() : nullptr;
    if (!ReviverPawn || !LifeComponent) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }
    LifeComponent->ServerBeginReviveChannel(ReviverPawn);
    OutFailureReason = FGameplayTag();
    return true;
}

void AMythicCharacter_Player::BindPersistentEntityIdentity() {
    if (!HasAuthority()) {
        return;
    }
    AMythicPlayerState *MythicPS =
        GetPlayerState<AMythicPlayerState>();
    if (BoundIdentityPlayerState.Get() == MythicPS) {
        return;
    }
    UnbindPersistentEntityIdentity();
    BoundIdentityPlayerState = MythicPS;
    if (!MythicPS || MythicPS->GetPersistentEntityId().IsValid()) {
        return;
    }
    PersistentEntityIdentityReadyHandle =
        MythicPS->OnPersistentEntityIdentityReady().AddUObject(
            this, &ThisClass::HandlePersistentEntityIdentityReady);

    // Without an identity TryActivateEntityPresentation never activates this pawn. Binding runs once per player state,
    // so this reports each such pawn once; a load still pending reports its own failure through the game mode.
    const UGameInstance *GameInstance = GetGameInstance();
    const UMythicSaveGameSubsystem *SaveSystem = GameInstance
        ? GameInstance->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr;
    if (!SaveSystem || !SaveSystem->IsCharacterLoadPending(MythicPS)) {
        UE_LOG(Myth, Error,
               TEXT("%s has no character identity and none is loading. NPCs and encounters will ignore it."),
               *GetName());
    }
}

void AMythicCharacter_Player::UnbindPersistentEntityIdentity() {
    if (AMythicPlayerState *MythicPS = BoundIdentityPlayerState.Get();
        MythicPS && PersistentEntityIdentityReadyHandle.IsValid()) {
        MythicPS->OnPersistentEntityIdentityReady().Remove(
            PersistentEntityIdentityReadyHandle);
    }
    PersistentEntityIdentityReadyHandle.Reset();
    BoundIdentityPlayerState.Reset();
}

void AMythicCharacter_Player::TryActivateEntityPresentation() {
    if (!HasAuthority() || !EntityPresentationComponent) {
        return;
    }
    AMythicPlayerState *MythicPS =
        GetPlayerState<AMythicPlayerState>();
    if (!MythicPS) {
        return;
    }
    const FMythicEntityId &EntityId = MythicPS->GetPersistentEntityId();
    if (!EntityId.IsValid()
        || EntityId.GetDomain() != EMythicEntityDomain::PlayerCharacter) {
        return;
    }
    if (EntityPresentationComponent->GetAuthorityEntityId() == EntityId
        && EntityPresentationComponent->GetPublicIdentitySnapshot().IsActive()) {
        EntityPresentationComponent->AuthorityBindAbilitySystem(
            GetAbilitySystemComponent());
        return;
    }

    FMythicPublicIdentitySnapshot SafeIdentity;
    SafeIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindPlayer;
    if (!EntityPresentationComponent->AuthorityPrepareEmbodiment(
            EntityId, SafeIdentity, UMythicIdentitySettings::Get().RoleKind)) {
        return;
    }
    EntityPresentationComponent->AuthorityBindAbilitySystem(
        GetAbilitySystemComponent());
    if (!EntityPresentationComponent->AuthorityActivateEmbodiment()) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
        return;
    }

    if (LifeComponent && LifeComponent->IsDead()) {
        EntityPresentationComponent->SetObservableFact(
            MythicEntityPresentationTags::ObservableSlotLifeState,
            MythicEntityPresentationTags::ObservableLifeDead,
            FMythicPresentationHandle());
    } else if (LifeComponent && LifeComponent->IsDowned()) {
        EntityPresentationComponent->SetObservableFact(
            MythicEntityPresentationTags::ObservableSlotLifeState,
            MythicEntityPresentationTags::ObservableLifeDowned,
            FMythicPresentationHandle());
    }
}

void AMythicCharacter_Player::AdvanceContextActionRevision() {
    ++ContextActionRevision;
    if (ContextActionRevision == 0) {
        ContextActionRevision = 1;
    }
}

bool AMythicCharacter_Player::ValidateReviveContextAction(
    AController *RequestingController, FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) const {
    OutFailureReason = FGameplayTag();
    if (!HasAuthority() || !EntityPresentationComponent->RepresentsInstance(Subject) || !ReviveContextActionDefinition
        || !ReviveContextActionDefinition->ActionTag.IsValid()
        || ActionTag != ReviveContextActionDefinition->ActionTag) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }
    if (ObservedOfferRevision < 0
        || ObservedOfferRevision > static_cast<int64>(MAX_uint32)
        || static_cast<uint32>(ObservedOfferRevision)
               != ContextActionRevision) {
        OutFailureReason = CONTEXT_ACTION_REASON_STALE;
        return false;
    }
    if (!LifeComponent || !LifeComponent->IsDowned()) {
        OutFailureReason = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }

    APawn *ReviverPawn = RequestingController
        ? RequestingController->GetPawn() : nullptr;
    if (!ReviverPawn || ReviverPawn == this) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }
    const UMythicLifeComponent *ReviverLife =
        UMythicLifeComponent::FindHealthComponent(ReviverPawn);
    if (ReviverLife && ReviverLife->IsDowned()) {
        OutFailureReason = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    return true;
}

void AMythicCharacter_Player::HandlePlayerDowned(AActor *DownedActor) {
    if (!HasAuthority() || DownedActor != this) {
        return;
    }
    InterruptWeapon();
    AdvanceContextActionRevision();
    if (EntityPresentationComponent) {
        EntityPresentationComponent->SetObservableFact(
            MythicEntityPresentationTags::ObservableSlotLifeState,
            MythicEntityPresentationTags::ObservableLifeDowned,
            FMythicPresentationHandle());
    }
}

void AMythicCharacter_Player::HandlePlayerRevived(AActor *RevivedActor) {
    if (!HasAuthority() || RevivedActor != this) {
        return;
    }
    AdvanceContextActionRevision();
    if (EntityPresentationComponent) {
        EntityPresentationComponent->ClearObservableFact(
            MythicEntityPresentationTags::ObservableSlotLifeState);
    }
}

void AMythicCharacter_Player::HandlePlayerDeath(AActor *DeadActor) {
    if (!HasAuthority() || DeadActor != this) {
        return;
    }
    InterruptWeapon();
    AdvanceContextActionRevision();
    if (EntityPresentationComponent) {
        EntityPresentationComponent->SetObservableFact(
            MythicEntityPresentationTags::ObservableSlotLifeState,
            MythicEntityPresentationTags::ObservableLifeDead,
            FMythicPresentationHandle());
    }
}

void AMythicCharacter_Player::HandlePersistentEntityIdentityReady(
    const FMythicEntityId &EntityId) {
    const AMythicPlayerState *MythicPS =
        BoundIdentityPlayerState.Get();
    if (!MythicPS || MythicPS->GetPersistentEntityId() != EntityId) {
        return;
    }
    TryActivateEntityPresentation();
}
