#include "MythicPlayerController.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Engine/World.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicQuickUseComponent.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/MeshComponent.h"
#include "Components/Navigation/MythicNavigationComponent.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Core/CameraOperation.h"
#include "Core/CameraSystemEvaluator.h"
#include "GameFramework/IGameplayCameraSystemHost.h"
#include "Player/MythicPlayerCameraManager.h"
#include "Misc/ScopeExit.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Framework/Application/SlateApplication.h"

#include "Mythic.h"
#include "MythicPlayerState.h"
#include "Player/MythicCharacter_Player.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicLocalPlayer.h"
#include "TimerManager.h"
#include "GameModes/MythicCheatManager.h"
#include "GameModes/MythicTags_Session.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicReplicationSettings.h"
#include "Settings/MythicSessionSettings.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"

#include "EngineUtils.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Conversion/MythicConversionStation.h"
#include "Itemization/Conversion/ConversionStationComponent.h"
#include "Itemization/MythicTags_Conversion.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "World/Death/MythicCorpse.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Trading/MythicPlayerStall.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Itemization/Inventory/MythicTrade.h"
#include "Itemization/Inventory/MythicLootFilter.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Proficiency/ProficiencyComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "Proficiency/ProficiencyDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Objectives/MythicObjectiveEvents.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "UI/MythicDamageNumberSubsystem.h"
#include "UI/MythicHUDLayout.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/Inventory/MythicCorpseLootWidget.h"
#include "PrimaryGameLayout.h"
#include "UObject/UObjectIterator.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicGift.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Player/FastTravel/MythicFastTravelRules.h"
#include "Itemization/Inventory/MythicEncumbrance.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StreamableManager.h"
#include "GameFramework/GameStateBase.h"
#include "Interaction/IMythicInteractable.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicContextActionProjectionPolicy.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/EnvironmentController/MythicEnvironmentHazardComponent.h"
#include "World/LivingWorld/Chronicle/MythicChronicleRelayComponent.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "AI/NPCs/MythicRecruitRules.h"
#include "AbilitySystemGlobals.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Player/MythicFactionStandingComponent.h"
#include "World/Harvesting/MythicHarvestFocusComponent.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicMassHumanoidView.h"
#include "UI/MythicUIStyle.h"
#include "UObject/ObjectKey.h"

namespace {
// Local input on a listen host can overlap a Mass phase. Validate the whole request at flush.
template <typename Request>
bool DeferDuringSimulation(AMythicPlayerController& Controller, Request Submit) {
    auto* Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(Controller.GetWorld());
    if (!Mass || !Mass->GetEntityManager().RequiresDeferredCommands()) return false;
    Mass->GetMutableEntityManager().Defer().PushCommand<FMassDeferredCreateCommand>(
        [Owner = MakeWeakObjectPtr(&Controller), Body = MakeWeakObjectPtr(Controller.GetPawn()), Submit](FMassEntityManager& Manager) {
            auto* Player = Owner.Get();
            const auto* World = Manager.GetWorld();
            if (World && Player && Body.IsValid() && Player->GetPawn() == Body.Get()
                && World == Player->GetWorld() && !World->bIsTearingDown) {
                Submit(*Player);
            }
        });
    return true;
}

FName MythicRarityTagName(EItemRarity Rarity) {
    switch (Rarity) {
    case EItemRarity::Rare:      return FName(TEXT("Itemization.Rarity.Rare"));
    case EItemRarity::Epic:      return FName(TEXT("Itemization.Rarity.Epic"));
    case EItemRarity::Legendary: return FName(TEXT("Itemization.Rarity.Legendary"));
    case EItemRarity::Mythic:    return FName(TEXT("Itemization.Rarity.Mythic"));
    case EItemRarity::Common:
    default:                     return FName(TEXT("Itemization.Rarity.Common"));
    }
}

void MythicStampItemIdentity(FGameplayEventData &Payload, const UItemDefinition *ItemDef) {
    if (!ItemDef) {
        return;
    }
    if (ItemDef->ItemType.IsValid()) {
        Payload.TargetTags.AddTag(ItemDef->ItemType);
    }
    Payload.TargetTags.AddTag(FGameplayTag::RequestGameplayTag(MythicRarityTagName(ItemDef->Rarity)));
    if (const UYieldQualityFragment *Q =
            UItemDefinition::GetFragment<UYieldQualityFragment>(const_cast<UItemDefinition *>(ItemDef))) {
        if (const FGameplayTag QT = Q->GetQualityTag(); QT.IsValid()) {
            Payload.TargetTags.AddTag(QT);
        }
    }
}

FGameplayTag MythicSanitizeContextActionFailure(const FGameplayTag Candidate) {
    return Candidate.IsValid()
               && Candidate.MatchesTag(CONTEXT_ACTION_REASON_ROOT)
               && !Candidate.MatchesTagExact(CONTEXT_ACTION_REASON_ROOT)
           ? Candidate
           : CONTEXT_ACTION_REASON_UNAVAILABLE;
}

FText MythicDescribeContextActionFailure(const FGameplayTag Reason) {
    if (Reason == CONTEXT_ACTION_REASON_INVENTORY_FULL) {
        return NSLOCTEXT("MythicInventory", "PickupInventoryFull", "Inventory is full");
    }
    if (Reason == CONTEXT_ACTION_REASON_OUT_OF_RANGE) {
        return NSLOCTEXT("MythicContextActions", "OutOfRange", "Move closer");
    }
    if (Reason == CONTEXT_ACTION_REASON_OBSTRUCTED) {
        return NSLOCTEXT("MythicContextActions", "Obstructed", "Something is in the way");
    }
    if (Reason == CONTEXT_ACTION_REASON_NOT_FOCUSED) {
        return NSLOCTEXT("MythicContextActions", "NotFocused", "Face the target");
    }
    return NSLOCTEXT("MythicContextActions", "Unavailable", "Action unavailable");
}

bool MythicValidateContextActionSpatialRules(AMythicPlayerController *Controller,
                                             UObject *Subject,
                                             const FVector SubjectLocation,
                                             const UMythicContextActionDefinition &Definition,
                                             const FMythicContextActionProjectionRuntimePolicy &Policy,
                                             FGameplayTag &OutFailureReason) {
    APawn *ViewerPawn = Controller ? Controller->GetPawn() : nullptr;
    UWorld *World = Controller ? Controller->GetWorld() : nullptr;
    if (!Controller || !ViewerPawn || !World || !IsValid(Subject) || !Policy.bValid
        || SubjectLocation.ContainsNaN()) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }

    FVector ViewLocation;
    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);

    if (Definition.FocusPolicy == EMythicContextActionFocusPolicy::LockedSubject) {
        // A remote client's local lock state is never trusted; wire a server-owned combat lock before enabling this policy.
        OutFailureReason = CONTEXT_ACTION_REASON_NOT_FOCUSED;
        return false;
    }
    if (Definition.FocusPolicy == EMythicContextActionFocusPolicy::FocusedSubject
        || Definition.FocusPolicy == EMythicContextActionFocusPolicy::FocusedOrLockedSubject) {
        const FVector DirectionToSubject = (SubjectLocation - ViewLocation).GetSafeNormal();
        const float MinimumFocusDot =
            FMath::Cos(FMath::DegreesToRadians(Definition.MaximumFocusAngleDegrees));
        if (DirectionToSubject.IsNearlyZero()
            || FVector::DotProduct(ViewRotation.Vector(), DirectionToSubject) < MinimumFocusDot) {
            OutFailureReason = CONTEXT_ACTION_REASON_NOT_FOCUSED;
            return false;
        }
    }

    if (Definition.RangePolicy == EMythicContextActionRangePolicy::DefinitionRange) {
        if (!FMath::IsFinite(Definition.MaximumRangeCentimeters)
            || Definition.MaximumRangeCentimeters <= 0.0f
            || FVector::DistSquared(ViewerPawn->GetActorLocation(), SubjectLocation)
                   > FMath::Square(Definition.MaximumRangeCentimeters)) {
            OutFailureReason = CONTEXT_ACTION_REASON_OUT_OF_RANGE;
            return false;
        }
    }

    if (Definition.LineOfSightPolicy != EMythicContextActionLineOfSightPolicy::NotRequired) {
        FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MythicContextActionLineOfSight),
                                          Policy.bTraceComplex, ViewerPawn);
        QueryParams.AddIgnoredActor(ViewerPawn);
        QueryParams.AddIgnoredActor(Controller);
        if (const auto *Actor = Cast<AActor>(Subject)) QueryParams.AddIgnoredActor(Actor);
        const FVector TraceStart =
            Definition.LineOfSightPolicy
                    == EMythicContextActionLineOfSightPolicy::ViewerPawnToSubject
                ? ViewerPawn->GetActorLocation()
                : ViewLocation;
        if (World->LineTraceTestByChannel(
                TraceStart, SubjectLocation,
                Policy.DiscoveryTraceChannel, QueryParams)) {
            OutFailureReason = CONTEXT_ACTION_REASON_OBSTRUCTED;
            return false;
        }
    }

    return true;
}

bool MythicValidateContextActionDiscovery(
    AMythicPlayerController *Controller, UObject *Subject,
    const FVector SubjectLocation,
    const FMythicContextActionProjectionRuntimePolicy &Policy,
    FVector &OutViewLocation, FVector &OutViewForward,
    float &OutDistanceSquared, FGameplayTag &OutFailureReason) {
    OutViewLocation = FVector::ZeroVector;
    OutViewForward = FVector::ForwardVector;
    OutDistanceSquared = 0.0f;
    OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;

    APawn *ViewerPawn = Controller ? Controller->GetPawn() : nullptr;
    UWorld *World = Controller ? Controller->GetWorld() : nullptr;
    if (!Controller || !ViewerPawn || !World || !IsValid(Subject) || !Policy.bValid
        || Subject->GetWorld() != World || SubjectLocation.ContainsNaN()) {
        return false;
    }

    OutDistanceSquared = FVector::DistSquared(
        ViewerPawn->GetActorLocation(), SubjectLocation);
    if (OutDistanceSquared
        > FMath::Square(Policy.MaximumDiscoveryRangeCentimeters)) {
        OutFailureReason = CONTEXT_ACTION_REASON_OUT_OF_RANGE;
        return false;
    }

    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(OutViewLocation, ViewRotation);
    if (OutViewLocation.ContainsNaN() || ViewRotation.ContainsNaN()) {
        return false;
    }
    OutViewForward = ViewRotation.Vector();

    FCollisionQueryParams QueryParams(
        SCENE_QUERY_STAT(MythicContextActionDiscoveryLineOfSight),
        Policy.bTraceComplex, ViewerPawn);
    QueryParams.AddIgnoredActor(ViewerPawn);
    QueryParams.AddIgnoredActor(Controller);
    if (const auto *Actor = Cast<AActor>(Subject)) QueryParams.AddIgnoredActor(Actor);
    if (World->LineTraceTestByChannel(
            OutViewLocation, SubjectLocation,
            Policy.DiscoveryTraceChannel, QueryParams)) {
        OutFailureReason = CONTEXT_ACTION_REASON_OBSTRUCTED;
        return false;
    }
    OutFailureReason = FGameplayTag();
    return true;
}

bool MythicPrepareProjectedContextActionOffer(
    const FMythicContextActionOffer &SourceOffer,
    const FVector ViewerLocation, const FVector ViewForward,
    const FVector SubjectLocation, const float SubjectDistanceSquared,
    FMythicContextActionOffer &OutOffer) {
    OutOffer = SourceOffer;
    const UMythicContextActionDefinition *Definition = SourceOffer.Definition;
    if (!IsValid(Definition)) {
        return false;
    }

    if (Definition->FocusPolicy == EMythicContextActionFocusPolicy::LockedSubject) {
        // Server-owned combat lock integration is required before LockedSubject definitions may project.
        return false;
    }
    if (Definition->FocusPolicy == EMythicContextActionFocusPolicy::FocusedSubject
        || Definition->FocusPolicy == EMythicContextActionFocusPolicy::FocusedOrLockedSubject) {
        if (!FMath::IsFinite(Definition->MaximumFocusAngleDegrees)
            || Definition->MaximumFocusAngleDegrees <= 0.0f
            || Definition->MaximumFocusAngleDegrees > 90.0f) {
            return false;
        }
        const FVector DirectionToSubject =
            (SubjectLocation - ViewerLocation).GetSafeNormal();
        const float MinimumFocusDot = FMath::Cos(FMath::DegreesToRadians(
            Definition->MaximumFocusAngleDegrees));
        if (DirectionToSubject.IsNearlyZero()
            || FVector::DotProduct(ViewForward, DirectionToSubject)
                   < MinimumFocusDot) {
            return false;
        }
    }

    if (Definition->RangePolicy == EMythicContextActionRangePolicy::DefinitionRange
        && (!FMath::IsFinite(Definition->MaximumRangeCentimeters)
            || Definition->MaximumRangeCentimeters <= 0.0f
            || SubjectDistanceSquared
                   > FMath::Square(Definition->MaximumRangeCentimeters))) {
        if (!Definition->bExplainWhenUnavailable) {
            return false;
        }
        OutOffer.Availability =
            EMythicContextActionAvailability::UnavailableWithReason;
        OutOffer.UnavailableReasonTag = CONTEXT_ACTION_REASON_OUT_OF_RANGE;
    }
    return true;
}

bool MythicValidateFocusedCombatPresentation(
    AMythicPlayerController *Controller, AActor *Subject,
    const FVector SubjectAnchor,
    const FMythicCombatPresentationProjectionPolicy &Policy) {
    APawn *ViewerPawn = Controller ? Controller->GetPawn() : nullptr;
    UWorld *World = Controller ? Controller->GetWorld() : nullptr;
    if (!Controller || !ViewerPawn || !World || !IsValid(Subject)
        || Subject == ViewerPawn || Subject->GetWorld() != World
        || SubjectAnchor.ContainsNaN() || !Policy.IsValid()) {
        return false;
    }

    FVector ViewLocation;
    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
    if (ViewLocation.ContainsNaN() || ViewRotation.ContainsNaN()) {
        return false;
    }
    const FVector ToSubject = SubjectAnchor - ViewLocation;
    const FVector DirectionToSubject = ToSubject.GetSafeNormal();
    const float ViewDot = DirectionToSubject.IsNearlyZero()
        ? 1.0f : FVector::DotProduct(ViewRotation.Vector(), DirectionToSubject);
    const float DistanceSquared = FVector::DistSquared(
        ViewerPawn->GetActorLocation(), SubjectAnchor);

    FCollisionQueryParams QueryParams(
        SCENE_QUERY_STAT(MythicFocusedCombatPresentationLineOfSight),
        Policy.bTraceComplex, ViewerPawn);
    QueryParams.AddIgnoredActor(ViewerPawn);
    QueryParams.AddIgnoredActor(Controller);
    QueryParams.AddIgnoredActor(Subject);
    const bool bAnchorVisible = !World->LineTraceTestByChannel(
        ViewLocation, SubjectAnchor, Policy.LineOfSightTraceChannel,
        QueryParams);
    FVector SubjectBoundsOrigin = SubjectAnchor;
    FVector SubjectBoundsExtent = FVector::ZeroVector;
    Subject->GetActorBounds(false, SubjectBoundsOrigin, SubjectBoundsExtent);
    const FVector SubjectTorso = SubjectBoundsOrigin
        + FVector(0.0, 0.0, SubjectBoundsExtent.Z * 0.20);
    const bool bTorsoSampleValid = !SubjectTorso.ContainsNaN();
    const bool bTorsoVisible = bTorsoSampleValid
        && !World->LineTraceTestByChannel(
            ViewLocation, SubjectTorso,
            Policy.LineOfSightTraceChannel, QueryParams);
    const bool bHasLineOfSight = bAnchorVisible || bTorsoVisible;
    return FMythicCombatPresentationProjectionRules::IsSpatiallyEligible(
        DistanceSquared, ViewDot, bHasLineOfSight, Policy);
}

/** Outlives every world, as the reason has to: it is heard in the world being left and shown in the next one. */
TMap<TObjectKey<ULocalPlayer>, FText> &DisconnectReasons() {
    static TMap<TObjectKey<ULocalPlayer>, FText> Reasons;
    return Reasons;
}
}


AMythicPlayerController::AMythicPlayerController() {
    CreateDefaultSubobject<UMythicMassWildlifeView>(TEXT("MassWildlifeView"));
    MassHumanoidView = CreateDefaultSubobject<UMythicMassHumanoidView>(TEXT("MassHumanoidView"));
    ControlsComponent=CreateDefaultSubobject<UMythicControlsComponent>(TEXT("CombatControls"));
    CreateDefaultSubobject<UMythicQuickUseComponent>(TEXT("QuickUseItems"));
    CreateDefaultSubobject<UMythicCombatUtilityComponent>(TEXT("CombatUtility"));

    bShowMouseCursor = true;
    DefaultMouseCursor = EMouseCursor::Default;
    bReplicateUsingRegisteredSubObjectList = true;

    CheatClass = UMythicCheatManager::StaticClass();
    PlayerCameraManagerClass = AMythicPlayerCameraManager::StaticClass();

    ProficiencyComponent = CreateDefaultSubobject<UProficiencyComponent>(TEXT("ProficiencyComponent"));
    ProficiencyComponent->SetIsReplicated(true);

    InventoryComponent = CreateDefaultSubobject<UMythicInventoryComponent>(TEXT("InventoryComponent"));
    InventoryComponent->SetIsReplicated(true);

    ObjectiveTracker = CreateDefaultSubobject<UObjectiveTracker>(TEXT("ObjectiveTracker"));
    ObjectiveTracker->SetIsReplicated(true);

    EnvironmentHazard = CreateDefaultSubobject<UMythicEnvironmentHazardComponent>(TEXT("EnvironmentHazard"));

    ChronicleRelay = CreateDefaultSubobject<UMythicChronicleRelayComponent>(TEXT("ChronicleRelay"));

    HarvestFocusComponent = CreateDefaultSubobject<UMythicHarvestFocusComponent>(TEXT("HarvestFocusComponent"));
    AbilityIntentComponent = CreateDefaultSubobject<UMythicAbilityIntentComponent>(TEXT("AbilityIntentComponent"));
}


UAbilitySystemComponent *AMythicPlayerController::GetAbilitySystemComponent() const {
    auto PS = GetPlayerState<AMythicPlayerState>();
    return PS ? PS->GetAbilitySystemComponent() : nullptr;
}

TArray<UMythicInventoryComponent *> AMythicPlayerController::GetAllInventoryComponents() const {
    const auto View = GetInventoryView();
    return TArray<UMythicInventoryComponent *>(View.GetData(), View.Num());
}

TConstArrayView<UMythicInventoryComponent *> AMythicPlayerController::GetInventoryView() const {
    return {&InventoryComponent, InventoryComponent ? 1 : 0};
}

UAbilitySystemComponent *AMythicPlayerController::GetSchematicsASC() const {
    return this->GetAbilitySystemComponent();
}

UMythicInventoryComponent *AMythicPlayerController::GetInventoryForItemType(const FGameplayTag &ItemType) const {
    return IInventoryProviderInterface::GetInventoryForItemType(ItemType);
}

void AMythicPlayerController::ServerCallMount_Implementation() {
    auto* Rider = GetPawn<AMythicCharacter_Player>();
    auto* State = GetPlayerState<AMythicPlayerState>();
    auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Domestic = Living ? Living->GetDomesticPopulation() : nullptr;
    if (!Rider || !State || !Domestic) return;
    if (!AMythicRiddenPawn::CanRide(*Rider) || !Domestic->CallMount(State->GetPersistentEntityId(), *Rider)) {
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Warning;
        Notice.Text = Domestic->SelectedMount(State->GetPersistentEntityId()).IsValid()
            ? NSLOCTEXT("Mount", "Unavailable", "Your mount cannot come any closer right now.")
            : NSLOCTEXT("Mount", "Unclaimed", "Mount a trained animal at the stable first.");
        ClientRaiseHudNotice(Notice);
        return;
    }
    if (auto* ASC = Cast<UMythicAbilitySystemComponent>(Rider->GetAbilitySystemComponent())) {
        FGameplayCueParameters Params;
        Params.Instigator = Rider;
        Params.Location = Rider->GetActorLocation();
        ASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Mount_Summon, Params);
    }
    if (auto* Ledger = State->GetStatLedgerComponent()) Ledger->RecordStat(TAG_Stat_Mount_Summoned);
}

void AMythicPlayerController::RetireSeat(AMythicRiddenPawn& Seat) {
    // The client can still send predicted moves until it receives possession of its own pawn.
    if (RetiringSeat.IsValid()) RetiringSeat->Destroy();
    RetiringSeat = &Seat;
    Seat.SetOwner(this);
}

void AMythicPlayerController::ServerAcknowledgePossession_Implementation(APawn* Confirmed) {
    Super::ServerAcknowledgePossession_Implementation(Confirmed);
    if (Confirmed && Confirmed == GetPawn() && RetiringSeat.IsValid()) RetiringSeat->Destroy();
}

void AMythicPlayerController::PawnLeavingGame() {
    if (auto* Seat = GetPawn<AMythicRiddenPawn>()) Seat->ReleaseRider();
    if (RetiringSeat.IsValid()) RetiringSeat->Destroy();
    Super::PawnLeavingGame();
}

void AMythicPlayerController::OnPossess(APawn *InPawn) {
    ON_SCOPE_EXIT { OnLocalGameplayOwnerChanged.Broadcast(); };
    Super::OnPossess(InPawn);
    LastPresentedHarvestFeedbackSequence = 0;
    BindContextActionAttention();

    if (AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>()) {
        if (UMythicPlayerRegistrySubsystem *Registry = GetWorld() ? GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>() : nullptr) {
            Registry->RegisterPlayer(PS->GetCanonicalPlayerKey(), PS, this);
        }
    }

    if (this->IsLocalPlayerController()) {
        OnPossessedOnClient();
        if (HarvestFocusComponent) {
            HarvestFocusComponent->RefreshLocalFocus();
        }
    }
}

void AMythicPlayerController::OnUnPossess() {
    if (HasAuthority()) if (auto* Utility=FindComponentByClass<UMythicCombatUtilityComponent>()) Utility->AuthorityEndUtilitySession();
    ON_SCOPE_EXIT { OnLocalGameplayOwnerChanged.Broadcast(); };
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->ClearAbilityInput();
    if (UMythicPlayerRegistrySubsystem *Registry = GetWorld() ? GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>() : nullptr) {
        Registry->UnregisterObject(this);
    }

    if (HasAuthority()) {
        EnterContextActionAuthorityBarrier();
        ClearAuthorityCombatPresentationFocus();
    }
    else if (IsLocalController()) {
        RequestContextActionOfferRefresh(
            FMythicEntityPresentationInstance());
    }

    Super::OnUnPossess();
    if (HarvestFocusComponent) {
        HarvestFocusComponent->RefreshLocalFocus();
    }
}

void AMythicPlayerController::UpdateHiddenComponents(const FVector& ViewLocation, TSet<FPrimitiveComponentId>& Hidden) {
    Super::UpdateHiddenComponents(ViewLocation, Hidden);
    const APawn* Driven = GetPawn();
    if (!Driven || Driven != GetViewTarget()) return;
    const auto* Seat = Cast<AMythicRiddenPawn>(Driven);
    const auto* Rider = Seat ? Seat->GetOccupant().Rider.Get() : Cast<AMythicCharacter_Player>(Driven);
    if (!Rider) return;
    const auto* Shape = Rider->GetCapsuleComponent();
    const float Clearance = Shape->GetScaledCapsuleHalfHeight() + Shape->GetScaledCapsuleRadius();
    if (FVector::DistSquared(ViewLocation, Rider->GetActorLocation()) >= FMath::Square(Clearance)
        || (AbilityIntentComponent && AbilityIntentComponent->GetSelectedCameraMode().bHideOwnerHead)) return;

    // A cramped camera affects only its own view.
    Rider->ForEachComponent<UMeshComponent>(true, [&Hidden](const UMeshComponent* Part) {
        Hidden.Add(Part->GetPrimitiveSceneId());
    });
}

void AMythicPlayerController::ClientSetRotation_Implementation(FRotator NewRotation, bool bResetCamera) {
    Super::ClientSetRotation_Implementation(NewRotation, bResetCamera);
    if (!bResetCamera || !GetLocalPlayer() || !GetPawn() || GetViewTarget() != GetPawn()) {
        return;
    }

    // The rig retains its orbit independently of control rotation, including across teleports.
    using namespace UE::Cameras;
    auto *Host = IGameplayCameraSystemHost::FindActiveHost(this);
    const auto Evaluator = Host ? Host->GetCameraSystemEvaluator() : nullptr;
    if (Evaluator && Evaluator->GetRootNodeEvaluator()) {
        FYawPitchCameraOperation Reset;
        Reset.Yaw = FConsumableDouble::Absolute(FRotator::NormalizeAxis(NewRotation.Yaw));
        Reset.Pitch = FConsumableDouble::Absolute(FRotator::NormalizeAxis(NewRotation.Pitch));
        Evaluator->ExecuteOperation(Reset);
    }
}

void AMythicPlayerController::SeamlessTravelTo(APlayerController *NewPC) {
    if (HasAuthority()) {
        EnterContextActionAuthorityBarrier();
    }
    Super::SeamlessTravelTo(NewPC);
}

void AMythicPlayerController::PreClientTravel(
    const FString &PendingURL, const ETravelType TravelType,
    const bool bIsSeamlessTravel) {
    if (HasAuthority()) {
        EnterContextActionAuthorityBarrier();
    }
    ResetInventoryActionSubmissionState();
    if (ULocalPlayer *LocalPlayer = GetLocalPlayer()) {
        if (UMythicInventoryInteractionCoordinator *Coordinator =
                LocalPlayer->GetSubsystem<
                    UMythicInventoryInteractionCoordinator>()) {
            Coordinator->DetachFromController(this);
        }
    }
    Super::PreClientTravel(PendingURL, TravelType, bIsSeamlessTravel);
}

void AMythicPlayerController::OnRep_PlayerState() {
    Super::OnRep_PlayerState();
    if (AMythicCharacter *MythicPawn = Cast<AMythicCharacter>(GetPawn())) {
        MythicPawn->InitializeASC();
    }

    LastPresentedHarvestFeedbackSequence = 0;
    BindContextActionAttention();
    OnPossessedOnClient();
    OnLocalGameplayOwnerChanged.Broadcast();
}

void AMythicPlayerController::GetStreamingSourceLocationAndRotation(FVector &OutLocation, FRotator &OutRotation) const {
    Super::GetStreamingSourceLocationAndRotation(OutLocation, OutRotation);
    if (const AMythicCharacter *PlayerPawn = Cast<AMythicCharacter>(GetPawn());
        PlayerPawn && PlayerPawn->GetPendingSpawnGroundingAnchor(OutLocation)) {
        OutRotation = PlayerPawn->GetActorRotation();
    }
}

void AMythicPlayerController::ReceivedPlayer() {
    // The Common UI layout this shows on is built in the base class.
    Super::ReceivedPlayer();
    ShowSessionFailure(NSLOCTEXT("Mythic", "DisconnectedTitle", "Disconnected"), TakeDisconnectReason(GetLocalPlayer()));
}

void AMythicPlayerController::ClientWasKicked_Implementation(const FText &KickReason) {
    KeepDisconnectReason(KickReason);
    Super::ClientWasKicked_Implementation(KickReason);
}

void AMythicPlayerController::ClientReturnToMainMenuWithTextReason_Implementation(const FText &ReturnReason) {
    KeepDisconnectReason(ReturnReason);
    Super::ClientReturnToMainMenuWithTextReason_Implementation(ReturnReason);
}

FText AMythicPlayerController::TakeDisconnectReason(const ULocalPlayer *LocalPlayer) {
    FText Reason;
    DisconnectReasons().RemoveAndCopyValue(TObjectKey<ULocalPlayer>(LocalPlayer), Reason);
    return Reason;
}

void AMythicPlayerController::KeepDisconnectReason(const FText &Reason) const {
    const ULocalPlayer *LocalPlayer = GetLocalPlayer();
    if (LocalPlayer && !Reason.IsEmpty()) {
        DisconnectReasons().Add(TObjectKey<ULocalPlayer>(LocalPlayer), Reason);
    }
}

void AMythicPlayerController::ShowSessionFailure(const FText &Title, const FText &Reason) {
    ULocalPlayer *LocalPlayer = GetLocalPlayer();
    if (Reason.IsEmpty()) {
        return;
    }
    // The kit pushes onto the Common UI layout of a player with a viewport; anything else has no screen to show it on.
    UCommonActivatableWidget *Prompt =
        Cast<UCommonLocalPlayer>(LocalPlayer) && LocalPlayer->GetGameInstance()
            ? FMythicUIStyle::PushConfirmPrompt(
                  LocalPlayer, nullptr, FGameplayTag(),
                  Title, Reason,
                  NSLOCTEXT("Mythic", "DisconnectedOk", "OK"),
                  NSLOCTEXT("Mythic", "DisconnectedClose", "Close"), nullptr, NAME_None)
            : nullptr;
    if (!Prompt) {
        UE_LOG(Myth, Warning, TEXT("Could not show the session error for %s: %s"), *GetNameSafe(LocalPlayer),
               *Reason.ToString());
    }
}

void AMythicPlayerController::BeginPlay() {
    Super::BeginPlay();
    if (const auto* LocalPlayer=GetLocalPlayer()) {
        if (auto* Router=LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>()) {
            AbilityInputModeHandle=Router->OnActiveInputModeChanged().AddUObject(this,&ThisClass::HandleAbilityInputModeChanged);
        }
        if (FSlateApplication::IsInitialized()) {
            bAbilityApplicationActive=FSlateApplication::Get().IsActive();
            AbilityApplicationHandle=FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this,&ThisClass::HandleAbilityApplicationActivation);
        }
    }

    BindContextActionAttention();

    if (ULocalPlayer *LocalPlayer = GetLocalPlayer()) {
        if (UMythicInventoryInteractionCoordinator *Coordinator =
                LocalPlayer->GetSubsystem<
                    UMythicInventoryInteractionCoordinator>()) {
            Coordinator->AttachToController(this);
        }
    }

    if (HasAuthority() && GetWorld() && ZoneCheckInterval > 0.0f) {
        GetWorld()->GetTimerManager().SetTimer(ZoneCheckTimerHandle, this, &AMythicPlayerController::CheckZoneEntry,
                                               ZoneCheckInterval, true);
    }

    if (UMythicLocalPlayer* LocalPlayer = Cast<UMythicLocalPlayer>(GetLocalPlayer())) {
        LocalPlayer->LoginToOnlineService();
    }
}

void AMythicPlayerController::BindContextActionAttention() {
    ULocalPlayer *LocalPlayer = GetLocalPlayer();
    UMythicEntityAttentionSubsystem *Attention =
        LocalPlayer
            ? LocalPlayer->GetSubsystem<UMythicEntityAttentionSubsystem>()
            : nullptr;
    if (!Attention || BoundContextActionAttentionSubsystem.Get() == Attention) {
        return;
    }

    UnbindContextActionAttention();
    BoundContextActionAttentionSubsystem = Attention;
    ContextActionFocusChangedHandle =
        Attention->OnFocusedEntityChanged.AddUObject(
            this, &AMythicPlayerController::HandleContextActionFocusChanged);
    RequestContextActionOfferRefresh(Attention->GetFocusedInstance());
}

void AMythicPlayerController::UnbindContextActionAttention() {
    if (UMythicEntityAttentionSubsystem *Attention =
            BoundContextActionAttentionSubsystem.Get();
        Attention && ContextActionFocusChangedHandle.IsValid()) {
        Attention->OnFocusedEntityChanged.Remove(
            ContextActionFocusChangedHandle);
    }
    ContextActionFocusChangedHandle.Reset();
    BoundContextActionAttentionSubsystem.Reset();
}

void AMythicPlayerController::HandleContextActionFocusChanged(
    const FMythicEntityPresentationInstance &PreviousSubject,
    const FMythicEntityPresentationInstance &NewSubject) {
    (void)PreviousSubject;
    RequestContextActionOfferRefresh(NewSubject);
}

void AMythicPlayerController::RequestContextActionOfferRefresh(
    const FMythicEntityPresentationInstance Subject) {
    if (!IsLocalController()) {
        return;
    }
    ServerRequestContextActionOfferRefresh(Subject);
}

UMythicEntityCombatPresentationComponent *
AMythicPlayerController::ResolveEntityCombatPresentationComponent() const {
    const AMythicPlayerState *MythicPS = GetPlayerState<AMythicPlayerState>();
    return MythicPS ? MythicPS->GetEntityCombatPresentationComponent()
                    : nullptr;
}

double AMythicPlayerController::GetCombatPresentationRequestClockSeconds() const {
    return GetWorld() ? FPlatformTime::Seconds() : 0.0;
}

double AMythicPlayerController::GetCombatPresentationLeaseClockSeconds() const {
    const UWorld *World = GetWorld();
    if (!World) {
        return 0.0;
    }
    if (const AGameStateBase *GameState = World->GetGameState()) {
        return static_cast<double>(GameState->GetServerWorldTimeSeconds());
    }
    return HasAuthority() ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
}

void AMythicPlayerController::ScheduleCombatPresentationRefresh(
    const float DelaySeconds) {
    UWorld *World = GetWorld();
    if (!HasAuthority() || !World
        || !AuthorityRequestedCombatPresentationSubject.IsValid()
        || !FMath::IsFinite(DelaySeconds)) {
        return;
    }
    World->GetTimerManager().SetTimer(
        CombatPresentationRefreshTimerHandle, this,
        &ThisClass::AuthorityRefreshFocusedCombatPresentation,
        FMath::Max(0.01f, DelaySeconds), false);
}

void AMythicPlayerController::ClearAuthorityCombatPresentationFocus() {
    if (!HasAuthority()) {
        return;
    }
    if (UMythicEntityCombatPresentationComponent *CombatPresentation =
            ResolveEntityCombatPresentationComponent()) {
        CombatPresentation->AuthorityRevokeAllCombatPresentations();
    }
    AuthorityRequestedCombatPresentationSubject.Reset();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(
            CombatPresentationRefreshTimerHandle);
    }
}

void AMythicPlayerController::AuthoritySetCombatPresentationFocus(
    const FMythicEntityPresentationInstance Subject) {
    if (!HasAuthority()) {
        return;
    }

    UWorld *World = GetWorld();
    UMythicEntityCombatPresentationComponent *CombatPresentation =
        ResolveEntityCombatPresentationComponent();
    const FMythicEntityPresentationInstance PreviousSubject =
        AuthorityRequestedCombatPresentationSubject;
    if (CombatPresentation && PreviousSubject.IsValid()
        && PreviousSubject != Subject) {
        CombatPresentation->AuthorityRevokeCombatPresentation(
            PreviousSubject);
    }

    AuthorityRequestedCombatPresentationSubject = Subject;
    if (!Subject.IsValid() || !World) {
        ClearAuthorityCombatPresentationFocus();
        return;
    }
    if (!CombatPresentationProjectionPolicy.IsValid()) {
        ClearAuthorityCombatPresentationFocus();
        if (!bCombatPresentationPolicyWarningEmitted) {
            bCombatPresentationPolicyWarningEmitted = true;
            UE_LOG(Myth, Error,
                   TEXT("%s cannot project focused combat reads because its Combat Presentation Projection Policy is invalid."),
                   *GetNameSafe(this));
        }
        return;
    }

    const double Now = GetCombatPresentationRequestClockSeconds();
    const double Delay =
        FMythicCombatPresentationProjectionRules::GetRequestThrottleDelaySeconds(
            Now, LastCombatPresentationClientRequestSeconds,
            CombatPresentationProjectionPolicy.MinimumClientRequestIntervalSeconds);
    if (!FMath::IsFinite(Delay)) {
        ClearAuthorityCombatPresentationFocus();
        return;
    }
    if (Delay > 0.0) {
        ScheduleCombatPresentationRefresh(static_cast<float>(Delay));
        return;
    }
    LastCombatPresentationClientRequestSeconds = Now;
    AuthorityRefreshFocusedCombatPresentation();
}

void AMythicPlayerController::AuthorityRefreshFocusedCombatPresentation() {
    if (!HasAuthority()) {
        return;
    }

    const FMythicEntityPresentationInstance Subject =
        AuthorityRequestedCombatPresentationSubject;
    UWorld *World = GetWorld();
    UMythicEntityCombatPresentationComponent *CombatPresentation =
        ResolveEntityCombatPresentationComponent();
    if (!World || !Subject.IsValid()
        || !CombatPresentationProjectionPolicy.IsValid()) {
        ClearAuthorityCombatPresentationFocus();
        return;
    }
    if (!CombatPresentation) {
        ScheduleCombatPresentationRefresh(
            CombatPresentationProjectionPolicy.AuthorityRefreshIntervalSeconds);
        return;
    }

    UMythicEntityPresentationRegistry *Registry =
        World->GetSubsystem<UMythicEntityPresentationRegistry>();
    UMythicEntityPresentationComponent *Presentation =
        Registry ? Registry->ResolvePresentationComponent(Subject) : nullptr;
    AActor *SubjectActor = Presentation ? Presentation->GetOwner() : nullptr;
    if (!Presentation || !IsValid(SubjectActor)
        || Presentation->GetPresentationInstance() != Subject) {
        CombatPresentation->AuthorityRevokeCombatPresentation(Subject);
        AuthorityRequestedCombatPresentationSubject.Reset();
        World->GetTimerManager().ClearTimer(
            CombatPresentationRefreshTimerHandle);
        return;
    }

    if (!MythicValidateFocusedCombatPresentation(
            this, SubjectActor,
            Presentation->GetPresentationAnchorWorldLocation(),
            CombatPresentationProjectionPolicy)) {
        CombatPresentation->AuthorityRevokeCombatPresentation(Subject);
        ScheduleCombatPresentationRefresh(
            CombatPresentationProjectionPolicy.AuthorityRefreshIntervalSeconds);
        return;
    }

    UAbilitySystemComponent *ViewerAbilitySystem = GetAbilitySystemComponent();
    UAbilitySystemComponent *SubjectAbilitySystem =
        FMythicCombatPresentationProjectionRules::ResolveAbilitySystem(
            SubjectActor);
    const APawn *ViewerPawn = GetPawn();
    const bool bPublicCombatCommitment =
        FMythicCombatPresentationProjectionRules::HasPublicCombatCommitment(
            SubjectActor, SubjectAbilitySystem, ViewerPawn);
    FMythicCombatPressureSnapshot ViewerSnapshot;
    FMythicCombatPressureSnapshot SubjectSnapshot;
    if (bPublicCombatCommitment) {
        ViewerSnapshot = FMythicCombatPresentationProjectionRules::
            BuildAuthorityPressureSnapshot(
                this, GetPawn(), ViewerAbilitySystem);
        SubjectSnapshot = FMythicCombatPresentationProjectionRules::
            BuildAuthorityPressureSnapshot(
                SubjectActor, SubjectActor, SubjectAbilitySystem);
    }
    const EMythicPresentedCombatRank CanonicalPresentedRank =
        FMythicCombatPresentationProjectionRules::
            ResolveAuthorityNpcPresentedCombatRank(
                Cast<AMythicNPCCharacter>(SubjectActor));

    FMythicEntityCombatPresentationAuthorityRequest Request;
    Request.Subject = Subject;
    Request.AssessmentInputs.bAssessmentPermitted =
        bPublicCombatCommitment;
    Request.AssessmentInputs.bCombatCapable =
        SubjectSnapshot.bCombatCapable;
    Request.AssessmentInputs.ViewerEffectivePressure =
        FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(
            ViewerSnapshot);
    Request.AssessmentInputs.SubjectEffectivePressure =
        FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(
            SubjectSnapshot);
    Request.PresentedCombatRank = CanonicalPresentedRank;
    Request.bRankPresentationPermitted = bPublicCombatCommitment
        && CanonicalPresentedRank != EMythicPresentedCombatRank::Unknown;
    Request.SubjectCombatLevel =
        FMythicCombatPresentationProjectionRules::
            ResolveAuthorityCombatLevel(
                SubjectActor, SubjectAbilitySystem);
    Request.bExactCombatLevelPermitted = bPublicCombatCommitment
        && SubjectSnapshot.bCombatCapable
        && Request.SubjectCombatLevel > 0
        && CombatPresentationProjectionPolicy.bPermitExactCombatLevelForFocus;
    CombatPresentationSourceRevision =
        FMythicCombatPresentationProjectionRules::AdvanceNonzeroRevision(
            CombatPresentationSourceRevision);
    Request.SourceRevision = CombatPresentationSourceRevision;
    Request.ExpiryServerTimeSeconds = GetCombatPresentationLeaseClockSeconds()
        + static_cast<double>(CombatPresentationProjectionPolicy.PresentationLeaseDurationSeconds);

    if (!CombatPresentation->AuthoritySetCombatPresentation(Request)) {
        CombatPresentation->AuthorityRevokeCombatPresentation(Subject);
        AuthorityRequestedCombatPresentationSubject.Reset();
        World->GetTimerManager().ClearTimer(
            CombatPresentationRefreshTimerHandle);
        return;
    }
    ScheduleCombatPresentationRefresh(
        CombatPresentationProjectionPolicy.AuthorityRefreshIntervalSeconds);
}

UMythicEntityActionGrantComponent *
AMythicPlayerController::ResolveEntityActionGrantComponent() const {
    const AMythicPlayerState *MythicPlayerState =
        GetPlayerState<AMythicPlayerState>();
    return MythicPlayerState
               ? MythicPlayerState->GetEntityActionGrantComponent()
               : nullptr;
}

double AMythicPlayerController::GetContextActionRequestClockSeconds() const {
    return GetWorld() ? FPlatformTime::Seconds() : 0.0;
}

double AMythicPlayerController::GetContextActionLeaseClockSeconds() const {
    const UWorld *World = GetWorld();
    if (!World) {
        return 0.0;
    }
    if (const AGameStateBase *GameState = World->GetGameState()) {
        return static_cast<double>(GameState->GetServerWorldTimeSeconds());
    }
    return HasAuthority() ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
}

void AMythicPlayerController::ScheduleContextActionOfferRefresh(
    const float DelaySeconds) {
    UWorld *World = GetWorld();
    if (!HasAuthority() || !World
        || !AuthorityRequestedContextActionSubject.IsValid()
        || !FMath::IsFinite(DelaySeconds)) {
        return;
    }
    World->GetTimerManager().SetTimer(
        ContextActionOfferRefreshTimerHandle, this,
        &AMythicPlayerController::AuthorityRefreshContextActionOffers,
        FMath::Max(DelaySeconds, 0.01f), false);
}

void AMythicPlayerController::ServerRequestContextActionOfferRefresh_Implementation(
    const FMythicEntityPresentationInstance Subject) {
    if (!HasAuthority()) {
        return;
    }

    // One opaque focus edge drives both independent server projections. Combat never consumes context-action policy,
    // provider output, client attributes, or UI state; sharing only the nomination avoids a second spoofable RPC path.
    AuthoritySetCombatPresentationFocus(Subject);

    UMythicEntityActionGrantComponent *Grants =
        ResolveEntityActionGrantComponent();
    const FMythicEntityPresentationInstance PreviousSubject =
        AuthorityRequestedContextActionSubject;
    if (PendingContextActionHold.IsActive()
        && PendingContextActionHold.Subject != Subject) {
        ResetPendingContextActionHold();
    }
    if (Grants && PreviousSubject.IsValid() && PreviousSubject != Subject) {
        Grants->AuthorityRevokeSubjectGrants(PreviousSubject);
    }

    AuthorityRequestedContextActionSubject = Subject;
    UWorld *World = GetWorld();
    if (!Subject.IsValid() || !World) {
        AuthorityRequestedContextActionSubject.Reset();
        if (World) {
            World->GetTimerManager().ClearTimer(
                ContextActionOfferRefreshTimerHandle);
        }
        return;
    }

    const FMythicContextActionProjectionRuntimePolicy Policy =
        FMythicContextActionProjectionRules::BuildRuntimePolicy(
            ContextActionProjectionPolicy);
    if (!Policy.bValid) {
        ResetPendingContextActionHold();
        if (Grants) {
            Grants->AuthorityRevokeSubjectGrants(Subject);
        }
        AuthorityRequestedContextActionSubject.Reset();
        World->GetTimerManager().ClearTimer(
            ContextActionOfferRefreshTimerHandle);
        if (!bContextActionPolicyWarningEmitted) {
            bContextActionPolicyWarningEmitted = true;
            UE_LOG(Myth, Error,
                   TEXT("%s cannot project context actions because its Context Action Projection Policy is missing or invalid."),
                   *GetNameSafe(this));
        }
        return;
    }

    const double Delay =
        FMythicContextActionProjectionRules::GetRequestThrottleDelaySeconds(
            GetContextActionRequestClockSeconds(),
            LastContextActionProjectionSeconds,
            Policy.MinimumClientRequestIntervalSeconds);
    if (!FMath::IsFinite(Delay)) {
        ResetPendingContextActionHold();
        if (Grants) {
            Grants->AuthorityRevokeSubjectGrants(Subject);
        }
        AuthorityRequestedContextActionSubject.Reset();
        World->GetTimerManager().ClearTimer(
            ContextActionOfferRefreshTimerHandle);
        return;
    }
    if (Delay > 0.0) {
        ScheduleContextActionOfferRefresh(static_cast<float>(Delay));
        return;
    }
    AuthorityRefreshContextActionOffers();
}

void AMythicPlayerController::AuthorityRefreshContextActionOffers() {
    if (!HasAuthority()) {
        return;
    }

    const FMythicContextActionProjectionRuntimePolicy Policy =
        FMythicContextActionProjectionRules::BuildRuntimePolicy(
            ContextActionProjectionPolicy);
    UMythicEntityActionGrantComponent *Grants =
        ResolveEntityActionGrantComponent();
    const FMythicEntityPresentationInstance Subject =
        AuthorityRequestedContextActionSubject;
    UWorld *World = GetWorld();
    if (Policy.bValid && Subject.IsValid() && World) {
        // Consuming the budget precedes all fallible dependencies, so a not-yet-ready PlayerState cannot bypass it.
        LastContextActionProjectionSeconds =
            GetContextActionRequestClockSeconds();
    }
    if (!Policy.bValid || !Grants || !Subject.IsValid() || !World) {
        if (PendingContextActionHold.IsActive()
            && PendingContextActionHold.Subject == Subject) {
            ResetPendingContextActionHold();
        }
        if (Grants && Subject.IsValid()) {
            Grants->AuthorityRevokeSubjectGrants(Subject);
        }
        if (!Policy.bValid || !Subject.IsValid() || !World) {
            AuthorityRequestedContextActionSubject.Reset();
        }
        else {
            ScheduleContextActionOfferRefresh(
                Policy.AuthorityRefreshIntervalSeconds);
        }
        return;
    }

    const FMythicEntityPresentationView Presentation(World, Subject);
    UObject *SubjectOwner = UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Subject);
    if (!IsValid(SubjectOwner) || !FMythicContextActionProjectionRules::IsExactResolvedSubject(
            Subject, Presentation.GetPresentationInstance())) {
        if (PendingContextActionHold.Subject == Subject) {
            ResetPendingContextActionHold();
        }
        Grants->AuthorityRevokeSubjectGrants(Subject);
        AuthorityRequestedContextActionSubject.Reset();
        World->GetTimerManager().ClearTimer(
            ContextActionOfferRefreshTimerHandle);
        return;
    }

    const FVector SubjectLocation =
        Presentation.GetPresentationAnchorWorldLocation();
    FVector ViewLocation;
    FVector ViewForward;
    float SubjectDistanceSquared = 0.0f;
    FGameplayTag DiscoveryFailureReason;
    if (!MythicValidateContextActionDiscovery(
            this, SubjectOwner, SubjectLocation, Policy, ViewLocation,
            ViewForward, SubjectDistanceSquared,
            DiscoveryFailureReason)) {
        if (PendingContextActionHold.Subject == Subject) {
            ResetPendingContextActionHold();
        }
        const TArray<FMythicAuthorityContextActionOffer> NoOffers;
        Grants->AuthorityReplaceBoundContextActionOffers(
            Subject, SubjectOwner, NoOffers, Policy.MaximumProjectedOffers,
            GetContextActionLeaseClockSeconds()
                + static_cast<double>(Policy.OfferLeaseDurationSeconds));
        ScheduleContextActionOfferRefresh(
            Policy.AuthorityRefreshIntervalSeconds);
        return;
    }

    TArray<FMythicAuthorityContextActionOffer> ProjectedOffers;
    ProjectedOffers.Reserve(
        (Policy.MaximumProviderComponents + 1)
        * Policy.MaximumOffersPerProvider);
    TArray<FMythicContextActionOffer> ProviderOffers;
    ProviderOffers.Reserve(
        FMath::Min(Policy.MaximumOffersPerProvider, 8));

    const auto GatherProvider =
        [this, Subject, SubjectLocation, ViewLocation, ViewForward,
         SubjectDistanceSquared, &Policy, &ProjectedOffers,
         &ProviderOffers](UObject *Provider) {
            if (!IsValid(Provider)
                || !Provider->GetClass()->ImplementsInterface(
                    UMythicContextActionProvider::StaticClass())) {
                return;
            }
            ProviderOffers.Reset();
            IMythicContextActionProvider::Execute_GatherContextActions(
                Provider, this, Subject, ProviderOffers);
            const int32 OfferCount = FMath::Min(
                ProviderOffers.Num(), Policy.MaximumOffersPerProvider);
            for (int32 Index = 0; Index < OfferCount; ++Index) {
                FMythicContextActionOffer PreparedOffer;
                if (MythicPrepareProjectedContextActionOffer(
                        ProviderOffers[Index], ViewLocation, ViewForward,
                        SubjectLocation, SubjectDistanceSquared,
                        PreparedOffer)) {
                    ProjectedOffers.Emplace(Provider, PreparedOffer);
                }
            }
        };

    GatherProvider(SubjectOwner);
    TInlineComponentArray<UActorComponent *> Components;
    if (const auto *Actor = Cast<AActor>(SubjectOwner)) {
        Actor->GetComponents(Components);
    }
    int32 ProviderComponentCount = 0;
    for (UActorComponent *Component : Components) {
        if (!IsValid(Component)
            || !Component->GetClass()->ImplementsInterface(
                UMythicContextActionProvider::StaticClass())) {
            continue;
        }
        if (ProviderComponentCount++ >= Policy.MaximumProviderComponents) {
            break;
        }
        GatherProvider(Component);
    }

    // Provider code is a domain boundary: prove the same embodiment, geometry, bound, and LOS again before writing.
    const FMythicEntityPresentationView Current(World, Subject);
    const bool bStillBound = IsValid(SubjectOwner)
        && UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Subject) == SubjectOwner
        && FMythicContextActionProjectionRules::IsExactResolvedSubject(Subject, Current.GetPresentationInstance());
    FVector RevalidatedViewLocation;
    FVector RevalidatedViewForward;
    float RevalidatedDistanceSquared = 0.0f;
    DiscoveryFailureReason = FGameplayTag();
    if (!bStillBound || !MythicValidateContextActionDiscovery(
            this, SubjectOwner,
            Current.GetPresentationAnchorWorldLocation(), Policy,
            RevalidatedViewLocation, RevalidatedViewForward,
             RevalidatedDistanceSquared, DiscoveryFailureReason)) {
        if (PendingContextActionHold.Subject == Subject) {
            ResetPendingContextActionHold();
        }
        Grants->AuthorityRevokeSubjectGrants(Subject);
        if (!bStillBound) {
            AuthorityRequestedContextActionSubject.Reset();
            World->GetTimerManager().ClearTimer(
                ContextActionOfferRefreshTimerHandle);
            return;
        }
        ScheduleContextActionOfferRefresh(
            Policy.AuthorityRefreshIntervalSeconds);
        return;
    }

    TArray<FMythicAuthorityContextActionOffer> RevalidatedOffers;
    RevalidatedOffers.Reserve(ProjectedOffers.Num());
    const FVector RevalidatedSubjectLocation = Current.GetPresentationAnchorWorldLocation();
    for (const FMythicAuthorityContextActionOffer &BoundOffer :
         ProjectedOffers) {
        FMythicContextActionOffer PreparedOffer;
        if (MythicPrepareProjectedContextActionOffer(
                BoundOffer.Offer, RevalidatedViewLocation,
                RevalidatedViewForward,
                RevalidatedSubjectLocation, RevalidatedDistanceSquared,
                PreparedOffer)) {
            RevalidatedOffers.Emplace(BoundOffer.Provider.Get(),
                                      PreparedOffer);
        }
    }

    Grants->AuthorityReplaceBoundContextActionOffers(
        Subject, SubjectOwner, RevalidatedOffers,
        Policy.MaximumProjectedOffers,
        GetContextActionLeaseClockSeconds()
            + static_cast<double>(Policy.OfferLeaseDurationSeconds));
    if (PendingContextActionHold.IsActive()
        && PendingContextActionHold.Subject == Subject) {
        UObject *BoundProvider = nullptr;
        UMythicContextActionDefinition *BoundDefinition = nullptr;
        uint32 ProviderSourceRevision = 0;
        const bool bHoldStillOffered =
            Grants->AuthorityResolveActionGrantBinding(
                Subject, PendingContextActionHold.ActionTag,
                PendingContextActionHold.OfferRevision, BoundProvider,
                BoundDefinition, ProviderSourceRevision)
            && IsValid(BoundProvider) && IsValid(BoundDefinition)
            && FMath::IsNearlyEqual(
                BoundDefinition->HoldDurationSeconds,
                PendingContextActionHold.RequiredDurationSeconds,
                UE_KINDA_SMALL_NUMBER);
        (void)ProviderSourceRevision;
        if (!bHoldStillOffered) {
            ResetPendingContextActionHold();
        }
    }
    ScheduleContextActionOfferRefresh(
        Policy.AuthorityRefreshIntervalSeconds);
}

UProficiencyComponent *AMythicPlayerController::GetProficiencyComponent() const {
    return ProficiencyComponent;
}

int32 AMythicPlayerController::GetPlayerLevel() const {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    if (!ASC) {
        return 1;
    }

    bool bFound = false;
    int32 Level = UMythicAttributeSet_Proficiencies::GetLevel(ASC, bFound);
    return bFound ? Level : 1;
}

float AMythicPlayerController::GetPlayerLevelProgress() const {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    if (!ASC) {
        return 0.0f;
    }

    const UMythicAttributeSet_Proficiencies *ProfSet = ASC->GetSet<UMythicAttributeSet_Proficiencies>();
    if (!ProfSet) {
        return 0.0f;
    }

    float Current = ProfSet->GetOverallXp();
    float MaxVal = ProfSet->GetOverallXpMax();
    if (MaxVal <= 0.0f) {
        return 0.0f;
    }
    int32 Level = 1;
    float IntoLevel = 0.0f;
    float LevelSpan = 0.0f;
    UMythicAttributeSet_Proficiencies::GetLevelXpWindow(Current, MaxVal, Level, IntoLevel, LevelSpan);
    if (LevelSpan > 0.0f) {
        return FMath::Clamp(IntoLevel / LevelSpan, 0.0f, 1.0f);
    }

    return FMath::Clamp(Current / MaxVal, 0.0f, 1.0f);
}

TArray<FProficiencySummary> AMythicPlayerController::GetProficiencySummaries() const {
    TArray<FProficiencySummary> Summaries;
    if (!ProficiencyComponent) {
        return Summaries;
    }

    for (int32 i = 0; i < ProficiencyComponent->Proficiencies.Num(); ++i) {
        Summaries.Add(ProficiencyComponent->GetSummary(i));
    }

    return Summaries;
}

FPlayerStatsSummary AMythicPlayerController::GetPlayerStats() const {
    FPlayerStatsSummary Stats;
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    if (!ASC) {
        return Stats;
    }

    if (const UMythicAttributeSet_Offense *OffSet = ASC->GetSet<UMythicAttributeSet_Offense>()) {
        Stats.Power = OffSet->GetPower();
        Stats.DamagePerHit = OffSet->GetDamagePerHit();
        Stats.AttackSpeed = OffSet->GetAttackSpeed();
        Stats.CritChance = OffSet->GetCriticalHitChance();
        Stats.CritDamage = OffSet->GetCriticalHitDamage();
    }

    if (const UMythicAttributeSet_Defense *DefSet = ASC->GetSet<UMythicAttributeSet_Defense>()) {
        Stats.Armor = DefSet->GetArmor();
        Stats.DodgeChance = DefSet->GetDodgeChance();
        Stats.MaxShield = DefSet->GetMaxShield();
        Stats.ShieldRegenRate = DefSet->GetShieldRegenRate();
        Stats.HealthRegenRate = DefSet->GetHealthRegenRate();
    }

    if (const UMythicAttributeSet_Life *LifeSet = ASC->GetSet<UMythicAttributeSet_Life>()) {
        Stats.MaxHealth = LifeSet->GetMaxHealth();
    }

    if (const UMythicAttributeSet_Utility *UtilSet = ASC->GetSet<UMythicAttributeSet_Utility>()) {
        Stats.MaxStamina = UtilSet->GetMaxStamina();
        Stats.StaminaRegenRate = UtilSet->GetStaminaRegenRate();
        Stats.CooldownReduction = UtilSet->GetCooldownReduction();
        Stats.ProficiencyXPBonus = UtilSet->GetProficiencyXPBonus();
        Stats.MovementSpeedMultiplier = UtilSet->GetMovementSpeedMultiplier();
    }

    Stats.PlayerLevel = GetPlayerLevel();

    return Stats;
}


bool AMythicPlayerController::ServerOpenConversionStation_Validate(AMythicConversionStation *Station) { return Station != nullptr; }

void AMythicPlayerController::ServerOpenConversionStation_Implementation(AMythicConversionStation *Station) {
    if (!HasAuthority() || !Station) {
        return;
    }
    if (UConversionStationComponent *Comp = Station->GetConversionComponent()) {
        Comp->Server_RegisterInstigator(this, GetPawn());
    }
}

bool AMythicPlayerController::ServerConversionRequestStart_Validate(AMythicConversionStation *Station, FGameplayTag RecipeId, int32 Quantity) {
    return Station != nullptr && RecipeId.IsValid() && Quantity >= 1 && Quantity <= 999;
}

void AMythicPlayerController::ServerConversionRequestStart_Implementation(AMythicConversionStation *Station, FGameplayTag RecipeId, int32 Quantity) {
    if (!HasAuthority() || !Station) {
        return;
    }
    if (UConversionStationComponent *Comp = Station->GetConversionComponent()) {
        Comp->Server_RequestStart(this, RecipeId, Quantity);
    }
}

bool AMythicPlayerController::ServerConversionCancelJob_Validate(AMythicConversionStation *Station, int32 JobId) {
    return Station != nullptr && JobId > 0;
}

void AMythicPlayerController::ServerConversionCancelJob_Implementation(AMythicConversionStation *Station, int32 JobId) {
    if (!HasAuthority() || !Station) {
        return;
    }
    if (UConversionStationComponent *Comp = Station->GetConversionComponent()) {
        Comp->Server_CancelJob(this, JobId);
    }
}

bool AMythicPlayerController::ServerConversionSetAutoRepeat_Validate(AMythicConversionStation *Station, bool bRepeat) { return Station != nullptr; }

void AMythicPlayerController::ServerConversionSetAutoRepeat_Implementation(AMythicConversionStation *Station, bool bRepeat) {
    if (!HasAuthority() || !Station) {
        return;
    }
    if (UConversionStationComponent *Comp = Station->GetConversionComponent()) {
        Comp->Server_SetAutoRepeat(this, bRepeat);
    }
}


bool AMythicPlayerController::ServerMoveItemBetweenInventories_Validate(UMythicInventoryComponent *Source, int32 SourceSlot, UMythicInventoryComponent *Target,
                                                                        int32 TargetSlot) {
    return Source != nullptr && Target != nullptr && SourceSlot >= 0 && TargetSlot >= -1;
}

bool AMythicPlayerController::CanUseOpenContainer(const AMythicStorageContainer *Container) const {
    return IsValid(Container) && Container->Server_IsOpener(this);
}

bool AMythicPlayerController::CanPlayerAccessInventory(UMythicInventoryComponent *Inventory) const {
    if (!IsValid(Inventory)) return false;
    if (IsPlayerOwnedInventory(Inventory)) return true;
    const auto *Container = Cast<AMythicStorageContainer>(Inventory->GetOwner());
    if (!CanUseOpenContainer(Container) || Container->GetContainerInventory() != Inventory) return false;
    // Buyers can inspect stock, but only a trade can transfer it.
    if (Container->IsA<AMythicVendor>()) return false;
    const auto *Stall = Cast<AMythicPlayerStall>(Container);
    return !Stall || Stall->IsStallOwner(this);
}

bool AMythicPlayerController::IsPlayerOwnedInventory(
    const UMythicInventoryComponent *Inventory) const {
    if (!Inventory) {
        return false;
    }
    for (const UMythicInventoryComponent *OwnedInventory : GetInventoryView()) {
        if (OwnedInventory == Inventory) {
            return true;
        }
    }
    return false;
}

int64 AMythicPlayerController::AllocateInventoryActionRequestId() {
    if (bInventoryActionRequestIdsExhausted
        || NextInventoryActionRequestId <= 0) {
        return 0;
    }
    const int64 RequestId = NextInventoryActionRequestId;
    if (RequestId == MAX_int64) {
        bInventoryActionRequestIdsExhausted = true;
        NextInventoryActionRequestId = 0;
    }
    else {
        NextInventoryActionRequestId = RequestId + 1;
    }
    return RequestId;
}

int64 AMythicPlayerController::BeginInventoryActionSubmission(
    FMythicInventoryActionSubmission &Submission) {
    if (!IsLocalController() || ActiveInventoryActionRequestId > 0) {
        return 0;
    }

    const int64 RequestId = AllocateInventoryActionRequestId();
    if (RequestId <= 0) {
        return 0;
    }

    ActiveInventoryActionRequestId = RequestId;
    Submission.RequestId = RequestId;
    OnInventoryActionSubmitted.Broadcast(Submission);
    return RequestId;
}

bool AMythicPlayerController::AcceptNewInventoryActionRequestId(
    const int64 RequestId) {
    if (RequestId <= 0 || RequestId <= HighestAcceptedInventoryActionRequestId) {
        return false;
    }
    HighestAcceptedInventoryActionRequestId = RequestId;
    return true;
}

void AMythicPlayerController::ResetInventoryActionSubmissionState() {
    ActiveInventoryActionRequestId = 0;
    ReceivedInventoryActionReceipts.Reset();
    ReceivedInventoryActionReceiptOrder.Reset();
}

bool AMythicPlayerController::ReplayCachedInventoryActionReceipt(
    const int64 RequestId) {
    if (RequestId <= 0) {
        return false;
    }
    const FMythicInventoryActionReceipt *Cached =
        InventoryActionReceiptCache.Find(RequestId);
    if (!Cached) {
        return false;
    }

    FMythicInventoryActionReceipt Replay = *Cached;
    Replay.Disposition = EMythicInventoryReceiptDisposition::Replayed;
    ClientReceiveInventoryActionReceipt(Replay);
    return true;
}

void AMythicPlayerController::CompleteInventoryActionRequest(
    FMythicInventoryActionReceipt Receipt) {
    Receipt.Disposition = Receipt.WasSuccessful()
        ? EMythicInventoryReceiptDisposition::Committed
        : EMythicInventoryReceiptDisposition::Rejected;

    if (Receipt.RequestId > 0
        && Receipt.RequestId >= HighestAcceptedInventoryActionRequestId) {
        if (InventoryActionReceiptOrder.Num()
            >= MaxInventoryActionReceiptCacheSize) {
            const int64 OldestRequestId = InventoryActionReceiptOrder[0];
            InventoryActionReceiptOrder.RemoveAt(0, 1, EAllowShrinking::No);
            InventoryActionReceiptCache.Remove(OldestRequestId);
        }
        InventoryActionReceiptCache.Add(Receipt.RequestId, Receipt);
        InventoryActionReceiptOrder.Add(Receipt.RequestId);
    }
    ClientReceiveInventoryActionReceipt(Receipt);
}

bool AMythicPlayerController::ConsumeReceivedInventoryActionReceipt(
    const int64 RequestId,
    FMythicInventoryActionReceipt &OutReceipt) {
    FMythicInventoryActionReceipt *BufferedReceipt =
        ReceivedInventoryActionReceipts.Find(RequestId);
    if (!BufferedReceipt) {
        return false;
    }

    OutReceipt = *BufferedReceipt;
    ReceivedInventoryActionReceipts.Remove(RequestId);
    ReceivedInventoryActionReceiptOrder.RemoveSingle(RequestId);
    return true;
}

int64 AMythicPlayerController::SubmitInventoryMove(
    const FMythicInventorySourceLocator &Source,
    const FMythicInventoryTargetLocator &Target) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::Move;
    Submission.Inventory = Source.Inventory;
    Submission.ItemGuid = Source.ExpectedItemGuid;
    Submission.SourceSlotIndex = Source.SlotIndex;
    Submission.TargetSlotIndex = Target.SlotIndex;
    Submission.RequestedQuantity = Source.ExpectedQuantity;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventoryMove(RequestId, Source, Target);
    return RequestId;
}

int64 AMythicPlayerController::SubmitInventoryMoveBySlots(
    UMythicInventoryComponent *SourceInventory,
    const int32 SourceSlotIndex,
    UMythicInventoryComponent *TargetInventory,
    const int32 TargetSlotIndex) {
    FMythicInventorySourceLocator Source;
    Source.Inventory = SourceInventory;
    Source.SlotIndex = SourceSlotIndex;
    if (UMythicItemInstance *SourceItem = SourceInventory
            ? SourceInventory->GetItem(SourceSlotIndex) : nullptr) {
        Source.ExpectedItemGuid = SourceItem->GetItemInstanceGuid();
        Source.ExpectedQuantity = SourceItem->GetStacks();
    }

    FMythicInventoryTargetLocator Target;
    Target.Inventory = TargetInventory;
    Target.SlotIndex = TargetSlotIndex;
    if (UMythicItemInstance *TargetItem = TargetInventory
            ? TargetInventory->GetItem(TargetSlotIndex) : nullptr) {
        Target.bExpectEmpty = false;
        Target.ExpectedOccupantGuid = TargetItem->GetItemInstanceGuid();
        Target.ExpectedOccupantQuantity = TargetItem->GetStacks();
    }
    return SubmitInventoryMove(Source, Target);
}

int64 AMythicPlayerController::SubmitInventorySplit(
    const FMythicInventorySourceLocator &Source,
    const int32 Quantity) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::Split;
    Submission.Inventory = Source.Inventory;
    Submission.ItemGuid = Source.ExpectedItemGuid;
    Submission.SourceSlotIndex = Source.SlotIndex;
    Submission.RequestedQuantity = Quantity;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventorySplit(RequestId, Source, Quantity);
    return RequestId;
}

int64 AMythicPlayerController::SubmitInventoryDropQuantity(
    const FMythicInventorySourceLocator &Source,
    const int32 Quantity) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::DropQuantity;
    Submission.Inventory = Source.Inventory;
    Submission.ItemGuid = Source.ExpectedItemGuid;
    Submission.SourceSlotIndex = Source.SlotIndex;
    Submission.RequestedQuantity = Quantity;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventoryDropQuantity(RequestId, Source, Quantity);
    return RequestId;
}

int64 AMythicPlayerController::SubmitInventoryDropWholeSlot(
    UMythicInventoryComponent *Inventory,
    const int32 SlotIndex) {
    FMythicInventorySourceLocator Source;
    Source.Inventory = Inventory;
    Source.SlotIndex = SlotIndex;
    if (UMythicItemInstance *Item = Inventory
            ? Inventory->GetItem(SlotIndex) : nullptr) {
        Source.ExpectedItemGuid = Item->GetItemInstanceGuid();
        Source.ExpectedQuantity = Item->GetStacks();
    }
    return SubmitInventoryDropQuantity(Source, Source.ExpectedQuantity);
}

int64 AMythicPlayerController::SubmitInventoryUse(
    const FMythicInventorySourceLocator &Source) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::Use;
    Submission.Inventory = Source.Inventory;
    Submission.ItemGuid = Source.ExpectedItemGuid;
    Submission.SourceSlotIndex = Source.SlotIndex;
    Submission.RequestedQuantity = Source.ExpectedQuantity;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventoryUse(RequestId, Source);
    return RequestId;
}

int64 AMythicPlayerController::SubmitInventorySetJunk(
    const FMythicInventorySourceLocator &Source,
    const bool bMarkedJunk) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::SetJunk;
    Submission.Inventory = Source.Inventory;
    Submission.ItemGuid = Source.ExpectedItemGuid;
    Submission.SourceSlotIndex = Source.SlotIndex;
    Submission.RequestedQuantity = Source.ExpectedQuantity;
    Submission.bDesiredManualJunk = bMarkedJunk;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventorySetJunk(RequestId, Source, bMarkedJunk);
    return RequestId;
}

int64 AMythicPlayerController::SubmitInventorySort(
    UMythicInventoryComponent *Inventory,
    const FGameplayTag GroupTag,
    const ESortMode SortMode) {
    FMythicInventoryActionSubmission Submission;
    Submission.Action = EMythicInventoryAction::Sort;
    Submission.Inventory = Inventory;
    Submission.GroupTag = GroupTag;
    const int64 RequestId = BeginInventoryActionSubmission(Submission);
    if (RequestId <= 0) {
        return 0;
    }
    ServerRequestInventorySort(RequestId, Inventory, GroupTag, SortMode);
    return RequestId;
}

void AMythicPlayerController::ServerRequestInventoryMove_Implementation(
    const int64 RequestId,
    const FMythicInventorySourceLocator &Source,
    const FMythicInventoryTargetLocator &Target) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::Move;
    Receipt.ItemGuid = Source.ExpectedItemGuid;
    Receipt.SourceSlotIndex = Source.SlotIndex;
    Receipt.TargetSlotIndex = Target.SlotIndex;

    if (!AcceptNewInventoryActionRequestId(RequestId)
        || !Source.IsStructurallyValid()
        || !Target.IsStructurallyValid()) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (Source.Inventory != Target.Inventory
             || !IsPlayerOwnedInventory(Source.Inventory)
             || !IsPlayerOwnedInventory(Target.Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        Receipt.Result = Source.Inventory->TryPlayerMoveItem(
            Source, Target, Receipt.QuantityProcessed);
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ServerRequestInventorySplit_Implementation(
    const int64 RequestId,
    const FMythicInventorySourceLocator &Source,
    const int32 Quantity) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::Split;
    Receipt.ItemGuid = Source.ExpectedItemGuid;
    Receipt.SourceSlotIndex = Source.SlotIndex;

    if (!AcceptNewInventoryActionRequestId(RequestId)
        || !Source.IsStructurallyValid() || Quantity <= 0) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (!IsPlayerOwnedInventory(Source.Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        Receipt.Result = Source.Inventory->TrySplitStackToFreeSlot(
            Source, Quantity, Receipt.TargetSlotIndex);
        if (Receipt.WasSuccessful()) {
            Receipt.QuantityProcessed = Quantity;
        }
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ServerRequestInventoryDropQuantity_Implementation(
    const int64 RequestId,
    const FMythicInventorySourceLocator &Source,
    const int32 Quantity) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::DropQuantity;
    Receipt.ItemGuid = Source.ExpectedItemGuid;
    Receipt.SourceSlotIndex = Source.SlotIndex;

    APawn *PlayerPawn = GetPawn();
    if (!AcceptNewInventoryActionRequestId(RequestId)
        || !Source.IsStructurallyValid() || Quantity <= 0
        || !IsValid(PlayerPawn)) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (!IsPlayerOwnedInventory(Source.Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        AMythicWorldItem *SpawnedWorldItem = nullptr;
        Receipt.Result = Source.Inventory->DropItemQuantity(
            Source, Quantity, PlayerPawn->GetActorLocation(), 100.0f, this,
            Receipt.QuantityProcessed, SpawnedWorldItem);
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ServerRequestInventoryUse_Implementation(
    const int64 RequestId,
    const FMythicInventorySourceLocator &Source) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::Use;
    Receipt.ItemGuid = Source.ExpectedItemGuid;
    Receipt.SourceSlotIndex = Source.SlotIndex;

    if (!AcceptNewInventoryActionRequestId(RequestId)
        || !Source.IsStructurallyValid()) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (!IsPlayerOwnedInventory(Source.Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        Receipt.Result = Source.Inventory->TryUseItemInSlot(
            Source, Receipt.QuantityProcessed);
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ServerRequestInventorySetJunk_Implementation(
    const int64 RequestId,
    const FMythicInventorySourceLocator &Source,
    const bool bMarkedJunk) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::SetJunk;
    Receipt.ItemGuid = Source.ExpectedItemGuid;
    Receipt.SourceSlotIndex = Source.SlotIndex;

    if (!AcceptNewInventoryActionRequestId(RequestId)
        || !Source.IsStructurallyValid()) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (!IsPlayerOwnedInventory(Source.Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        Receipt.Result = Source.Inventory->TrySetItemJunk(
            Source, bMarkedJunk);
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ServerRequestInventorySort_Implementation(
    const int64 RequestId,
    UMythicInventoryComponent *Inventory,
    const FGameplayTag GroupTag,
    const ESortMode SortMode) {
    if (ReplayCachedInventoryActionReceipt(RequestId)) {
        return;
    }

    FMythicInventoryActionReceipt Receipt;
    Receipt.RequestId = RequestId;
    Receipt.Action = EMythicInventoryAction::Sort;

    if (!AcceptNewInventoryActionRequestId(RequestId) || !Inventory) {
        Receipt.Result = EMythicInventoryActionResult::InvalidRequest;
    }
    else if (!IsPlayerOwnedInventory(Inventory)) {
        Receipt.Result = EMythicInventoryActionResult::UnauthorizedInventory;
    }
    else {
        Receipt.Result = Inventory->TrySortGroup(GroupTag, SortMode);
    }
    CompleteInventoryActionRequest(Receipt);
}

void AMythicPlayerController::ClientReceiveInventoryActionReceipt_Implementation(
    const FMythicInventoryActionReceipt &Receipt) {
    if (Receipt.RequestId > 0) {
        if (!ReceivedInventoryActionReceipts.Contains(Receipt.RequestId)) {
            if (ReceivedInventoryActionReceiptOrder.Num()
                >= MaxInventoryActionReceiptCacheSize) {
                const int64 OldestRequestId =
                    ReceivedInventoryActionReceiptOrder[0];
                ReceivedInventoryActionReceiptOrder.RemoveAt(
                    0, 1, EAllowShrinking::No);
                ReceivedInventoryActionReceipts.Remove(OldestRequestId);
            }
            ReceivedInventoryActionReceiptOrder.Add(Receipt.RequestId);
        }
        ReceivedInventoryActionReceipts.Add(Receipt.RequestId, Receipt);
    }
    if (Receipt.RequestId > 0
        && Receipt.RequestId == ActiveInventoryActionRequestId) {
        ActiveInventoryActionRequestId = 0;
    }
    OnInventoryActionReceiptReceived.Broadcast(Receipt);
}

void AMythicPlayerController::ServerMoveItemBetweenInventories_Implementation(UMythicInventoryComponent *Source, int32 SourceSlot,
                                                                              UMythicInventoryComponent *Target, int32 TargetSlot) {
    if (!HasAuthority() || !Source || !Target) {
        return;
    }

    if (!CanPlayerAccessInventory(Source) || !CanPlayerAccessInventory(Target)) {
        return;
    }

    if (!Source->CanPlayerTakeFromSlot(SourceSlot)) {
        return;
    }

    Source->SendItem(SourceSlot, Target, TargetSlot);

    if (const AActor *SourceOwnerActor = Source->GetOwner()) {
        if (const UMythicOwnershipComponent *Ownership = SourceOwnerActor->FindComponentByClass<UMythicOwnershipComponent>()) {
            if (Ownership->IsOwned() && GetInventoryView().Contains(Target)) {
                MythicTheftCrime::TrySubmitTheft(GetPawn(), const_cast<AActor *>(SourceOwnerActor), Ownership->GetOwnership());
            }
        }
    }
}

int32 AMythicPlayerController::GetCarriedCurrency() const {
    int32 Total = 0;
    for (UMythicInventoryComponent *Inv : GetInventoryView()) {
        if (Inv) {
            Total += Inv->GetTotalCurrency();
        }
    }
    return Total;
}

bool AMythicPlayerController::TryChargeCurrency(int32 Amount) {
    if (!HasAuthority()) {
        return false;
    }
    if (Amount <= 0) {
        return true;
    }
    if (!MythicCurrency::CanAfford(GetCarriedCurrency(), Amount)) {
        return false;
    }

    int32 Remaining = Amount;
    for (UMythicInventoryComponent *Inv : GetInventorySnapshot()) {
        if (Remaining <= 0) {
            break;
        }
        if (IsValid(Inv)) {
            Remaining -= Inv->SpendCurrency(Remaining);
        }
    }
    ensureAlwaysMsgf(Remaining == 0, TEXT("Prevalidated currency debit of %d was short by %d."), Amount, Remaining);
    const int32 Charged = Amount - Remaining;
    if (Charged <= 0) {
        return false;
    }

    if (UAbilitySystemComponent *ASC = GetAbilitySystemComponent()) {
        FGameplayEventData Payload;
        Payload.EventTag = GAS_EVENT_CURRENCY_SPENT;
        Payload.Instigator = GetPawn();
        Payload.Target = ASC->GetAvatarActor();
        Payload.EventMagnitude = static_cast<float>(Charged);
        ASC->HandleGameplayEvent(GAS_EVENT_CURRENCY_SPENT, &Payload);
    }

    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Combat;
    Notice.Text = FText::Format(NSLOCTEXT("Mythic", "CurrencySpent", "-{0} gold"), FText::AsNumber(Charged));
    Notice.Accent = FLinearColor(0.85f, 0.70f, 0.30f);
    ClientRaiseHudNotice(Notice);
    return Remaining == 0;
}

int32 AMythicPlayerController::GrantCurrency(int32 Amount) {
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    return GrantCurrencyOfDefinition(Settings ? Settings->GetCurrencyItemDefinition() : nullptr, Amount);
}

int32 AMythicPlayerController::GrantCurrencyOfDefinition(UItemDefinition *CurrencyDef, int32 Amount) {
    if (!HasAuthority() || !CurrencyDef || Amount <= 0) {
        return 0;
    }
    UMythicLootManagerSubsystem *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    if (!Loot) {
        return 0;
    }
    UMythicInventoryComponent *Target = nullptr;
    for (UMythicInventoryComponent *Inv : GetInventoryView()) {
        if (Inv && Inv->CanAcceptItemType(CurrencyDef->ItemType)) {
            Target = Inv;
            break;
        }
    }
    if (!Target) {
        return 0;
    }

    const int32 Cap = FMath::Max(1, CurrencyDef->StackSizeMax);
    int32 Remaining = Amount;
    while (Remaining > 0) {
        const int32 Chunk = FMath::Min(Remaining, Cap);
        UMythicItemInstance *Coins = Loot->Create(CurrencyDef, Chunk, this, 0);
        if (!Coins) {
            break;
        }
        Target->AddItem(Coins, this);
        Remaining -= Chunk;
    }
    if (Remaining > 0) {
        UE_LOG(Myth, Warning, TEXT("%s could not mint %d of %d currency"), *GetNameSafe(this), Remaining, Amount);
    }
    return Amount - Remaining;
}


bool AMythicPlayerController::ServerVendorBuy_Validate(AMythicVendor *Vendor, int32 StockSlotIndex, int32 Quantity) {
    return Vendor != nullptr && StockSlotIndex >= 0 && Quantity > 0;
}

void AMythicPlayerController::ServerVendorBuy_Implementation(AMythicVendor *Vendor, int32 StockSlotIndex, int32 Quantity) {
    if (!HasAuthority() || !Vendor) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }
    const FMythicTradePlan Plan = Vendor->Server_ExecuteBuy(this, StockSlotIndex, Quantity);
    if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}

bool AMythicPlayerController::ServerVendorSell_Validate(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex,
                                                        int32 Quantity) {
    return Vendor != nullptr && PlayerInventory != nullptr && PlayerSlotIndex >= 0 && Quantity > 0;
}

void AMythicPlayerController::ServerVendorSell_Implementation(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory,
                                                              int32 PlayerSlotIndex, int32 Quantity) {
    if (!HasAuthority() || !Vendor || !PlayerInventory) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }
    if (!GetInventoryView().Contains(PlayerInventory)) {
        return;
    }
    const FMythicTradePlan Plan = Vendor->Server_ExecuteSell(this, PlayerInventory, PlayerSlotIndex, Quantity);
    if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}

bool AMythicPlayerController::ServerStallBuy_Validate(AMythicPlayerStall *Stall, int32 StallSlotIndex, int32 Quantity) {
    return Stall != nullptr && StallSlotIndex >= 0 && Quantity > 0;
}

void AMythicPlayerController::ServerStallBuy_Implementation(AMythicPlayerStall *Stall, int32 StallSlotIndex, int32 Quantity) {
    if (!HasAuthority() || !Stall) {
        return;
    }
    if (!CanUseOpenContainer(Stall)) {
        return;
    }
    const FMythicTradePlan Plan = Stall->Server_ExecuteStallPurchase(this, StallSlotIndex, Quantity);
    if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}

bool AMythicPlayerController::ServerVendorRepair_Validate(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex) {
    return Vendor != nullptr && PlayerInventory != nullptr && PlayerSlotIndex >= 0;
}

void AMythicPlayerController::ServerVendorRepair_Implementation(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory,
                                                               int32 PlayerSlotIndex) {
    if (!HasAuthority() || !Vendor || !PlayerInventory) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }
    if (!GetInventoryView().Contains(PlayerInventory)) {
        return;
    }
    const FMythicTradePlan Plan = Vendor->Server_ExecuteRepair(this, PlayerInventory, PlayerSlotIndex);
    if (Plan.Result == EMythicTradeResult::Success) {
        if (UMythicItemInstance *Item = PlayerInventory->GetItem(PlayerSlotIndex)) {
            if (const UItemDefinition *Def = Item->GetItemDefinition()) {
                ClientNotifyItemDurability(Def->Name, EMythicItemDurabilityBeat::Repaired);
            }
        }
    }
    else if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}

bool AMythicPlayerController::ServerVendorRepairAll_Validate(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory) {
    return Vendor != nullptr && PlayerInventory != nullptr;
}

void AMythicPlayerController::ServerVendorRepairAll_Implementation(AMythicVendor *Vendor, UMythicInventoryComponent *PlayerInventory) {
    if (!HasAuthority() || !Vendor || !PlayerInventory) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }
    if (!GetInventoryView().Contains(PlayerInventory)) {
        return;
    }
    const FMythicTradePlan Plan = Vendor->Server_ExecuteRepairAll(this, PlayerInventory);
    if (Plan.Result == EMythicTradeResult::Success) {
        ClientNotifyItemDurability(FText::GetEmpty(), EMythicItemDurabilityBeat::Repaired);
    }
    else if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}

bool AMythicPlayerController::ServerBuyback_Validate(AMythicVendor *Vendor, int32 BuybackIndex) {
    return Vendor != nullptr && BuybackIndex >= 0;
}

void AMythicPlayerController::ServerBuyback_Implementation(AMythicVendor *Vendor, int32 BuybackIndex) {
    if (!HasAuthority() || !Vendor) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }
    const FMythicTradePlan Plan = Vendor->Server_ExecuteBuyback(this, BuybackIndex);
    if (MythicTrade::IsFailureWorthShowing(Plan.Result)) {
        ClientNotifyTradeResult(Plan.Result);
    }
}


bool AMythicPlayerController::ServerSetItemJunk_Validate(UMythicItemInstance *Item, bool bJunk) {
    return Item != nullptr;
}

void AMythicPlayerController::ServerSetItemJunk_Implementation(UMythicItemInstance *Item, bool bJunk) {
    if (!HasAuthority() || !IsValid(Item)) {
        return;
    }
    UMythicInventoryComponent *Inventory = Item->GetInventoryComponent();
    if (!GetInventoryView().Contains(Inventory)) {
        return;
    }

    FMythicInventorySourceLocator Source;
    Source.Inventory = Inventory;
    Source.SlotIndex = Item->GetSlot();
    Source.ExpectedItemGuid = Item->GetItemInstanceGuid();
    Source.ExpectedQuantity = Item->GetStacks();
    Inventory->TrySetItemJunk(Source, bJunk);
}

bool AMythicPlayerController::ServerSellAllJunk_Validate(AMythicVendor *Vendor) {
    return Vendor != nullptr;
}

void AMythicPlayerController::ServerSellAllJunk_Implementation(AMythicVendor *Vendor) {
    if (!HasAuthority() || !Vendor) {
        return;
    }
    if (!CanUseOpenContainer(Vendor)) {
        return;
    }

    for (UMythicInventoryComponent *Inv : GetInventoryView()) {
        if (!Inv) {
            continue;
        }
        const int32 NumSlots = Inv->GetNumSlots();
        for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx) {
            FMythicInventorySlotEntry Entry;
            if (!Inv->GetSlotEntry(SlotIdx, Entry)) {
                continue;
            }
            UMythicItemInstance *Item = Entry.SlottedItemInstance;
            if (!IsValid(Item)) {
                continue;
            }
            const UItemDefinition *Def = Item->GetItemDefinition();
            if (!Def) {
                continue;
            }
            const bool bIsCurrency = Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY);
            const bool bCanTake = Inv->CanPlayerTakeFromSlot(SlotIdx);
            const bool bJunk = MythicLootFilter::IsJunk(Item->IsMarkedJunk(),
                                                        static_cast<int32>(Def->Rarity.GetValue()),
                                                        MythicLootFilter::DefaultMaxJunkRarity,
                                                        Def->Value, bIsCurrency, Entry.IsGearSlot(), bCanTake);
            if (!bJunk) {
                continue;
            }
            Vendor->Server_ExecuteSell(this, Inv, SlotIdx, Item->GetStacks());
        }
    }
}


bool AMythicPlayerController::IsWithinGiftRange(const AMythicPlayerController *Other) const {
    const APawn *MyPawn = GetPawn();
    const APawn *OtherPawn = Other ? Other->GetPawn() : nullptr;
    if (!MyPawn || !OtherPawn) {
        return false;
    }
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    const float Range = Settings ? FMath::Max(1.0f, Settings->GiftRange) : 350.0f;
    return FVector::DistSquared(MyPawn->GetActorLocation(), OtherPawn->GetActorLocation()) <= FMath::Square(Range);
}

void AMythicPlayerController::ClearPendingGift() {
    if (UWorld *W = GetWorld()) {
        W->GetTimerManager().ClearTimer(PendingGiftTimerHandle);
    }
    PendingGiftGiver = nullptr;
    PendingGiftSourceInv = nullptr;
    PendingGiftItem = nullptr;
    PendingGiftSourceSlot = INDEX_NONE;
    PendingGiftQuantity = 0;
}

void AMythicPlayerController::OnPendingGiftExpired() {
    ClearPendingGift();
}

bool AMythicPlayerController::ServerOfferGift_Validate(AMythicPlayerController *Recipient, UMythicInventoryComponent *SourceInv, int32 SourceSlotIndex, int32 Quantity) {
    return Recipient != nullptr && SourceInv != nullptr && SourceSlotIndex >= 0;
}

void AMythicPlayerController::ServerOfferGift_Implementation(AMythicPlayerController *Recipient, UMythicInventoryComponent *SourceInv, int32 SourceSlotIndex, int32 Quantity) {
    if (!HasAuthority() || !Recipient || !SourceInv) {
        return;
    }
    if (!GetInventoryView().Contains(SourceInv)) {
        return;
    }
    UMythicItemInstance *Item = SourceInv->GetItem(SourceSlotIndex);
    const bool bTakeable = (Item != nullptr) && SourceInv->CanPlayerTakeFromSlot(SourceSlotIndex);
    if (!MythicGift::CanOfferGift( true, Recipient != this,
                                  IsWithinGiftRange(Recipient), bTakeable)) {
        return;
    }

    Recipient->ClearPendingGift();
    Recipient->PendingGiftGiver = this;
    Recipient->PendingGiftSourceInv = SourceInv;
    Recipient->PendingGiftItem = Item;
    Recipient->PendingGiftSourceSlot = SourceSlotIndex;
    Recipient->PendingGiftQuantity = Quantity;
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    const float Timeout = Settings ? Settings->GiftOfferTimeoutSeconds : 20.0f;
    if (UWorld *W = GetWorld(); W && Timeout > 0.0f) {
        W->GetTimerManager().SetTimer(Recipient->PendingGiftTimerHandle, Recipient,
                                      &AMythicPlayerController::OnPendingGiftExpired, Timeout,false);
    }

    FText ItemName;
    if (const UItemDefinition *Def = Item->GetItemDefinition()) {
        ItemName = Def->Name;
    }
    Recipient->ClientReceiveGiftOffer(this, ItemName);
}

void AMythicPlayerController::ClientReceiveGiftOffer_Implementation(AMythicPlayerController *Giver, const FText &ItemName) {
    OnGiftOffered(Giver, ItemName);
}

void AMythicPlayerController::ServerRespondGift_Implementation(bool bAccept) {
    if (!HasAuthority()) {
        return;
    }
    AMythicPlayerController *Giver = PendingGiftGiver.Get();
    UMythicInventoryComponent *SourceInv = PendingGiftSourceInv.Get();
    UMythicItemInstance *OfferedItem = PendingGiftItem.Get();
    const int32 SourceSlot = PendingGiftSourceSlot;

    const bool bGiverValid = (Giver != nullptr) && (SourceInv != nullptr) && (OfferedItem != nullptr);
    const bool bInRange = bGiverValid && IsWithinGiftRange(Giver);
    const bool bItemStillThere = bGiverValid && (SourceInv->GetItem(SourceSlot) == OfferedItem);

    FText ItemName;
    if (OfferedItem) {
        if (const UItemDefinition *Def = OfferedItem->GetItemDefinition()) {
            ItemName = Def->Name;
        }
    }

    if (!MythicGift::CanCompleteGift(HasPendingGift(), bAccept, bGiverValid, bInRange, bItemStillThere)) {
        if (HasPendingGift()) {
            if (!bAccept && Giver) {
                Giver->ClientNotifyGiftResult(NSLOCTEXT("Gift", "Declined", "Gift declined"), FLinearColor(0.7f, 0.7f, 0.7f));
            }
            else if (bAccept) {
                ClientNotifyGiftResult(NSLOCTEXT("Gift", "Unavailable", "Gift no longer available"), FLinearColor(0.7f, 0.7f, 0.7f));
            }
        }
        ClearPendingGift();
        return;
    }

    UMythicInventoryComponent *DestInv = nullptr;
    if (const UItemDefinition *Def = OfferedItem->GetItemDefinition()) {
        DestInv = GetInventoryForItemType(Def->ItemType);
    }
    EMythicGiftResult Result = EMythicGiftResult::NoRoom;
    int32 Moved = 0;
    if (DestInv) {
        const UItemDefinition *OfferedDef = OfferedItem->GetItemDefinition();
        const int32 StacksBefore = OfferedItem->GetStacks();
        const int32 GiftQty = MythicGift::ComputeGiftQuantity(PendingGiftQuantity, StacksBefore);

        if (GiftQty >= StacksBefore) {
            FMythicInventorySourceLocator GiftSource;
            GiftSource.Inventory = SourceInv;
            GiftSource.SlotIndex = SourceSlot;
            GiftSource.ExpectedItemGuid = OfferedItem->GetItemInstanceGuid();
            GiftSource.ExpectedQuantity = StacksBefore;
            SourceInv->TryTransferPlayerItemToAnySlot(GiftSource, DestInv, Moved);
            Result = MythicGift::ClassifyGiftMove(StacksBefore, Moved);
        }
        else {
            FMythicInventorySourceLocator GiftSource;
            GiftSource.Inventory = SourceInv;
            GiftSource.SlotIndex = SourceSlot;
            GiftSource.ExpectedItemGuid = OfferedItem->GetItemInstanceGuid();
            GiftSource.ExpectedQuantity = StacksBefore;
            int32 SplitSlot = INDEX_NONE;
            if (SourceInv->TrySplitStackToFreeSlot(GiftSource, GiftQty, SplitSlot)
                != EMythicInventoryActionResult::Succeeded) {
                Result = EMythicGiftResult::NoRoom;
                Moved = 0;
            }
            else {
                UMythicItemInstance *SplitItem = SourceInv->GetItem(SplitSlot);
                if (SplitItem && SplitItem->GetItemDefinition() == OfferedDef) {
                    FMythicInventorySourceLocator SplitSource;
                    SplitSource.Inventory = SourceInv;
                    SplitSource.SlotIndex = SplitSlot;
                    SplitSource.ExpectedItemGuid = SplitItem->GetItemInstanceGuid();
                    SplitSource.ExpectedQuantity = SplitItem->GetStacks();
                    SourceInv->TryTransferPlayerItemToAnySlot(SplitSource, DestInv, Moved);
                }
                Result = MythicGift::ClassifyGiftMove(GiftQty, Moved);
            }
        }
    }

    if (Result == EMythicGiftResult::Success || Result == EMythicGiftResult::Partial) {
        ClientNotifyGiftResult(FText::Format(NSLOCTEXT("Gift", "Received", "Received {0} x{1}"), ItemName, FText::AsNumber(Moved)),
                               FLinearColor(0.45f, 0.9f, 0.45f));
    }
    if (Giver) {
        switch (Result) {
        case EMythicGiftResult::Success:
            Giver->ClientNotifyGiftResult(NSLOCTEXT("Gift", "Given", "Gift given"), FLinearColor(0.45f, 0.9f, 0.45f));
            break;
        case EMythicGiftResult::Partial:
            Giver->ClientNotifyGiftResult(NSLOCTEXT("Gift", "Partial", "Gift partly given (no room for all)"), FLinearColor(0.95f, 0.8f, 0.3f));
            break;
        default:
            Giver->ClientNotifyGiftResult(NSLOCTEXT("Gift", "NoRoom", "Recipient has no room"), FLinearColor(1.0f, 0.5f, 0.3f));
            break;
        }
    }
    ClearPendingGift();
}

void AMythicPlayerController::ClientNotifyGiftResult_Implementation(const FText &Message, FLinearColor Color) {
}

bool AMythicPlayerController::ServerDeployPlaceable_Validate(UMythicInventoryComponent *Inventory, int32 SlotIndex,
                                                            FGuid ItemId, FVector_NetQuantizeNormal AimDirection) {
    return Inventory && SlotIndex >= 0 && ItemId.IsValid() && !AimDirection.ContainsNaN() && !AimDirection.IsNearlyZero();
}

void AMythicPlayerController::ServerDeployPlaceable_Implementation(UMythicInventoryComponent *Inventory, int32 SlotIndex,
                                                                  FGuid ItemId, FVector_NetQuantizeNormal AimDirection) {
    if (!HasAuthority() || !Inventory) {
        return;
    }
    UWorld *World = GetWorld();
    APawn *MyPawn = GetPawn();
    if (!World || !MyPawn) {
        return;
    }

    if (DeferDuringSimulation(*this, [Bag = MakeWeakObjectPtr(Inventory), SlotIndex, ItemId, AimDirection](AMythicPlayerController& PC) {
        PC.ServerDeployPlaceable_Implementation(Bag.Get(), SlotIndex, ItemId, AimDirection);
    })) return;

    const bool bAuthorized = CanPlayerAccessInventory(Inventory);
    UMythicItemInstance *Item = Inventory->GetItem(SlotIndex);
    const UPlaceableFragment *Placeable = Item ? Item->GetFragment<UPlaceableFragment>() : nullptr;
    FVector AimOrigin;
    FRotator Eyes;
    MyPawn->GetActorEyesViewPoint(AimOrigin, Eyes);
    const bool bHasPlaceableItem = Placeable && Item->GetItemInstanceGuid() == ItemId && Item->GetStacks() > 0 && Inventory->CanPlayerTakeFromSlot(SlotIndex)
        && !UMythicInventoryComponent::IsItemMutationFrozen(Item);
    const bool bHasDeployment = Placeable && Placeable->HasDeployment();

    FMythicPendingDeploy Pending;
    const EPlaceablePlacementResult Placement = bAuthorized && bHasPlaceableItem && bHasDeployment
        ? MythicPlacement::FindDeployablePlacement(*Placeable, *MyPawn, AimOrigin, AimDirection, Pending.SpawnTransform)
        : EPlaceablePlacementResult::NoSurface;

    const EPlaceableDeployResult Decision = UPlaceableFragment::PlanDeploy(bAuthorized, bHasPlaceableItem, bHasDeployment, Placement);
    if (Decision != EPlaceableDeployResult::Deployed) {
        const FText Reason = UPlaceableFragment::DescribeDeployFailure(Decision, Placement);
        if (!Reason.IsEmpty()) {
            ClientNotifyDeployRejected(Reason);
        }
        return;
    }

    if (Placeable->bLivestockPen) {
        if (DeployPen(Pending.SpawnTransform)) Item->ConsumeItem(1);
        return;
    }

    Pending.Inventory = Inventory;
    Pending.Item = Item;
    Pending.SlotIndex = SlotIndex;

    if (UClass *Resident = Placeable->DeployedActorClass.Get()) {
        FinishDeployPlaceable(Resident, Pending);
        return;
    }
    const FSoftObjectPath ClassPath = Placeable->DeployedActorClass.ToSoftObjectPath();
    UAssetManager::GetStreamableManager().RequestAsyncLoad(
        ClassPath, FStreamableDelegate::CreateUObject(this, &AMythicPlayerController::HandleDeployClassLoaded, ClassPath, Pending));
}

void AMythicPlayerController::HandleDeployClassLoaded(FSoftObjectPath ClassPath, FMythicPendingDeploy Pending) {
    UClass *DeployedClass = Cast<UClass>(ClassPath.ResolveObject());
    FinishDeployPlaceable(DeployedClass, Pending);
}

void AMythicPlayerController::FinishDeployPlaceable(UClass *DeployedClass, const FMythicPendingDeploy &Pending) {
    if (!HasAuthority() || !DeployedClass) {
        return;
    }
    UWorld *World = GetWorld();
    UMythicInventoryComponent *Inventory = Pending.Inventory.Get();
    UMythicItemInstance *Item = Pending.Item.Get();
    if (!World || !Inventory || !Item) {
        return;
    }

    if (Inventory->GetItem(Pending.SlotIndex) != Item || !Inventory->CanPlayerTakeFromSlot(Pending.SlotIndex) ||
        UMythicInventoryComponent::IsItemMutationFrozen(Item) ||
        !CanPlayerAccessInventory(Inventory)) {
        return;
    }

    if (SpawnDeployedPlaceable(DeployedClass, Pending.SpawnTransform)) {
        Item->ConsumeItem(1);
    }
}

bool AMythicPlayerController::HasDeploymentRoom() {
    if (MaxDeployedPlaceables <= 0) return true;
    DeployedPlaceables.RemoveAll([](const TWeakObjectPtr<AActor>& P) { return !P.IsValid(); });
    const auto* Keeper = GetPlayerState<AMythicPlayerState>();
    const auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Population = Living ? Living->GetDomesticPopulation() : nullptr;
    const int32 Sites = Population && Keeper ? Population->CountSites(Keeper->GetPersistentEntityId()) : 0;
    if (CanDeployMore(DeployedPlaceables.Num() + Sites, MaxDeployedPlaceables)) return true;
    ClientNotifyDeployRejected(NSLOCTEXT("Placeable", "DeployAtCap", "Build limit reached"));
    return false;
}

bool AMythicPlayerController::DeployPen(const FTransform& Gate) {
    const auto* Keeper = GetPlayerState<AMythicPlayerState>();
    if (!HasAuthority() || !Keeper || !GetPawn() || !HasDeploymentRoom()) return false;
    auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Population = Living ? Living->GetDomesticPopulation() : nullptr;
    if (Population && Population->Deploy(Keeper->GetPersistentEntityId(), Gate).IsValid()) return true;
    ClientNotifyDeployRejected(NSLOCTEXT("Placeable", "NoPasture", "Find clear, level ground for the paddock."));
    return false;
}

AActor *AMythicPlayerController::SpawnDeployedPlaceable(UClass *DeployedClass, const FTransform &Transform) {
    UWorld *World = GetWorld();
    APawn *MyPawn = GetPawn();
    if (!HasAuthority() || !World || !IsValid(MyPawn) || !DeployedClass) {
        return nullptr;
    }

    if (!HasDeploymentRoom()) return nullptr;

    AActor *Deployed = World->SpawnActorDeferred<AActor>(DeployedClass, Transform, this, MyPawn,
                                                         ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
    if (!Deployed) {
        return nullptr;
    }
    Deployed->FinishSpawning(Transform);
    if (!IsValid(Deployed)) {
        return nullptr;
    }
    MythicPlacement::RegisterDeployedFootprint(*Deployed);

    if (MaxDeployedPlaceables > 0) {
        DeployedPlaceables.Add(Deployed);
    }
    return Deployed;
}

bool AMythicPlayerController::CanDeployMore(int32 CurrentValidCount, int32 MaxAllowed) {
    return MaxAllowed <= 0 || CurrentValidCount < MaxAllowed;
}

void AMythicPlayerController::ClientNotifyDeployRejected_Implementation(const FText &Reason) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = Reason;
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ServerCloseContainer_Implementation(AMythicStorageContainer *Container) {
    if (IsValid(Container)) {
        Container->Server_RemoveOpener(this);
    }
}

void AMythicPlayerController::ServerInteractPrimary_Implementation(AActor *Interactable) {
    // Another player may have collected the target while this request was in flight.
    if (!HasAuthority() || !IsValid(Interactable)) {
        return;
    }
    if (!Interactable->GetClass()->ImplementsInterface(UMythicInteractable::StaticClass())) {
        return;
    }

    if (const APawn *MyPawn = GetPawn()) {
        float ReachSq = FMath::Square(400.0f);
        const UMythicInteractionComponent *Interaction = FindComponentByClass<UMythicInteractionComponent>();
        if (!Interaction) {
            Interaction = MyPawn->FindComponentByClass<UMythicInteractionComponent>();
        }
        if (Interaction) {
            ReachSq = FMath::Square(Interaction->InteractionRange * 1.5f);
        }
        if (FVector::DistSquared(MyPawn->GetActorLocation(), Interactable->GetActorLocation()) > ReachSq) {
            return;
        }
    }

    IMythicInteractable::Execute_OnPrimaryInteract(Interactable, this);
}

void AMythicPlayerController::ServerTakeCorpseLootItem_Implementation(
    AMythicCorpse *Corpse, int32 Slot, FGuid ItemId, int32 Quantity) {
    if (!IsValid(Corpse) || !GetPawn() || !Corpse->Server_IsOpener(this) || !Corpse->IsActorInRange(GetPawn())
        || !LineOfSightTo(Corpse)) {
        return;
    }
    UMythicInventoryComponent *SourceInventory = Corpse->GetContainerInventory();
    UMythicItemInstance *Item = SourceInventory ? SourceInventory->GetItem(Slot) : nullptr;
    if (!Item || !Item->GetItemDefinition() || !SourceInventory->CanPlayerTakeFromSlot(Slot)) {
        Corpse->ServerSendLoot(*this, false);
        return;
    }
    UMythicInventoryComponent *TargetInventory = GetInventoryForItemDefinition(Item->GetItemDefinition());
    if (!TargetInventory || !IsPlayerOwnedInventory(TargetInventory)) {
        Corpse->ServerSendLoot(*this, false, NSLOCTEXT("MythicCorpseLoot", "CannotCarry", "You cannot carry this item."));
        return;
    }
    FMythicInventorySourceLocator Locator;
    Locator.Inventory = SourceInventory;
    Locator.SlotIndex = Slot;
    Locator.ExpectedItemGuid = ItemId;
    Locator.ExpectedQuantity = Quantity;
    int32 Moved = 0;
    const EMythicInventoryActionResult Result = SourceInventory->TryTransferPlayerItemToAnySlot(Locator, TargetInventory, Moved);
    if (Moved > 0) {
        Corpse->ServerRefreshLoot();
    } else {
        const FText Status = Result == EMythicInventoryActionResult::InventoryFull
            ? NSLOCTEXT("MythicCorpseLoot", "InventoryFull", "Inventory is full") : FText::GetEmpty();
        Corpse->ServerSendLoot(*this, false, Status);
    }
}

void AMythicPlayerController::ServerCloseCorpseLoot_Implementation(AMythicCorpse *Corpse) {
    if (IsValid(Corpse)) {
        Corpse->Server_RemoveOpener(this);
    }
}

void AMythicPlayerController::ClientUpdateCorpseLoot_Implementation(
    AMythicCorpse *Corpse, const TArray<FMythicCorpseLootItem> &Items, const FText &Status, bool bOpen) {
    if (!IsValid(Corpse)) {
        return;
    }
    if (UMythicCorpseLootWidget *Current = CorpseLootWidget.Get(); Current && Current->IsActivated()) {
        if (Current->IsShowing(Corpse)) {
            Current->ShowContents(*Corpse, Items, Status);
            return;
        }
        if (bOpen) {
            Current->DeactivateWidget();
        }
    }
    if (!bOpen) {
        return;
    }
    if (UPrimaryGameLayout *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(this)) {
        const FGameplayTag Layer = FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu"));
        CorpseLootWidget = Layout->PushWidgetToLayerStack<UMythicCorpseLootWidget>(Layer,
            UMythicCorpseLootWidget::StaticClass(), [&Corpse, &Items, &Status](UMythicCorpseLootWidget &Widget) {
                Widget.ShowContents(*Corpse, Items, Status);
            });
    }
}

void AMythicPlayerController::ResetPendingContextActionHold() {
    PendingContextActionHold.Reset();
}

void AMythicPlayerController::EnterContextActionAuthorityBarrier() {
    if (!HasAuthority()) {
        return;
    }
    ResetPendingContextActionHold();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(
            ContextActionOfferRefreshTimerHandle);
    }
    if (UMythicEntityActionGrantComponent *Grants =
            ResolveEntityActionGrantComponent()) {
        Grants->AuthorityRevokeAllActionGrants();
    }
    AuthorityRequestedContextActionSubject.Reset();
}

bool AMythicPlayerController::ResolveAndValidateContextActionRequest(
    const FMythicEntityPresentationInstance &Subject,
    const FGameplayTag ActionTag, const uint32 ObservedOfferRevision,
    UMythicEntityActionGrantComponent *&OutGrantComponent,
    UObject *&OutProvider,
    UMythicContextActionDefinition *&OutDefinition,
    UObject *&OutSubjectOwner,
    uint32 &OutProviderSourceRevision,
    FGameplayTag &OutFailureReason) {
    OutGrantComponent = nullptr;
    OutProvider = nullptr;
    OutDefinition = nullptr;
    OutSubjectOwner = nullptr;
    OutProviderSourceRevision = 0;
    OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;

    if (!HasAuthority() || !Subject.IsValid() || !ActionTag.IsValid()
        || !ActionTag.MatchesTag(CONTEXT_ACTION_ROOT)
        || ActionTag.MatchesTag(CONTEXT_ACTION_REASON_ROOT)
        || AuthorityRequestedContextActionSubject != Subject) {
        return false;
    }

    const FMythicContextActionProjectionRuntimePolicy Policy =
        FMythicContextActionProjectionRules::BuildRuntimePolicy(
            ContextActionProjectionPolicy);
    if (!Policy.bValid) {
        OutFailureReason = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }

    UWorld *World = GetWorld();
    const FMythicEntityPresentationView Presentation(World, Subject);
    UObject *SubjectOwner = UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Subject);
    if (!IsValid(SubjectOwner) || SubjectOwner->GetWorld() != World
        || !FMythicContextActionProjectionRules::IsExactResolvedSubject(Subject, Presentation.GetPresentationInstance())) {
        return false;
    }

    const FVector SubjectLocation = Presentation.GetPresentationAnchorWorldLocation();
    FVector ViewLocation;
    FVector ViewForward;
    float SubjectDistanceSquared = 0.0f;
    if (!MythicValidateContextActionDiscovery(
            this, SubjectOwner, SubjectLocation, Policy, ViewLocation,
            ViewForward, SubjectDistanceSquared, OutFailureReason)) {
        return false;
    }

    UMythicEntityActionGrantComponent *GrantComponent =
        ResolveEntityActionGrantComponent();
    FMythicReplicatedContextActionGrant CurrentGrant;
    if (!GrantComponent
        || !GrantComponent->FindActionGrant(Subject, ActionTag, CurrentGrant)
        || CurrentGrant.State != EMythicContextActionGrantState::Available
        || CurrentGrant.OfferRevision != ObservedOfferRevision) {
        OutFailureReason = CONTEXT_ACTION_REASON_STALE;
        return false;
    }

    UObject *BoundProvider = nullptr;
    UMythicContextActionDefinition *BoundDefinition = nullptr;
    uint32 ProviderSourceRevision = 0;
    if (!GrantComponent->AuthorityResolveActionGrantBinding(
            Subject, ActionTag, ObservedOfferRevision, BoundProvider,
            BoundDefinition, ProviderSourceRevision)
        || !IsValid(BoundProvider) || !IsValid(BoundDefinition)) {
        GrantComponent->AuthorityRevokeActionGrant(Subject, ActionTag);
        OutFailureReason = CONTEXT_ACTION_REASON_STALE;
        return false;
    }

    OutFailureReason = FGameplayTag();
    if (!MythicValidateContextActionSpatialRules(
            this, SubjectOwner, SubjectLocation, *BoundDefinition,
            Policy, OutFailureReason)) {
        return false;
    }

    OutGrantComponent = GrantComponent;
    OutProvider = BoundProvider;
    OutDefinition = BoundDefinition;
    OutSubjectOwner = SubjectOwner;
    OutProviderSourceRevision = ProviderSourceRevision;
    return true;
}

void AMythicPlayerController::ServerBeginContextActionHold_Implementation(
    const FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision) {
    auto Reject = [this, &Subject, ActionTag](const FGameplayTag Reason) {
        ClientNotifyContextActionRejected(
            Subject, ActionTag, MythicSanitizeContextActionFailure(Reason));
    };
    ResetPendingContextActionHold();
    if (ObservedOfferRevision <= 0
        || ObservedOfferRevision > static_cast<int64>(MAX_uint32)) {
        Reject(CONTEXT_ACTION_REASON_INVALID_TARGET);
        return;
    }

    UMythicEntityActionGrantComponent *GrantComponent = nullptr;
    UObject *Provider = nullptr;
    UMythicContextActionDefinition *Definition = nullptr;
    UObject *SubjectOwner = nullptr;
    uint32 ProviderSourceRevision = 0;
    FGameplayTag FailureReason;
    const uint32 CompactRevision =
        static_cast<uint32>(ObservedOfferRevision);
    if (!ResolveAndValidateContextActionRequest(
            Subject, ActionTag, CompactRevision, GrantComponent, Provider,
            Definition, SubjectOwner, ProviderSourceRevision, FailureReason)
        || !Definition
        || !FMythicContextActionProjectionRules::IsHoldDurationValid(
            Definition->HoldDurationSeconds)
        || Definition->HoldDurationSeconds <= 0.0f) {
        if (GrantComponent && Definition
            && !FMythicContextActionProjectionRules::IsHoldDurationValid(
                Definition->HoldDurationSeconds)) {
            GrantComponent->AuthorityRevokeActionGrant(Subject, ActionTag);
        }
        Reject(FailureReason.IsValid()
                   ? FailureReason : CONTEXT_ACTION_REASON_UNAVAILABLE);
        return;
    }

    FailureReason = FGameplayTag();
    if (!IMythicContextActionProvider::Execute_CanExecuteContextAction(
            Provider, this, Subject, ActionTag,
            static_cast<int64>(ProviderSourceRevision), FailureReason)) {
        GrantComponent->AuthorityRevokeActionGrant(Subject, ActionTag);
        Reject(FailureReason);
        return;
    }
    UObject *RevalidatedProvider = nullptr;
    UMythicContextActionDefinition *RevalidatedDefinition = nullptr;
    uint32 RevalidatedSourceRevision = 0;
    if (!GrantComponent->AuthorityResolveActionGrantBinding(
            Subject, ActionTag, CompactRevision, RevalidatedProvider,
            RevalidatedDefinition, RevalidatedSourceRevision)
        || RevalidatedProvider != Provider
        || RevalidatedDefinition != Definition
        || RevalidatedSourceRevision != ProviderSourceRevision) {
        Reject(CONTEXT_ACTION_REASON_STALE);
        return;
    }

    PendingContextActionHold.Subject = Subject;
    PendingContextActionHold.ActionTag = ActionTag;
    PendingContextActionHold.OfferRevision = CompactRevision;
    PendingContextActionHold.AuthorityStartSeconds =
        GetContextActionRequestClockSeconds();
    PendingContextActionHold.RequiredDurationSeconds =
        Definition->HoldDurationSeconds;
}

void AMythicPlayerController::ServerCancelContextActionHold_Implementation(
    const FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision) {
    if (!HasAuthority() || ObservedOfferRevision <= 0
        || ObservedOfferRevision > static_cast<int64>(MAX_uint32)) {
        return;
    }
    if (PendingContextActionHold.Matches(
            Subject, ActionTag,
            static_cast<uint32>(ObservedOfferRevision))) {
        ResetPendingContextActionHold();
    }
}

void AMythicPlayerController::ServerExecuteContextAction_Implementation(
    const FMythicEntityPresentationInstance Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision) {
    auto Reject = [this, &Subject, ActionTag](const FGameplayTag Reason) {
        ClientNotifyContextActionRejected(
            Subject, ActionTag, MythicSanitizeContextActionFailure(Reason));
    };
    if (ObservedOfferRevision <= 0
        || ObservedOfferRevision > static_cast<int64>(MAX_uint32)) {
        Reject(CONTEXT_ACTION_REASON_INVALID_TARGET);
        return;
    }

    if (DeferDuringSimulation(*this, [Subject, ActionTag, ObservedOfferRevision](AMythicPlayerController& PC) {
        PC.ServerExecuteContextAction_Implementation(Subject, ActionTag, ObservedOfferRevision);
    })) return;

    const uint32 CompactRevision =
        static_cast<uint32>(ObservedOfferRevision);
    const bool bTargetsPendingHold = PendingContextActionHold.Matches(
        Subject, ActionTag, CompactRevision);
    UMythicEntityActionGrantComponent *GrantComponent = nullptr;
    UObject *Provider = nullptr;
    UMythicContextActionDefinition *Definition = nullptr;
    UObject *SubjectOwner = nullptr;
    uint32 ResolvedProviderSourceRevision = 0;
    FGameplayTag FailureReason;
    if (!ResolveAndValidateContextActionRequest(
            Subject, ActionTag, CompactRevision, GrantComponent, Provider,
            Definition, SubjectOwner, ResolvedProviderSourceRevision,
            FailureReason)
        || !GrantComponent || !IsValid(Provider) || !IsValid(Definition)
        || !IsValid(SubjectOwner)) {
        if (bTargetsPendingHold) {
            ResetPendingContextActionHold();
        }
        Reject(FailureReason);
        return;
    }

    const FMythicAuthorityContextActionDefinitionSignature
        ValidatedDefinitionSignature =
            FMythicAuthorityContextActionDefinitionSignature::Capture(
                *Definition);
    const FMythicContextActionProjectionRuntimePolicy ValidatedPolicy =
        FMythicContextActionProjectionRules::BuildRuntimePolicy(
            ContextActionProjectionPolicy);
    if (!ValidatedPolicy.bValid) {
        GrantComponent->AuthorityRevokeActionGrant(Subject, ActionTag);
        ResetPendingContextActionHold();
        Reject(CONTEXT_ACTION_REASON_UNAVAILABLE);
        return;
    }

    if (!FMythicContextActionProjectionRules::IsHoldDurationValid(
            Definition->HoldDurationSeconds)) {
        GrantComponent->AuthorityRevokeActionGrant(Subject, ActionTag);
        ResetPendingContextActionHold();
        Reject(CONTEXT_ACTION_REASON_UNAVAILABLE);
        return;
    }

    if (Definition->HoldDurationSeconds > 0.0f) {
        const bool bMatchingHold = PendingContextActionHold.Matches(
            Subject, ActionTag, CompactRevision);
        const bool bUnchangedDuration = bMatchingHold
            && FMath::IsNearlyEqual(
                PendingContextActionHold.RequiredDurationSeconds,
                Definition->HoldDurationSeconds, UE_KINDA_SMALL_NUMBER);
        const bool bTimingValid = bUnchangedDuration
            && FMythicContextActionProjectionRules::
                IsHoldCompletionTimingValid(
                    PendingContextActionHold.AuthorityStartSeconds,
                    GetContextActionRequestClockSeconds(),
                    Definition->HoldDurationSeconds);
        // A completion attempt consumes the timed handshake whether it was early, stale, or valid.
        ResetPendingContextActionHold();
        if (!bTimingValid) {
            Reject(CONTEXT_ACTION_REASON_STALE);
            return;
        }
    } else {
        // Tap actions remain immediate and cannot leave an unrelated timed authorization resident.
        ResetPendingContextActionHold();
    }

    UObject *ConsumedProvider = nullptr;
    UMythicContextActionDefinition *ConsumedDefinition = nullptr;
    uint32 ConsumedProviderSourceRevision = 0;
    if (!GrantComponent->AuthorityConsumeActionGrantBinding(
            Subject, ActionTag, CompactRevision, ConsumedProvider,
            ConsumedDefinition, ConsumedProviderSourceRevision)
        || !IsValid(ConsumedProvider) || !IsValid(ConsumedDefinition)
        || !IsValid(SubjectOwner)
        || ConsumedProvider != Provider
        || ConsumedDefinition != Definition
        || ConsumedProviderSourceRevision
               != ResolvedProviderSourceRevision) {
        ResetPendingContextActionHold();
        Reject(CONTEXT_ACTION_REASON_STALE);
        return;
    }

    // The exact lease is gone before provider code runs, so Blueprint/native re-entry cannot replay the same issuance.
    FailureReason = FGameplayTag();
    if (!IMythicContextActionProvider::Execute_CanExecuteContextAction(
            ConsumedProvider, this, Subject, ActionTag,
            static_cast<int64>(ConsumedProviderSourceRevision),
            FailureReason)) {
        Reject(FailureReason);
        return;
    }

    // CanExecute is a Blueprint/native domain callback. Prove its retained issuer and exact embodiment are still live
    // before crossing the mutating callback, even though the one-shot lease has already been consumed.
    UWorld *World = GetWorld();
    const FMythicEntityPresentationView CurrentPresentation(World, Subject);
    if (!IsValid(ConsumedProvider) || !IsValid(ConsumedDefinition)
        || !IsValid(SubjectOwner) || !CurrentPresentation.IsValid()
        || UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Subject) != SubjectOwner
        || AuthorityRequestedContextActionSubject != Subject
        || !ValidatedDefinitionSignature.Matches(*ConsumedDefinition)
        || !ConsumedProvider->GetClass()->ImplementsInterface(
            UMythicContextActionProvider::StaticClass())
        || !UMythicEntityActionGrantComponent::DoesProviderBelongToSubject(
            ConsumedProvider, SubjectOwner)) {
        Reject(CONTEXT_ACTION_REASON_STALE);
        return;
    }

    const FVector CurrentSubjectLocation =
        CurrentPresentation.GetPresentationAnchorWorldLocation();
    FVector CurrentViewLocation;
    FVector CurrentViewForward;
    float CurrentSubjectDistanceSquared = 0.0f;
    FailureReason = FGameplayTag();
    if (!MythicValidateContextActionDiscovery(
            this, SubjectOwner, CurrentSubjectLocation, ValidatedPolicy,
            CurrentViewLocation, CurrentViewForward,
            CurrentSubjectDistanceSquared, FailureReason)
        || !MythicValidateContextActionSpatialRules(
            this, SubjectOwner, CurrentSubjectLocation,
            *ConsumedDefinition, ValidatedPolicy, FailureReason)) {
        Reject(FailureReason);
        return;
    }
    FailureReason = FGameplayTag();
    if (!IMythicContextActionProvider::Execute_ExecuteContextAction(
            ConsumedProvider, this, Subject, ActionTag,
            static_cast<int64>(ConsumedProviderSourceRevision),
            FailureReason)) {
        Reject(FailureReason);
        return;
    }
}

void AMythicPlayerController::ClientNotifyContextActionRejected_Implementation(
    const FMythicEntityPresentationInstance Subject, const FGameplayTag ActionTag,
    const FGameplayTag SafeReasonTag) {
    const FGameplayTag Reason = MythicSanitizeContextActionFailure(SafeReasonTag);
    const FPrimaryAssetId DefinitionId(UMythicContextActionDefinition::PrimaryAssetType, ActionTag.GetTagName());
    const UMythicContextActionDefinition *Definition = Cast<UMythicContextActionDefinition>(
        UAssetManager::Get().GetPrimaryAssetObject(DefinitionId));
    const FText *Override = Definition ? Definition->UnavailableReasonTextOverrides.Find(Reason) : nullptr;
    PresentContextActionRejection(Subject, ActionTag,
        Override && !Override->IsEmpty() ? *Override : MythicDescribeContextActionFailure(Reason), Reason);
}

void AMythicPlayerController::PresentContextActionRejection(
    const FMythicEntityPresentationInstance &Subject, const FGameplayTag ActionTag,
    const FText &Message, const FGameplayTag Reason, const bool bPrecheck) {
    if (OnContextActionRejected.IsBound()
        && OnContextActionRejected.Execute(Subject, ActionTag, Message, bPrecheck)) {
        return;
    }

    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = Message;
    Notice.StackKey = Reason == CONTEXT_ACTION_REASON_INVENTORY_FULL
        ? FName(TEXT("Inventory.Full")) : Reason.GetTagName();
    RaiseHudNotice(Notice);
}

bool AMythicPlayerController::ServerRequestNpcDialogue_Validate(AMythicNPCCharacter *NPC) {
    return NPC != nullptr;
}

void AMythicPlayerController::OfferNpcQuestIfAny(AMythicNPCCharacter *NPC) {
    if (!IsValid(NPC) || NPC->GetWorld() != GetWorld()) {
        return;
    }
    if (UObjectiveDefinition *Offer = NPC->GetQuestOffer()) {
        FObjectiveProgress Progress;
        EObjectiveOfferResult Result = EObjectiveOfferResult::Invalid;
        if (!NPC->IsActorInTradeRange(GetPawn())) {
            Result = EObjectiveOfferResult::OutOfRange;
        }
        else if (ObjectiveTracker) {
            Result = ObjectiveTracker->ServerTryAddObjective(Offer, Progress);
        }

        if (Result == EObjectiveOfferResult::Assigned ||
            Result == EObjectiveOfferResult::AlreadyActive ||
            Result == EObjectiveOfferResult::AlreadyCompleted ||
            Result == EObjectiveOfferResult::OutOfRange ||
            Result == EObjectiveOfferResult::PrerequisitesNotMet) {
            const EObjectiveNotifyCategory Category = (Result == EObjectiveOfferResult::Assigned
                                                       || Result == EObjectiveOfferResult::OutOfRange
                                                       || Result == EObjectiveOfferResult::PrerequisitesNotMet)
                ? EObjectiveNotifyCategory::Assignment
                : EObjectiveNotifyCategory::Duplicate;
            ClientNotifyObjectiveResult(Offer->GetCalloutText(Progress.bCompleted), Category, Result,
                                        Progress.CurrentCount, Offer->RequiredCount, true, false, 0);
        }
    }
}

void AMythicPlayerController::ServerRequestNpcDialogue_Implementation(AMythicNPCCharacter *NPC) {
    if (!HasAuthority() || !IsValid(NPC) || NPC->GetWorld() != GetWorld() || !GetPawn()
        || !NPC->IsActorInTradeRange(GetPawn())) {
        return;
    }

    OfferNpcQuestIfAny(NPC);
    NotifyTalkedToNPC(NPC->GetQuestNpcTag());
    if (ObjectiveTracker && InventoryComponent) {
        ObjectiveTracker->ServerTurnInDeliveriesTo(NPC->GetQuestNpcTag(), InventoryComponent);
    }

    if (const AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>()) {
        if (UMythicDialogueComponent *Dialogue = PS->GetDialogueComponent(); Dialogue && Dialogue->TryStartDialogue(NPC)) {
            return;
        }
    }

    const FText Line = NPC->SelectDialogueFor(this);
    ClientReceiveNpcDialogue(NPC, Line);
}

void AMythicPlayerController::ClientReceiveNpcDialogue_Implementation(AMythicNPCCharacter *NPC, const FText &Line) {
    if (IsValid(NPC)) {
        NPC->FireBark(Line, this);
    }
}

void AMythicPlayerController::ClientOpenNpcTrade_Implementation(
    AMythicNPCCharacter *NPC) {
    if (IsValid(NPC)) {
        NPC->OpenTradeForLocalController(this);
    }
}


bool AMythicPlayerController::ServerPerformSocialVerb_Validate(AMythicNPCCharacter *NPC, EMythicSocialVerb Verb) {
    return NPC != nullptr;
}

void AMythicPlayerController::ServerPerformSocialVerb_Implementation(AMythicNPCCharacter *NPC, EMythicSocialVerb Verb) {
    if (!HasAuthority() || !IsValid(NPC)) {
        return;
    }
    if (!NPC->IsActorInTradeRange(GetPawn())) {
        return;
    }
    if (Verb >= EMythicSocialVerb::COUNT) {
        return;
    }

    const FMythicSocialReactionResult Result = NPC->ResolveSocialVerb(Verb, this);
    NPC->ApplySocialReaction(Result, Verb, this);

    ClientReceiveSocialReaction(NPC, Verb, Result.Reaction, UMythicSocialVerbLibrary::DefaultBarkFor(Verb, Result.Reaction));
}

void AMythicPlayerController::ClientReceiveSocialReaction_Implementation(AMythicNPCCharacter *NPC, EMythicSocialVerb Verb, EMythicSocialReaction Reaction, const FText &Line) {
    if (IsValid(NPC)) {
        NPC->FireReaction(Verb, Reaction, Line, this);
    }
}

bool AMythicPlayerController::ServerRecruitNpc_Validate(AMythicNPCCharacter *NPC) {
    return NPC != nullptr;
}

void AMythicPlayerController::ServerRecruitNpc_Implementation(AMythicNPCCharacter *NPC) {
    if (!HasAuthority() || !IsValid(NPC)) {
        return;
    }
    if (!NPC->IsActorInTradeRange(GetPawn()) || !NPC->IsRecruitable()) {
        return;
    }

    UMythicPartySubsystem *Party = GetWorld() ? GetWorld()->GetSubsystem<UMythicPartySubsystem>() : nullptr;
    if (!Party) {
        return;
    }
    OfferNpcQuestIfAny(NPC);
    if (Party->IsInParty(NPC)) {
        ClientReceiveNpcDialogue(NPC, NPC->SelectDialogueFor(this));
        return;
    }
    // The gates UNPCDefinition documents. Checked here rather than on entry: this RPC is the ONLY interaction verb
    // a recruitable NPC has (MythicNPCCharacter routes every interact through it and returns), so refusing early
    // left them mute - no dialogue, no quest - instead of merely unrecruited.
    {
        FGameplayTagContainer PlayerTags;
        if (const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(this)) {
            ASC->GetOwnedGameplayTags(PlayerTags);
        }

        float Standing = 0.0f;
        const UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
        if (const AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>()) {
            const UMythicFactionStandingComponent *Faction = PS->GetFactionStanding();
            const UMythicFactionDatabase *FactionDB = LWS ? LWS->GetFactionDatabase() : nullptr;
            if (Faction && FactionDB) {
                Standing = Faction->GetStanding(MythicCurrency::ResolveActorFaction(NPC, FactionDB));
            }
        }

        const float Threshold = UMythicRelationsAndLawSettings::Get().RecruitStandingThreshold;

        if (!FMythicRecruitRules::MeetsTagGate(PlayerTags, NPC->GetNPCDataRef().TagsRequiredToRecruit)) {
            UE_LOG(Myth, Verbose, TEXT("ServerRecruitNpc: '%s' refused - the player lacks %s."),
                   *GetNameSafe(NPC), *NPC->GetNPCDataRef().TagsRequiredToRecruit.ToStringSimple());
            ClientReceiveRecruitResult(NPC, false);
            return;
        }
        if (!FMythicRecruitRules::MeetsStandingGate(Standing, Threshold)) {
            UE_LOG(Myth, Verbose, TEXT("ServerRecruitNpc: '%s' refused - standing %.1f is below %.1f."),
                   *GetNameSafe(NPC), Standing, Threshold);
            ClientReceiveRecruitResult(NPC, false);
            return;
        }
    }

    if (!NPC->CognitiveBrain) {
        UE_LOG(Myth, Warning, TEXT("ServerRecruitNpc: '%s' is recruitable but has no cognitive brain â€” cannot be a companion."), *GetNameSafe(NPC));
        return;
    }
    const FMassEntityHandle Src = NPC->CognitiveBrain->GetSourceEntity();
    if (!Src.IsValid()) {
        UE_LOG(Myth, Warning, TEXT("ServerRecruitNpc: '%s' has no valid MASS source entity â€” cannot be a companion."), *GetNameSafe(NPC));
        return;
    }
    FString RecruiterKey;
    if (const AMythicPlayerState *RecruiterPS = GetPlayerState<AMythicPlayerState>()) {
        RecruiterKey = RecruiterPS->GetCanonicalPlayerKey();
    }
    const bool bOk = Party->AddCompanion(RecruiterKey, NPC, Src);
    ClientReceiveRecruitResult(NPC, bOk);
}

void AMythicPlayerController::ClientReceiveRecruitResult_Implementation(AMythicNPCCharacter *NPC, bool bSucceeded) {
}

bool AMythicPlayerController::ServerIssueCompanionOrder_Validate(AMythicNPCCharacter *Companion, EMythicCompanionOrder Order, AActor *OrderTarget) {
    return true;
}

void AMythicPlayerController::ServerIssueCompanionOrder_Implementation(AMythicNPCCharacter *Companion, EMythicCompanionOrder Order, AActor *OrderTarget) {
    UMythicPartySubsystem *Party = GetWorld() ? GetWorld()->GetSubsystem<UMythicPartySubsystem>() : nullptr;
    if (!Party) {
        return;
    }
    FString PlayerKey;
    if (const AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>()) {
        PlayerKey = PS->GetCanonicalPlayerKey();
    }
    if (PlayerKey.IsEmpty()) {
        return;
    }
    Party->IssueCompanionOrder(PlayerKey, Companion, Order, OrderTarget);
}

bool AMythicPlayerController::ServerSetSessionRule_Validate(FGameplayTag Rule, float Value) {
    return Rule.IsValid() && Rule.MatchesTag(SESSION_RULE) && FMath::IsFinite(Value);
}

void AMythicPlayerController::ServerSetSessionRule_Implementation(FGameplayTag Rule, float Value) {
    if (!HasAuthority()) {
        return;
    }
    // The window counts refused writes too: a guest is the one caller that can flood this RPC, and every
    // refusal costs a log line plus a reliable client RPC, so only the first refusal in a window answers.
    const double Now = FPlatformTime::Seconds();
    if (Now - SessionRuleWindowStartSeconds >= 1.0) {
        SessionRuleWindowStartSeconds = Now;
        SessionRuleWritesInWindow = 0;
    }
    const int32 MaxWrites = FMath::Max(1, GetDefault<UMythicSessionSettings>()->MaxRuleWritesPerSecond);
    if (++SessionRuleWritesInWindow > MaxWrites) {
        UE_LOG(Myth, Verbose, TEXT("ServerSetSessionRule: %s exceeded %d writes this second; '%s' dropped."),
               *GetNameSafe(this), MaxWrites, *Rule.ToString());
        return;
    }

    const AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>();
    if (!PS || !PS->IsSessionAdmin()) {
        if (SessionRuleWritesInWindow == 1) {
            UE_LOG(Myth, Warning, TEXT("ServerSetSessionRule: %s is not the session admin; write to '%s' ignored."),
                   *GetNameSafe(this), *Rule.ToString());
            FMythicHudNotice Notice;
            Notice.Kind = EMythicNoticeKind::Warning;
            Notice.Text = NSLOCTEXT("Mythic", "SessionRuleNotAdmin", "Only the host can change session rules.");
            Notice.Accent = FLinearColor(0.78f, 0.35f, 0.30f);
            Notice.StackKey = FName(TEXT("SessionRule.NotAdmin"));
            ClientRaiseHudNotice(Notice);
        }
        return;
    }

    AMythicGameState *GS = GetWorld() ? GetWorld()->GetGameState<AMythicGameState>() : nullptr;
    if (!GS) {
        return;
    }
    GS->AuthoritySetSessionRule(Rule, Value, this);
}

void AMythicPlayerController::ClientReceiveHarvestFeedback_Implementation(
    const FMythicHarvestClientFeedback &Feedback) {
    // Every authority response carries a positive sequence, allowing this unreliable
    // presentation stream to discard duplicates and reordered older feedback.
    if (Feedback.ServerSequence > 0) {
        if (Feedback.ServerSequence <= LastPresentedHarvestFeedbackSequence) {
            return;
        }
        LastPresentedHarvestFeedbackSequence = Feedback.ServerSequence;
    }
    OnHarvestFeedback(Feedback);
    if (Feedback.Outcome != EMythicHarvestOutcome::Rejected) {
        return;
    }

    const FText ToolName = Feedback.RequiredToolType
        ? Feedback.RequiredToolType->DisplayName
        : NSLOCTEXT("MythicHarvest", "GenericTool", "the proper tool");
    FText Message;
    switch (Feedback.RejectReason) {
        case EMythicHarvestRejectReason::NoTool:
        case EMythicHarvestRejectReason::WrongTool:
            Message = FText::Format(
                NSLOCTEXT("MythicHarvest", "RequiresTool", "Requires {0}"),
                ToolName);
            break;
        case EMythicHarvestRejectReason::ToolTierTooLow:
            Message = FText::Format(
                NSLOCTEXT("MythicHarvest", "RequiresToolTier",
                          "Requires {0} (Tier {1})"),
                ToolName, FText::AsNumber(Feedback.RequiredToolTier));
            break;
        case EMythicHarvestRejectReason::ToolBroken:
            Message = FText::Format(
                NSLOCTEXT("MythicHarvest", "ToolBroken", "{0} is broken"),
                ToolName);
            break;
        case EMythicHarvestRejectReason::NodeDepleted:
            Message = NSLOCTEXT("MythicHarvest", "NodeDepleted",
                                "This resource is regrowing");
            break;
        case EMythicHarvestRejectReason::ClaimedByOther:
            Message = NSLOCTEXT("MythicHarvest", "ClaimedByOther",
                                "Another player is harvesting this resource");
            break;
        case EMythicHarvestRejectReason::OutOfRange:
            Message = NSLOCTEXT("MythicHarvest", "OutOfRange",
                                "Move closer to harvest");
            break;
        case EMythicHarvestRejectReason::NoLineOfSight:
            Message = NSLOCTEXT("MythicHarvest", "NoLineOfSight",
                                "The resource is obstructed");
            break;
        default:
            return;
    }

    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = Message;
    Notice.Accent = FLinearColor(0.95f, 0.68f, 0.22f);
    Notice.StackKey = FName(TEXT("HarvestRequirement"));
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyProficiencyLevel_Implementation(const FText &ProfName, int32 NewLevel, const FText &MilestoneName) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Progression;
    Notice.Text = FText::Format(NSLOCTEXT("Mythic", "ProfLevelUp", "{0}  Lv {1}"), ProfName, FText::AsNumber(NewLevel));
    Notice.Detail = MilestoneName.IsEmpty()
                        ? FText::GetEmpty()
                        : FText::Format(NSLOCTEXT("Mythic", "MilestoneUnlocked", "{0} unlocked"), MilestoneName);
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyCompanionDeparted_Implementation(const FText &Name, FVector Location) {
}

void AMythicPlayerController::ClientNotifyCompanionBetrayed_Implementation(const FText &Name, FVector Location) {
}

void AMythicPlayerController::ClientNotifyObjective_Implementation(const FText &DisplayText, int32 Current, int32 Required, bool bCompleted, int32 StackIndex,
                                                                   const FText &QuestTitle) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Objective;
    Notice.Text = DisplayText;
    Notice.Detail = QuestTitle;
    Notice.Accent = FLinearColor(0.86f, 0.81f, 0.70f);
    Notice.StackKey = FName(*DisplayText.ToString());
    Notice.Count = Current;
    Notice.Total = Required;
    Notice.bTerminal = bCompleted;
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyObjectiveResult_Implementation(const FText &DisplayText, EObjectiveNotifyCategory Category,
                                                                         EObjectiveOfferResult OfferResult, int32 Current, int32 Required,
                                                                         bool bRewardSucceeded, bool bRewardDroppedNearby, int32 StackIndex) {
}

void AMythicPlayerController::RaiseHudNotice(const FMythicHudNotice &Notice) {
    OnHudNotice.Broadcast(Notice);
}

void AMythicPlayerController::ClientRaiseHudNotice_Implementation(const FMythicHudNotice &Notice) {
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientPokeHudElement_Implementation(FName ElementName) {
    if (ElementName.IsNone()) {
        return;
    }
    if (UMythicHUDLayout *Layout = FindLocalHUDLayout()) {
        Layout->PokeElementByName(ElementName);
    }
}

UMythicHUDLayout *AMythicPlayerController::FindLocalHUDLayout() {
    if (UMythicHUDLayout *Cached = LocalHUDLayout.Get()) {
        return Cached;
    }
    if (!IsLocalController()) {
        return nullptr;
    }
    for (TObjectIterator<UMythicHUDLayout> It; It; ++It) {
        UMythicHUDLayout *Layout = *It;
        if (IsValid(Layout) && !Layout->HasAnyFlags(RF_ClassDefaultObject) && Layout->GetOwningPlayer() == this) {
            LocalHUDLayout = Layout;
            return Layout;
        }
    }
    return nullptr;
}

void AMythicPlayerController::ClientNotifyLootPickup_Implementation(const FText &ItemName, int32 Quantity, FLinearColor RarityColor) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Loot;
    Notice.Text = ItemName;
    Notice.Accent = RarityColor;
    Notice.Count = FMath::Max(1, Quantity);
    Notice.StackKey = FName(*ItemName.ToString());
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyRewardCelebration_Implementation(UItemDefinition *ItemDef, int32 Quantity) {
    OnRewardCelebration(ItemDef, Quantity);
}

void AMythicPlayerController::ClientNotifyTradeResult_Implementation(EMythicTradeResult Result) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = MythicTrade::DescribeResult(Result);
    Notice.Accent = FLinearColor(0.78f, 0.35f, 0.30f);
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyEnvironmentHazard_Implementation(const FText &HazardName, bool bOnset) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = bOnset ? HazardName : FText::Format(NSLOCTEXT("Mythic", "HazardEnded", "{0} passed"), HazardName);
    Notice.Accent = bOnset ? FLinearColor(0.85f, 0.55f, 0.22f) : FLinearColor(0.60f, 0.66f, 0.60f);
    Notice.StackKey = FName(*HazardName.ToString());
    Notice.bTerminal = !bOnset;
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyItemDurability_Implementation(const FText &ItemName, EMythicItemDurabilityBeat Beat) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    switch (Beat) {
        case EMythicItemDurabilityBeat::Broken:
            Notice.Text = FText::Format(NSLOCTEXT("Mythic", "ItemBroke", "{0} broke"), ItemName);
            Notice.Accent = FLinearColor(0.80f, 0.28f, 0.24f);
            break;
        case EMythicItemDurabilityBeat::Repaired:
            Notice.Text = FText::Format(NSLOCTEXT("Mythic", "ItemRepaired", "{0} repaired"), ItemName);
            Notice.Accent = FLinearColor(0.45f, 0.72f, 0.42f);
            break;
        default:
            Notice.Text = FText::Format(NSLOCTEXT("Mythic", "ItemWorn", "{0} is nearly broken"), ItemName);
            Notice.Accent = FLinearColor(0.85f, 0.70f, 0.30f);
            break;
    }
    Notice.StackKey = FName(*ItemName.ToString());
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::NotifyItemAcquired(const UItemDefinition *ItemDef, int32 Quantity) {
    if (!ItemDef || Quantity <= 0) {
        return;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative()) {
        return;
    }
    FGameplayEventData Payload;
    Payload.EventTag = GAS_EVENT_ITEM_ACQUIRED;
    Payload.Instigator = GetPawn();
    Payload.Target = ASC->GetAvatarActor();
    Payload.OptionalObject = ItemDef;
    MythicStampItemIdentity(Payload, ItemDef);
    Payload.EventMagnitude = static_cast<float>(Quantity);
    ASC->HandleGameplayEvent(GAS_EVENT_ITEM_ACQUIRED, &Payload);
}

void AMythicPlayerController::NotifyItemUsed(const UItemDefinition *ItemDef, int32 Quantity) {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    const bool bServerAuth = ASC && ASC->IsOwnerActorAuthoritative();
    const bool bValidPayload = ItemDef && ItemDef->ItemType.IsValid();
    if (!MythicObjectiveEvents::ShouldEmitObjectiveEvent(bServerAuth, bValidPayload) || Quantity <= 0) {
        return;
    }
    FGameplayEventData Payload;
    Payload.EventTag = GAS_EVENT_ITEM_USED;
    Payload.Instigator = GetPawn();
    Payload.Target = ASC->GetAvatarActor();
    Payload.OptionalObject = ItemDef;
    MythicStampItemIdentity(Payload, ItemDef);
    Payload.EventMagnitude = static_cast<float>(Quantity);
    ASC->HandleGameplayEvent(GAS_EVENT_ITEM_USED, &Payload);
}

void AMythicPlayerController::NotifyItemEquipped(const UItemDefinition *ItemDef) {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    const bool bServerAuth = ASC && ASC->IsOwnerActorAuthoritative();
    const bool bValidPayload = ItemDef && ItemDef->ItemType.IsValid();
    if (!MythicObjectiveEvents::ShouldEmitObjectiveEvent(bServerAuth, bValidPayload)) {
        return;
    }
    FGameplayEventData Payload;
    Payload.EventTag = GAS_EVENT_ITEM_EQUIPPED;
    Payload.Instigator = GetPawn();
    Payload.Target = ASC->GetAvatarActor();
    Payload.OptionalObject = ItemDef;
    MythicStampItemIdentity(Payload, ItemDef);
    Payload.EventMagnitude = 1.0f;
    ASC->HandleGameplayEvent(GAS_EVENT_ITEM_EQUIPPED, &Payload);
}

void AMythicPlayerController::NotifyTalkedToNPC(const FGameplayTag &NpcTag) {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    const bool bServerAuth = ASC && ASC->IsOwnerActorAuthoritative();
    if (!MythicObjectiveEvents::ShouldEmitObjectiveEvent(bServerAuth, NpcTag.IsValid())) {
        return;
    }
    FGameplayEventData Payload;
    Payload.EventTag = GAS_EVENT_TALKED_TO_NPC;
    Payload.Instigator = GetPawn();
    Payload.Target = ASC->GetAvatarActor();
    Payload.TargetTags.AddTag(NpcTag);
    Payload.EventMagnitude = 1.0f;
    ASC->HandleGameplayEvent(GAS_EVENT_TALKED_TO_NPC, &Payload);
}

void AMythicPlayerController::ClientShowShieldBroken_Implementation() {
    APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }
    UWorld *World = AvatarPawn->GetWorld();
    if (!World) {
        return;
    }
    if (UMythicDamageNumberSubsystem *DamageNumbers = World->GetSubsystem<UMythicDamageNumberSubsystem>()) {
        const FVector Location = AvatarPawn->GetActorLocation() + FVector(0.0f, 0.0f, 70.0f);
        DamageNumbers->AddCombatText(Location + FVector(0.0f, 0.0f, 40.0f), TEXT("Shield Broken!"),
                                     FLinearColor(0.6f, 0.9f, 1.0f), 1.5f);
    }
}

void AMythicPlayerController::ClientShowDodge_Implementation() {
    const APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }
    UWorld *World = AvatarPawn->GetWorld();
    if (!World) {
        return;
    }
    if (UMythicDamageNumberSubsystem *DamageNumbers = World->GetSubsystem<UMythicDamageNumberSubsystem>()) {
        DamageNumbers->AddDodgeNumber(AvatarPawn->GetActorLocation() + FVector(0.0f, 0.0f, 90.0f));
    }
}

void AMythicPlayerController::QueueResolvedCombatText(const FMythicResolvedCombatTextEvent &Event) {
    if (!HasAuthority()) {
        return;
    }

    PendingResolvedCombatText.Add(Event);
    const int32 MaxBatchSize = FMath::Max(1, UMythicReplicationSettings::Get().MaxResolvedCombatTextBatchSize);
    if (PendingResolvedCombatText.Num() >= MaxBatchSize) {
        FlushResolvedCombatTextQueue();
        return;
    }

    if (!ResolvedCombatTextFlushTimer.IsValid()) {
        ResolvedCombatTextFlushTimer = GetWorldTimerManager().SetTimerForNextTick(
            this, &AMythicPlayerController::FlushResolvedCombatTextQueue);
    }
}

void AMythicPlayerController::FlushResolvedCombatTextQueue() {
    if (ResolvedCombatTextFlushTimer.IsValid()) {
        GetWorldTimerManager().ClearTimer(ResolvedCombatTextFlushTimer);
    }
    ResolvedCombatTextFlushTimer.Invalidate();
    if (PendingResolvedCombatText.IsEmpty()) {
        return;
    }

    TArray<FMythicResolvedCombatTextEvent> Batch = MoveTemp(PendingResolvedCombatText);
    PendingResolvedCombatText.Reset();
    ClientReceiveResolvedCombatTextBatch(Batch);
}

void AMythicPlayerController::ClientReceiveResolvedCombatTextBatch_Implementation(
    const TArray<FMythicResolvedCombatTextEvent> &Events) {
    if (UWorld *World = GetWorld()) {
        UMythicEntityAttentionSubsystem *Attention = GetLocalPlayer()
            ? GetLocalPlayer()->GetSubsystem<
                  UMythicEntityAttentionSubsystem>()
            : nullptr;
        UMythicDamageNumberSubsystem *DamageNumbers =
            World->GetSubsystem<UMythicDamageNumberSubsystem>();
        for (const FMythicResolvedCombatTextEvent &Event : Events) {
            if (DamageNumbers) {
                DamageNumbers->AddResolvedCombatText(Event);
            }
            AActor *RelevantSubject = Event.bOutgoingForViewer
                ? Event.TargetActor.Get() : Event.SourceActor.Get();
            const UMythicEntityPresentationComponent *Presentation =
                IsValid(RelevantSubject)
                ? RelevantSubject->FindComponentByClass<
                      UMythicEntityPresentationComponent>()
                : nullptr;
            if (Attention && Presentation) {
                Attention->NotifyAttentionSignal(
                    Presentation->GetPresentationInstance(),
                    Event.bOutgoingForViewer
                        ? EMythicEntityAttentionSignalKind::Combat
                        : EMythicEntityAttentionSignalKind::CombatFromSubjectToViewer,
                    3.0f, Event.bCritical ? 1.0f : 0.75f);
            }
        }
    }
}

void AMythicPlayerController::ClientShowCombatCallout_Implementation(const FText &Text, FLinearColor Color, float Lifetime) {
    const APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn || Text.IsEmpty()) {
        return;
    }
    UWorld *World = AvatarPawn->GetWorld();
    if (!World) {
        return;
    }
    if (UMythicDamageNumberSubsystem *DamageNumbers = World->GetSubsystem<UMythicDamageNumberSubsystem>()) {
        const FVector Loc = AvatarPawn->GetActorLocation() + FVector(0.0f, 0.0f, 90.0f);
        DamageNumbers->AddCombatText(Loc, Text, Color, Lifetime, EMythicCombatTextOrigin::Callout);
    }
}

void AMythicPlayerController::ClientNotifyExhausted_Implementation(bool bExhausted) {
    const APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }
    UWorld *World = AvatarPawn->GetWorld();
    if (!World) {
        return;
    }
    if (UMythicDamageNumberSubsystem *DamageNumbers = World->GetSubsystem<UMythicDamageNumberSubsystem>()) {
        const FVector Loc = AvatarPawn->GetActorLocation() + FVector(0.0f, 0.0f, 90.0f);
        if (bExhausted) {
            DamageNumbers->AddCombatText(Loc, TEXT("Winded!"), FLinearColor(1.0f, 0.55f, 0.1f), 1.2f);
        }
        else {
            DamageNumbers->AddCombatText(Loc, TEXT("Recovered"), FLinearColor(0.45f, 0.9f, 0.45f), 1.0f);
        }
    }
}

void AMythicPlayerController::CheckZoneEntry() {
    if (!HasAuthority()) {
        return;
    }
    APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }
    UMythicLivingWorldSubsystem *LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const UMythicTerritoryGrid *Grid = LW ? LW->GetTerritoryGrid() : nullptr;
    if (!Grid) {
        return;
    }
    const FMythicCellCoord Cell = Grid->WorldToCell(AvatarPawn->GetActorLocation());

    FMythicSettlementData Data;
    const int32 NewSettlementId = LW->CopySettlementAtCell(Cell, Data) ? Data.SettlementId : INDEX_NONE;
    if (NewSettlementId != LastSettlementId) {
        LastSettlementId = NewSettlementId;
        if (NewSettlementId != INDEX_NONE) {
            DiscoveredSettlements.Add(NewSettlementId);
        }
    }

    const FMythicFactionId DomFaction = Grid->GetDominantFaction(Cell);
    if (DomFaction.Index != LastTerritoryFactionIndex) {
        LastTerritoryFactionIndex = DomFaction.Index;

        AMythicPlayerState *PS = GetPlayerState<AMythicPlayerState>();
        UMythicFactionStandingComponent *Standing = PS ? PS->GetFactionStanding() : nullptr;
        const bool bUnwelcome = DomFaction.IsValid() && Standing
            && Standing->TierForStanding(Standing->GetStanding(DomFaction)) == EMythicStandingTier::Hostile;
        if (bUnwelcome) {
            if (UMythicActionEventSubsystem *ActionSub = GetWorld() ? GetWorld()->GetSubsystem<UMythicActionEventSubsystem>() : nullptr) {
                FMythicActionEvent Trespass;
                Trespass.Perpetrator = AvatarPawn;
                Trespass.VictimFactionOverride = DomFaction;
                Trespass.OverrideCell = Cell;
                Trespass.ActionTag = TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS;
                Trespass.CategoryFlags = EMythicEventCategory::Social;
                if (PS) {
                    Trespass.PerpPlayerKey = PS->GetCanonicalPlayerKey();
                }
                ActionSub->SubmitAction(Trespass);
            }
        }
    }
}

bool AMythicPlayerController::CanFastTravel(const TSet<int32> &Discovered, int32 SettlementId, bool bBlocked) {
    return SettlementId != INDEX_NONE && !bBlocked && Discovered.Contains(SettlementId);
}

bool AMythicPlayerController::ServerFastTravel_Validate(int32 SettlementId) {
    return true;
}

void AMythicPlayerController::ServerFastTravel_Implementation(int32 SettlementId) {
    if (!HasAuthority()) {
        return;
    }
    APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }

    bool bBlocked = false;
    if (const UAbilitySystemComponent *ASC = GetAbilitySystemComponent()) {
        bBlocked = ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT);
    }
    const bool bOverloaded = IsOverloadedForFastTravel();

    const bool bBetweenOk =
        MythicFastTravel::CanFastTravelBetween(DiscoveredSettlements, LastSettlementId, SettlementId, bBlocked);
    if (!MythicFastTravel::CanFastTravelWithCargo(bBetweenOk, bOverloaded)) {
        return;
    }

    UMythicLivingWorldSubsystem *LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    if (!LW) {
        return;
    }

    FVector Anchor = FVector::ZeroVector;
    bool bResolved = false;
    if (const AMythicSettlement *Settlement = LW->GetSettlementActorSafe(SettlementId)) {
        Anchor = Settlement->GetActorLocation();
        bResolved = true;
    }
    else {
        FMythicSettlementData Data;
        if (LW->CopySettlementById(SettlementId, Data)) {
            if (const UMythicTerritoryGrid *Grid = LW->GetTerritoryGrid()) {
                Anchor = Grid->CellToWorld(Data.CenterCell);
                Anchor.Z = AvatarPawn->GetActorLocation().Z;
                bResolved = true;
            }
        }
    }
    if (!bResolved) {
        return;
    }

    Anchor.Z += 100.0f;
    EnterContextActionAuthorityBarrier();
    AvatarPawn->TeleportTo(Anchor, AvatarPawn->GetActorRotation());
}

bool AMythicPlayerController::IsOverloadedForFastTravel() const {
    return false;
}

bool AMythicPlayerController::ServerFastTravelToPOI_Validate(int32 POIId) {
    return true;
}

void AMythicPlayerController::ServerFastTravelToPOI_Implementation(int32 POIId) {
    if (!HasAuthority()) {
        return;
    }
    APawn *AvatarPawn = GetPawn();
    if (!AvatarPawn) {
        return;
    }
    auto *POI = GetWorld()->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    if (!POI) {
        return;
    }

    if (const UAbilitySystemComponent *ASC = GetAbilitySystemComponent()) {
        if (ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT)) {
            ClientNotifyFastTravelRefused(NSLOCTEXT("Mythic", "TravelInCombat", "Not while you are being hunted."));
            return;
        }
    }
    if (IsOverloadedForFastTravel()) {
        ClientNotifyFastTravelRefused(NSLOCTEXT("Mythic", "TravelOverloaded", "Too heavily laden to travel. Drop something, or walk."));
        return;
    }
    if (!POI->IsPOIUnlocked(POIId)) {
        ClientNotifyFastTravelRefused(NSLOCTEXT("Mythic", "TravelUnknownDest", "You have not found that place yet."));
        return;
    }
    if (POI->ResolveCurrentPOI(AvatarPawn->GetActorLocation()) == INDEX_NONE) {
        ClientNotifyFastTravelRefused(NSLOCTEXT("Mythic", "TravelNotAtNode", "You can only depart from a landmark you have found."));
        return;
    }

    EnterContextActionAuthorityBarrier();
    POI->ServerFastTravelToPOI(AvatarPawn, POIId);
}

void AMythicPlayerController::ClientNotifyFastTravelRefused_Implementation(const FText &Reason) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Warning;
    Notice.Text = Reason;
    Notice.Accent = FLinearColor(0.85f, 0.70f, 0.30f);
    Notice.StackKey = FName(TEXT("FastTravelRefused"));
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::ClientNotifyStatusLearned_Implementation(const FText &StatusName, const FText &Description,
                                                                      FLinearColor Accent) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Status;
    Notice.Text = StatusName;
    Notice.Detail = Description;
    Notice.Accent = Accent;
    // Keyed so a status inflicted twice in the same breath cannot stack two banners; it can only ever teach once
    // anyway, but the key keeps that true if the rule is ever relaxed.
    Notice.StackKey = FName(*StatusName.ToString());
    RaiseHudNotice(Notice);
}

void AMythicPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (RetiringSeat.IsValid()) RetiringSeat->Destroy();
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->ClearAbilityInput();
    if (const auto* LocalPlayer=GetLocalPlayer()) if (auto* Router=LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>()) Router->OnActiveInputModeChanged().Remove(AbilityInputModeHandle);
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(AbilityApplicationHandle);
    AbilityInputModeHandle.Reset(); AbilityApplicationHandle.Reset();
    UnbindContextActionAttention();
    ResetInventoryActionSubmissionState();
    if (ULocalPlayer *LocalPlayer = GetLocalPlayer()) {
        if (UMythicInventoryInteractionCoordinator *Coordinator =
                LocalPlayer->GetSubsystem<
                    UMythicInventoryInteractionCoordinator>()) {
            Coordinator->DetachFromController(this);
        }
    }
    if (GetWorld()) {
        GetWorld()->GetTimerManager().ClearTimer(ZoneCheckTimerHandle);
        GetWorld()->GetTimerManager().ClearTimer(
            ContextActionOfferRefreshTimerHandle);
        GetWorld()->GetTimerManager().ClearTimer(
            CombatPresentationRefreshTimerHandle);
    }
    if (HasAuthority()) {
        EnterContextActionAuthorityBarrier();
        ClearAuthorityCombatPresentationFocus();
    }
    Super::EndPlay(EndPlayReason);
}

bool AMythicPlayerController::ServerExecuteBarterOffer_Validate(AMythicNPCCharacter *NPC, int32 OfferIndex) {
    return NPC != nullptr && OfferIndex >= 0;
}

void AMythicPlayerController::ServerExecuteBarterOffer_Implementation(AMythicNPCCharacter *NPC, int32 OfferIndex) {
    if (!HasAuthority() || !IsValid(NPC) || !NPC->IsMerchant() || !NPC->IsActorInTradeRange(GetPawn())) {
        return;
    }
    const TArray<FMythicMerchantOffer> &Offers = NPC->GetMerchantOffers();
    if (!Offers.IsValidIndex(OfferIndex)) {
        return;
    }
    const FMythicMerchantOffer &Offer = Offers[OfferIndex];
    UItemDefinition *CostDef = Offer.CostItem.LoadSynchronous();
    UItemDefinition *RewardDef = Offer.RewardItem.LoadSynchronous();
    if (!CostDef || !RewardDef || Offer.CostQty < 1 || Offer.RewardQty < 1) {
        return;
    }

    UMythicInventoryComponent *PlayerInv = GetInventoryComponent();
    if (!PlayerInv) {
        return;
    }
    if (PlayerInv->GetItemCount(CostDef) < Offer.CostQty) {
        return;
    }
    PlayerInv->ServerRemoveItemByDefinition(CostDef, Offer.CostQty);

    if (UMythicLootManagerSubsystem *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld())) {
        Loot->CreateAndGive(RewardDef, Offer.RewardQty, this, this, 0);
    }
}

bool AMythicPlayerController::ServerRerollItemAffixes_Validate(UMythicItemInstance *Item) {
    return Item != nullptr;
}

void AMythicPlayerController::ServerRerollItemAffixes_Implementation(UMythicItemInstance *Item) {
    if (!HasAuthority() || !IsValid(Item)) {
        return;
    }
    if (!GetInventoryView().Contains(Item->GetInventoryComponent())) {
        return;
    }
    const UAffixesFragment *Affixes = Item->GetFragment<UAffixesFragment>();
    if (!Affixes) {
        return;
    }

    {
        bool bNearForge = false;
        const APawn *MyPawn = GetPawn();
        UWorld *World = GetWorld();
        if (MyPawn && World) {
            const FVector MyLoc = MyPawn->GetActorLocation();
            for (TActorIterator<AMythicConversionStation> It(World); It && !bNearForge; ++It) {
                AMythicConversionStation *Station = *It;
                const UConversionStationComponent *Conv = Station ? Station->GetConversionComponent() : nullptr;
                if (!Conv || !Conv->GetStationTags().HasTag(ITEMIZATION_STATION_FORGE)) {
                    continue;
                }
                const float DistSq = FVector::DistSquared(MyLoc, Station->GetActorLocation());
                if (IsWithinStationRange(DistSq, Conv->GetServerUseRangeSq())) {
                    bNearForge = true;
                }
            }
        }
        if (!bNearForge) {
            ClientNotifyTradeResult(EMythicTradeResult::RequiresStation);
            return;
        }
    }

    int32 RerollCost = 0;
    if (const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>()) {
        const int32 RarityIndex = Item->GetItemDefinition() ? static_cast<int32>(Item->GetItemDefinition()->Rarity.GetValue()) : 0;
        RerollCost = MythicCurrency::ComputeRerollCost(Item->GetItemLevel(), RarityIndex, Settings->RerollBaseCost,
                                                       Settings->RerollCostPerLevelFraction, Settings->RerollCostPerRarityFraction);
    }

    if (!MythicCurrency::CanAfford(GetCarriedCurrency(), RerollCost)) {
        ClientNotifyTradeResult(EMythicTradeResult::InsufficientFunds);
        return;
    }

    // The affix component publishes snapshots only after its complete equipped-stat transaction succeeds. Charge
    // after that commit so invalid data, a stale closure, or a GAS reconciliation failure can never consume currency.
    if (!const_cast<UAffixesFragment *>(Affixes)->RerollUnlockedAffixes(Item->GetItemLevel())) {
        return;
    }

    const bool bCharged = TryChargeCurrency(RerollCost);
    ensureAlwaysMsgf(bCharged, TEXT("Reroll committed but the prevalidated currency debit of %d failed."), RerollCost);
}

bool AMythicPlayerController::IsWithinStationRange(float DistSq, float RangeSq) {
    return RangeSq > 0.0f && DistSq <= RangeSq;
}

bool AMythicPlayerController::ServerSetItemAffixLocked_Validate(UMythicItemInstance *Item, int32 AffixIndex, bool bLocked) {
    return Item != nullptr && AffixIndex >= 0;
}

void AMythicPlayerController::ServerSetItemAffixLocked_Implementation(UMythicItemInstance *Item, int32 AffixIndex, bool bLocked) {
    if (!HasAuthority() || !IsValid(Item)) {
        return;
    }
    if (!GetInventoryView().Contains(Item->GetInventoryComponent())) {
        return;
    }
    if (const UAffixesFragment *Affixes = Item->GetFragment<UAffixesFragment>()) {
        const_cast<UAffixesFragment *>(Affixes)->SetAffixLocked(AffixIndex, bLocked);
    }
}

void AMythicPlayerController::SetupInputComponent() {
    Super::SetupInputComponent();
    if (ControlsComponent) ControlsComponent->InitializeLocalInput();
    if (AbilityIntentComponent) AbilityIntentComponent->InitializeLocalInput(InputComponent);
}

void AMythicPlayerController::PostProcessInput(const float DeltaTime, const bool bGamePaused) {
    if (ControlsComponent) ControlsComponent->AdvanceInput(DeltaTime);
    if (AbilityIntentComponent) AbilityIntentComponent->AdvanceReticle(DeltaTime);
    if (UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) {
        MythicASC->SetAbilityInputSuppressed(IsGameplayAbilityInputBlocked());
        MythicASC->ProcessAbilityInput(DeltaTime, bGamePaused);
    }

    // Optional camera presentation runs after this frame's normal ability intent has been sampled.
    if (!bGamePaused) if (auto* Utility=FindComponentByClass<UMythicCombatUtilityComponent>()) Utility->AdvanceLockYawAssist(DeltaTime);
    Super::PostProcessInput(DeltaTime, bGamePaused);
}

bool AMythicPlayerController::IsGameplayAbilityInputBlocked() const {
    if (!bAbilityApplicationActive || (GetWorld() && GetWorld()->IsPaused())) return true;
    const auto* ASC=GetAbilitySystemComponent();
    if (!GetPawn() || !ASC || ASC->HasMatchingGameplayTag(GAS_STATE_DEAD) || ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED)) return true;
    if (ControlsComponent && (ControlsComponent->IsGameplayWheelOpen() || ControlsComponent->IsCameraAdjustmentOpen())) return true;
    const auto* LocalPlayer=GetLocalPlayer();
    const auto* Router=LocalPlayer ? LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>() : nullptr;
    return Router && !Router->CanProcessNormalGameInput();
}

void AMythicPlayerController::ReleaseHeldGameplayInput() {
    if (ControlsComponent && !ControlsComponent->IsGameplayWheelOpen() && !ControlsComponent->IsClosingForTraversalInput()) ControlsComponent->CancelHeldInput();
    if (auto* Navigation=FindComponentByClass<UMythicNavigationComponent>()) Navigation->CancelDestinationCommand();
    if (AbilityIntentComponent) AbilityIntentComponent->ResetHeldInput();
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->ClearAbilityInput();
}

void AMythicPlayerController::HandleAbilityInputModeChanged(ECommonInputMode Mode) {
    if (ControlsComponent && IsGameplayAbilityInputBlocked() && !ControlsComponent->IsGameplayWheelOpen() && !ControlsComponent->IsClosingForTraversalInput()) ControlsComponent->CancelHeldInput();
    if (IsGameplayAbilityInputBlocked()) if (auto* Navigation=FindComponentByClass<UMythicNavigationComponent>()) Navigation->CancelDestinationCommand();
    if (AbilityIntentComponent) AbilityIntentComponent->ResetHeldInput();
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->SetAbilityInputSuppressed(IsGameplayAbilityInputBlocked());
}

void AMythicPlayerController::HandleAbilityApplicationActivation(bool bActive) {
    bAbilityApplicationActive=bActive;
    if (!bActive && ControlsComponent) { ControlsComponent->CancelHeldInput(); ControlsComponent->CloseWheel(false); }
    if (!bActive) if (auto* Navigation=FindComponentByClass<UMythicNavigationComponent>()) Navigation->CancelDestinationCommand();
    if (AbilityIntentComponent) AbilityIntentComponent->ResetHeldInput();
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->SetAbilityInputSuppressed(IsGameplayAbilityInputBlocked());
}
