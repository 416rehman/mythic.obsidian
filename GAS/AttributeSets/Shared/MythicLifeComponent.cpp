#include "MythicLifeComponent.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Player/MythicCharacter.h"
#include "GameFramework/WorldSettings.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"

#include "Mythic.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicHealthBands.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameModes/MythicGameMode.h"
#include "Engine/World.h"
#include "MythicAttributeSet_Defense.h"
#include "MythicAttributeSet_Utility.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/MythicPlayerController.h"
#include "Objectives/ObjectiveTracker.h"
#include "MythicAttributeSet_Life.h"
#include "Settings/MythicDeveloperSettings.h"
#include "AbilitySystemGlobals.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/Inventory/MythicEncumbrance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Net/UnrealNetwork.h"
#include "World/Death/MythicCorpse.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/Clock/MythicClockSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Combat/MythicCombatAttribution.h"
#endif

namespace {
float ReadActorHealth(const AActor &Actor, const float Fallback) {
    if (const UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(&Actor)) {
        return Life->GetHealth();
    }
    if (const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor)) {
        if (const UMythicAttributeSet_Life *LifeSet = ASC->GetSet<UMythicAttributeSet_Life>()) {
            return LifeSet->GetHealth();
        }
    }
    return Fallback;
}
}

UMythicLifeComponent::UMythicLifeComponent(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.bCanEverTick = false;

    SetIsReplicatedByDefault(true);

    AbilitySystemComponent = nullptr;
    LifeSet = nullptr;

    CorpseClass = AMythicCorpse::StaticClass();
}

void UMythicLifeComponent::OnUnregister() {
    UninitializeFromAbilitySystem();

    Super::OnUnregister();
}

void UMythicLifeComponent::InitializeWithAbilitySystem(UAbilitySystemComponent *InASC) {
    AActor *Owner = GetOwner();
    check(Owner);

    TInlineComponentArray<UMythicLifeComponent *> OwnerLifeComponents;
    Owner->GetComponents(OwnerLifeComponents);
    if (OwnerLifeComponents.Num() > 1) {
        UMythicLifeComponent *CanonicalComponent = nullptr;
        for (UMythicLifeComponent *Candidate : OwnerLifeComponents) {
            if (Candidate
                && Candidate->CreationMethod
                       == EComponentCreationMethod::Native) {
                CanonicalComponent = Candidate;
                break;
            }
        }
        if (!CanonicalComponent) {
            for (UMythicLifeComponent *Candidate : OwnerLifeComponents) {
                if (Candidate && Candidate->IsInitialized()) {
                    CanonicalComponent = Candidate;
                    break;
                }
            }
        }
        if (!CanonicalComponent) {
            CanonicalComponent = OwnerLifeComponents[0];
        }
        if (CanonicalComponent != this) {
            UE_LOG(
                Myth, Error,
                TEXT("MythicHealthComponent: rejected duplicate life component [%s] on owner [%s]; canonical component is [%s]."),
                *GetNameSafe(this), *GetNameSafe(Owner),
                *GetNameSafe(CanonicalComponent));
            return;
        }
    }

    if (AbilitySystemComponent) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: Health component for owner [%s] has already been initialized with an ability system."),
               *GetNameSafe(Owner));
        return;
    }

    if (!InASC) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: Cannot initialize health component for owner [%s] with NULL ability system."), *GetNameSafe(Owner));
        return;
    }

    const UMythicAttributeSet_Life *ResolvedLifeSet = InASC->GetSet<UMythicAttributeSet_Life>();
    if (!ResolvedLifeSet) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: Cannot initialize health component for owner [%s] with NULL health set on the ability system."),
               *GetNameSafe(Owner));
        return;
    }

    AbilitySystemComponent = InASC;
    LifeSet = ResolvedLifeSet;

    LifeSet->OnHealthChanged.AddUObject(this, &ThisClass::HandleHealthChanged);
    LifeSet->OnMaxHealthChanged.AddUObject(this, &ThisClass::HandleMaxHealthChanged);

    ResetKillContextCapture();

    if (OnDeathGameplayEventTag.IsValid()) {
        AbilitySystemComponent->GenericGameplayEventCallbacks.FindOrAdd(OnDeathGameplayEventTag).AddUObject(this, &ThisClass::HandleDeathEvent);
    }

    if (OnDeliveredHitGameplayEventTag.IsValid()) {
        AbilitySystemComponent->GenericGameplayEventCallbacks.FindOrAdd(OnDeliveredHitGameplayEventTag).AddUObject(this, &ThisClass::HandleDamageDelivered);
    }

    if (OnKillGameplayEventTag.IsValid()) {
        AbilitySystemComponent->GenericGameplayEventCallbacks.FindOrAdd(OnKillGameplayEventTag).AddUObject(this, &ThisClass::HandleKill);
    }

    if (const UCharacterMovementComponent *Move = Owner->FindComponentByClass<UCharacterMovementComponent>()) {
        BaseWalkSpeed = Move->MaxWalkSpeed;
    }
    const FGameplayTag SprintTag = GAS_STATE_SPRINTING;
    const FGameplayTag MovementAffectingTags[] = {GAS_DEBUFF_STUNNED, GAS_DEBUFF_FROZEN, GAS_DEBUFF_SLOWED, GAS_BUFF_HASTE, SprintTag};
    for (const FGameplayTag &MoveTag : MovementAffectingTags) {
        if (MoveTag.IsValid()) {
            AbilitySystemComponent->RegisterGameplayTagEvent(MoveTag, EGameplayTagEventType::NewOrRemoved).AddUObject(
                this, &ThisClass::HandleCrowdControlTagChanged);
        }
    }

    AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(
        UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute()).AddUObject(
        this, &ThisClass::HandleMovementAttributeChanged);

    BindEncumbranceInventoryDelegates();

    StartMovementSampling();

    auto HealthAttr = UMythicAttributeSet_Life::GetHealthAttribute();
    auto MaxHealthAttr = UMythicAttributeSet_Life::GetMaxHealthAttribute();

    if (Owner->HasAuthority()) {
        const_cast<UMythicAttributeSet_Life *>(LifeSet.Get())->ResetForRespawn();
        if (const UMythicAttributeSet_Utility *Util = AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>()) {
            AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute(), Util->GetMaxStamina());
        }
        LifeState.bRevivable = LifeState.bRevivable || IsOwnerRevivablePlayer();
        if (!BoundEntityId.IsValid()) {
            BoundEntityId = MythicCurrency::ResolveEntityId(Owner);
        }
        if (!BoundMassEntity.IsSet()) {
            BoundMassEntity = FMythicLifeRules::ResolveMassEntity(GetWorld(), Owner);
        }
        SyncLifeState();
    }

    AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(HealthAttr).AddUObject(this, &ThisClass::TriggerHealthChange);
    AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(MaxHealthAttr).AddUObject(this, &ThisClass::TriggerMaxHealthChange);

    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StartVitalRates(*this);
    const float Health = LifeSet->GetHealth();
    auto MaxHealth = AbilitySystemComponent->GetNumericAttribute(MaxHealthAttr);

    const FGameplayEffectContextHandle EmptyContextHandle = FGameplayEffectContextHandle();
    OnHealthChanged.Broadcast(Health, 0, HealthAttr, EmptyContextHandle);
    OnMaxHealthChanged.Broadcast(MaxHealth, 0, MaxHealthAttr, EmptyContextHandle);

    RefreshHealthBands();

    ReevaluateCrowdControl();
}

void UMythicLifeComponent::UninitializeFromAbilitySystem() {
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StopVitalRates(*this);
    ClearGameplayTags();

    UnbindEncumbranceInventoryDelegates();

    UMythicClockSubsystem::CancelHandle(GetWorld(), CombatTagDeadlineHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), MovementSampleDeadlineHandle);
    ResetMovementSampling();

    CancelReviveChannel();

    if (UWorld *World = GetWorld()) {
        const FMythicEntityId EntityId = GetEntityId();
        if (EntityId.IsValid()) {
            if (UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>()) {
                Actions->GetCombatLifeStates().UnbindComponent(EntityId, this);
            }
        }
    }

    if (AbilitySystemComponent && OnDeathGameplayEventTag.IsValid()) {
        if (FGameplayEventMulticastDelegate *Del = AbilitySystemComponent->GenericGameplayEventCallbacks.Find(OnDeathGameplayEventTag)) {
            Del->RemoveAll(this);
        }
    }

    if (AbilitySystemComponent && OnDeliveredHitGameplayEventTag.IsValid()) {
        if (FGameplayEventMulticastDelegate *Del = AbilitySystemComponent->GenericGameplayEventCallbacks.Find(OnDeliveredHitGameplayEventTag)) {
            Del->RemoveAll(this);
        }
    }

    if (AbilitySystemComponent && OnKillGameplayEventTag.IsValid()) {
        if (FGameplayEventMulticastDelegate *Del = AbilitySystemComponent->GenericGameplayEventCallbacks.Find(OnKillGameplayEventTag)) {
            Del->RemoveAll(this);
        }
    }

    if (AbilitySystemComponent) {
        const FGameplayTag SprintTag = GAS_STATE_SPRINTING;
        const FGameplayTag MovementAffectingTags[] = {GAS_DEBUFF_STUNNED, GAS_DEBUFF_FROZEN, GAS_DEBUFF_SLOWED, GAS_BUFF_HASTE, SprintTag};
        for (const FGameplayTag &MoveTag : MovementAffectingTags) {
            if (MoveTag.IsValid()) {
                AbilitySystemComponent->RegisterGameplayTagEvent(MoveTag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
            }
        }
    }

    if (LifeSet) {
        LifeSet->OnHealthChanged.RemoveAll(this);
        LifeSet->OnMaxHealthChanged.RemoveAll(this);
    }

    if (AbilitySystemComponent) {
        AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetHealthAttribute()).RemoveAll(this);
        AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UMythicAttributeSet_Life::GetMaxHealthAttribute()).RemoveAll(this);
    }

    LifeSet = nullptr;
    AbilitySystemComponent = nullptr;
}

void UMythicLifeComponent::HandleDeathEvent(const FGameplayEventData *Payload) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    if (AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
        return;
    }
    // Second gate for a listener that claimed the death on GAS.Event.Death rather than PreDeath.
    if (LifeSet && const_cast<UMythicAttributeSet_Life *>(LifeSet.Get())->ConsumeDeathHandled()) {
        return;
    }
    AActor *Killer = Payload ? const_cast<AActor *>(Payload->Instigator.Get()) : nullptr;

    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const auto *Origin = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(LethalOrigin);
    const bool bDownEnabled = Settings && Settings->bCoopDownStateEnabled && (!Origin || Origin->bAllowDown);
    const bool bRevivableTarget = LifeState.bRevivable || IsOwnerRevivablePlayer();
    const EMythicLethalOutcome Outcome =
        UMythicAttributeSet_Life::ResolveLethalOutcome(true, bDownEnabled, IsDowned(), bRevivableTarget);
    if (Outcome == EMythicLethalOutcome::EnterDownState) {
        EnterDownedState(Killer);
        return;
    }
    StartDeath(Killer);
}

bool UMythicLifeComponent::IsOwnerRevivablePlayer() const {
    const APawn *OwnerPawn = Cast<APawn>(GetOwner());
    return OwnerPawn && OwnerPawn->IsPlayerControlled();
}

void UMythicLifeComponent::BindEntityIdentity(const FMythicEntityId &InEntityId, FMassEntityHandle InMassEntity, bool bInRevivable) {
    BoundEntityId = InEntityId;
    if (InMassEntity.IsSet()) {
        BoundMassEntity = InMassEntity;
    }
    LifeState.bRevivable = bInRevivable || IsOwnerRevivablePlayer();
    SyncLifeState();
}

void UMythicLifeComponent::SetRevivable(bool bInRevivable) {
    LifeState.bRevivable = bInRevivable || IsOwnerRevivablePlayer();
    SyncLifeState();
}

void UMythicLifeComponent::EnableMovementSampling() {
    bMovementSamplingEnabled = true;
    if (IsInitialized() && MovementSampleDeadlineHandle == 0) {
        StartMovementSampling();
    }
}

void UMythicLifeComponent::NotifyMovementModeChanged(const bool bFalling, const float WorldZ) {
    LatchFallState(bFalling, WorldZ);
}

FMythicEntityId UMythicLifeComponent::GetEntityId() const {
    if (BoundEntityId.IsValid()) {
        return BoundEntityId;
    }
    return MythicCurrency::ResolveEntityId(GetOwner());
}

FMassEntityHandle UMythicLifeComponent::GetMassEntity() const {
    return FMythicLifeRules::ResolveMassEntity(GetWorld(), GetOwner(), BoundMassEntity);
}

void UMythicLifeComponent::RestoreLifeState(const FMythicEntityLifeState &InState, const double WorldTime) {
    LifeState = InState;
    if (IsOwnerRevivablePlayer()) {
        LifeState.bRevivable = true;
    }
    UMythicClockSubsystem::CancelHandle(GetWorld(), CombatTagDeadlineHandle);
    if (AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, LifeState.IsDowned());
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DEAD, LifeState.IsDead());
        if (LifeState.InCombatUntil > WorldTime) {
            SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_INCOMBAT, true);
            if (UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
                CombatTagDeadlineHandle = Clock->ScheduleAt(
                    LifeState.InCombatUntil,
                    FSimpleDelegate::CreateUObject(this, &ThisClass::ClearInCombat));
            }
        }
    }
    SyncLifeState();
}

void UMythicLifeComponent::SyncLifeState() {
    UWorld *World = GetWorld();
    AActor *Owner = GetOwner();
    if (!World || !Owner || !Owner->HasAuthority()) {
        return;
    }
    const FMythicEntityId EntityId = GetEntityId();
    if (!EntityId.IsValid()) {
        return;
    }
    if (UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>()) {
        Actions->GetCombatLifeStates().Upsert(EntityId, LifeState, GetMassEntity(), this, AbilitySystemComponent.Get(), Owner);
        Actions->GetCombatLifeStates().SyncToMassFragment(*World, EntityId);
    }
}

AActor *UMythicLifeComponent::ResolveDownedKiller() const {
    if (LifeState.DownedBy.IsValid()) {
        if (const UWorld *World = GetWorld()) {
            if (AActor *Resolved = MythicCombat::FIncidents::ResolveSource(*World, LifeState.DownedBy)) {
                return Resolved;
            }
        }
    }
    return DownedKillerActor.Get();
}

bool UMythicLifeComponent::CanReviveTarget(const bool bTargetDowned, const bool bReviverDowned) {
    return FMythicLifeRules::CanReviveTarget(bTargetDowned, bReviverDowned);
}

void UMythicLifeComponent::EnterDownedState(AActor *Killer) {
    if (!AbilitySystemComponent) {
        return;
    }
    AActor *Owner = GetOwner();
    LifeState.Phase = EMythicLifePhase::Downed;
    LifeState.DownedBy = MythicCurrency::ResolveEntityId(Killer);
    DownedKillerActor = Killer;
    CancelReviveChannel();

    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, true);
    AbilitySystemComponent->CancelAllAbilities();

    if (UCharacterMovementComponent *Move = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr) {
        Move->StopMovementImmediately();
        Move->DisableMovement();
    }

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    MythicCombatQA::RecordLife(AbilitySystemComponent.Get(), TEXT("downed"), Killer);
#endif
    UE_LOG(Myth, Log, TEXT("LifeComponent: %s is DOWNED (co-op)."), *GetNameSafe(Owner));
    OnDownedNative.Broadcast(Owner);
    OnDowned.Broadcast(Owner);

    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const float BleedOut = Settings ? Settings->DownedBleedOutSeconds : 30.0f;
    if (UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
        Clock && BleedOut > 0.0f) {
        LifeState.BleedOutAt = Clock->GetWorldTime() + static_cast<double>(BleedOut);
        BleedOutDeadlineHandle = Clock->ScheduleAt(
            LifeState.BleedOutAt,
            FSimpleDelegate::CreateUObject(this, &ThisClass::HandleBleedOutDeadline));
    } else {
        LifeState.BleedOutAt = 0.0;
    }
    SyncLifeState();
}

void UMythicLifeComponent::HandleBleedOutDeadline() {
    BleedOutDeadlineHandle = 0;
    if (!IsDowned()) {
        return;
    }
    AActor *Killer = ResolveDownedKiller();
    // Bleeding out is the third way to die, so it gets the same last word as a lethal hit.
    if (AbilitySystemComponent && LifeSet) {
        FGameplayEventData PrePayload;
        PrePayload.EventTag = GAS_EVENT_DEATH_PRE;
        PrePayload.Instigator = Killer;
        PrePayload.Target = GetOwner();
        AbilitySystemComponent->HandleGameplayEvent(GAS_EVENT_DEATH_PRE, &PrePayload);
        if (const_cast<UMythicAttributeSet_Life *>(LifeSet.Get())->ConsumeDeathHandled()) {
            LeaveDownedState();
            CancelReviveChannel();
            OnRevivedNative.Broadcast(GetOwner());
            OnRevived.Broadcast(GetOwner());
            return;
        }
    }
    FinishDownedDeath();
}

void UMythicLifeComponent::FinishDownedDeath() {
    if (!IsDowned()) return;
    AActor *Killer = ResolveDownedKiller();
    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    LifeState.BleedOutAt = 0.0;
    if (AbilitySystemComponent) SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, false);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    MythicCombatQA::RecordLife(AbilitySystemComponent.Get(), TEXT("bleedout"), Killer);
#endif
    StartDeath(Killer);
    if (!IsDead()) {
        LifeState.Phase = EMythicLifePhase::Dead;
        SyncLifeState();
    }
}

void UMythicLifeComponent::LeaveDownedState() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    LifeState.Phase = EMythicLifePhase::Alive;
    LifeState.DownedBy.Reset();
    LifeState.BleedOutAt = 0.0;
    DownedKillerActor = nullptr;
    if (AbilitySystemComponent) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, false);
    }

    if (UCharacterMovementComponent *Move = GetOwner() ? GetOwner()->FindComponentByClass<UCharacterMovementComponent>() : nullptr) {
        Move->SetMovementMode(MOVE_Walking);
    }
    SyncLifeState();
}

void UMythicLifeComponent::ServerSetHealthFraction(float Fraction) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || !LifeSet
        || !FMath::IsFinite(Fraction)) {
        return;
    }
    const float NewHealth = LifeSet->GetMaxHealth() * FMath::Clamp(Fraction, 0.0f, 1.0f);
    AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), NewHealth);
    const_cast<UMythicAttributeSet_Life *>(LifeSet.Get())->RefreshOutOfHealthLatch();
}

void UMythicLifeComponent::ServerReviveFromDowned() {
    if (!AbilitySystemComponent || !IsDowned()) {
        return;
    }
    AActor *Reviver = ActiveReviver.Get();
    const bool bPayReviver = LifeState.bPayReviverOnNextRevive;
    LifeState.bPayReviverOnNextRevive = false;
    LeaveDownedState();

    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const float Fraction = Settings ? Settings->ReviveHealthFraction : 0.5f;
    if (LifeSet) {
        const float NewHealth = FMath::Max(1.0f, LifeSet->GetMaxHealth() * Fraction);
        AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), NewHealth);
        // Without this the latch set on going down survives the revive and every later hit is zeroed.
        const_cast<UMythicAttributeSet_Life *>(LifeSet.Get())->RefreshOutOfHealthLatch();
    }

    CancelReviveChannel();
    UE_LOG(Myth, Log, TEXT("LifeComponent: %s REVIVED from downed."), *GetNameSafe(GetOwner()));

    const APawn *ReviverPawn = Cast<APawn>(Reviver);
    AMythicPlayerController *ReviverPC = (bPayReviver && ReviverPawn && Reviver != GetOwner())
        ? Cast<AMythicPlayerController>(ReviverPawn->GetController())
        : nullptr;
    const float ReviveReward = ComputeReviveReward(ReviverPC != nullptr, ReviveXPReward);
    if (ReviveReward > 0.0f && ReviverPC) {
        if (UProficiencyComponent *ProfComp = const_cast<UProficiencyComponent *>(ReviverPC->GetProficiencyComponent())) {
            if (ReviveRewardProficiency) {
                ProfComp->GrantProficiencyXP(ReviveRewardProficiency, ReviveReward);
            }
            else {
                ProfComp->GrantCombatXP(ReviveReward);
            }
        }
    }

    if (bPayReviver && Reviver && Reviver != GetOwner()) {
        const FMythicMoralAction MercyVector = FMythicMoralSignature::MakeMercyActionMoralVector();

        if (UMythicActionEventSubsystem *ActionSub = GetWorld() ? GetWorld()->GetSubsystem<UMythicActionEventSubsystem>() : nullptr) {
            FMythicActionEvent MercyAction;
            MercyAction.Perpetrator = Reviver;
            MercyAction.Victim = GetOwner();
            if (const UMythicCognitiveBrainComponent *ReviverBrain = Reviver->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
                MercyAction.PerpFactionOverride = ReviverBrain->GetFaction();
            }
            MercyAction.ActionTag = TAG_LIVINGWORLD_ACTION_MERCY_TEND;
            MercyAction.CategoryFlags = EMythicEventCategory::Social;
            ActionSub->SubmitAction(MercyAction);
        }

        FString ReviverKey;
        if (const AMythicPlayerState *ReviverPS = ReviverPawn ? ReviverPawn->GetPlayerState<AMythicPlayerState>() : Cast<AMythicPlayerState>(Reviver)) {
            ReviverKey = ReviverPS->GetCanonicalPlayerKey();
        }
        if (!ReviverKey.IsEmpty()) {
            if (UMythicPartySubsystem *PartySub = GetWorld() ? GetWorld()->GetSubsystem<UMythicPartySubsystem>() : nullptr) {
                PartySub->OnPlayerAction(ReviverKey, TAG_LIVINGWORLD_ACTION_MERCY_TEND, MercyVector);
            }
        }
    }

    OnRevivedNative.Broadcast(GetOwner());
    OnRevived.Broadcast(GetOwner());
}

float UMythicLifeComponent::ComputeReviveReward(bool bReviverIsEligiblePlayer, float ConfiguredReward) {
    return FMythicLifeRules::ComputeReviveReward(bReviverIsEligiblePlayer, ConfiguredReward);
}

float UMythicLifeComponent::ComputeReviveProgressAfterTick(float CurrentSeconds, float DeltaSeconds, float ChannelSeconds) {
    return FMythicLifeRules::ComputeReviveProgressAfterTick(CurrentSeconds, DeltaSeconds, ChannelSeconds);
}

bool UMythicLifeComponent::IsReviveComplete(float ProgressSeconds, float ChannelSeconds) {
    return FMythicLifeRules::IsReviveComplete(ProgressSeconds, ChannelSeconds);
}

bool UMythicLifeComponent::ShouldContinueReviveChannel(bool bTargetDowned, bool bReviverValid, bool bReviverDowned, bool bReviverInRange) {
    return FMythicLifeRules::ShouldContinueReviveChannel(bTargetDowned, bReviverValid, bReviverDowned, bReviverInRange);
}

bool UMythicLifeComponent::ShouldInterruptReviveOnDamage(float ReviverHealthNow, float ReviverHealthAtLastTick) {
    return FMythicLifeRules::ShouldInterruptReviveOnDamage(ReviverHealthNow, ReviverHealthAtLastTick);
}

bool UMythicLifeComponent::IsDead() const {
    return LifeState.IsDead() || (AbilitySystemComponent && AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD));
}

float UMythicLifeComponent::GetReviveProgress01() const {
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const float ChannelSeconds = Settings ? Settings->ReviveChannelSeconds : 0.0f;
    if (ChannelSeconds <= 0.0f) {
        return 0.0f;
    }
    return FMath::Clamp(ReviveProgressSeconds / ChannelSeconds, 0.0f, 1.0f);
}

void UMythicLifeComponent::ServerBeginReviveChannel(AActor *Reviver) {
    if (!AbilitySystemComponent || !IsDowned() || !Reviver || Reviver == GetOwner() || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const float ChannelSeconds = Settings ? Settings->ReviveChannelSeconds : 0.0f;
    if (ChannelSeconds <= 0.0f) {
        ActiveReviver = Reviver;
        LifeState.ReviverId = MythicCurrency::ResolveEntityId(Reviver);
        LifeState.bPayReviverOnNextRevive = true;
        ServerReviveFromDowned();
        return;
    }
    UWorld *W = GetWorld();
    UMythicClockSubsystem *Clock = W ? W->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!W || !Clock || ReviveChannelCadenceHandle != 0) {
        return;
    }
    ActiveReviver = Reviver;
    LifeState.ReviverId = MythicCurrency::ResolveEntityId(Reviver);
    LifeState.ReviveLastSampleAt = Clock->GetWorldTime();
    LifeState.ReviveProgressSeconds = 0.0f;
    ReviveProgressSeconds = 0.0f;
    LifeState.ReviverHealthAtLastTick = ReadActorHealth(*Reviver, 0.0f);
    const FName CadenceId = GetDefault<UMythicClockSettings>()->ReviveChannelCadenceId;
    ReviveChannelCadenceHandle = Clock->RegisterCadence(
        CadenceId, TOptional<uint32>(), FSimpleDelegate::CreateUObject(this, &ThisClass::ReviveChannelTick));
    SyncLifeState();
}

void UMythicLifeComponent::ReviveChannelTick() {
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    const float ChannelSeconds = Settings ? Settings->ReviveChannelSeconds : 0.0f;
    const float RangeSq = FMath::Square(Settings ? FMath::Max(1.0f, Settings->ReviveChannelRange) : 250.0f);
    UWorld *W = GetWorld();
    const UMythicClockSubsystem *Clock = W ? W->GetSubsystem<UMythicClockSubsystem>() : nullptr;

    const AActor *Reviver = ActiveReviver.Get();
    const bool bReviverValid = IsValid(Reviver);
    bool bReviverIncapacitated = false;
    bool bReviverInRange = false;
    float ReviverHealthNow = LifeState.ReviverHealthAtLastTick;
    if (bReviverValid) {
        if (const UMythicLifeComponent *ReviverLife = FindHealthComponent(Reviver)) {
            bReviverIncapacitated = ReviverLife->IsDowned() || ReviverLife->IsDead();
        } else if (const UMythicActionEventSubsystem *Actions = W ? W->GetSubsystem<UMythicActionEventSubsystem>() : nullptr) {
            if (const FMythicEntityLifeState *ReviverState = Actions->GetCombatLifeStates().FindState(LifeState.ReviverId)) {
                bReviverIncapacitated = ReviverState->IsDowned() || ReviverState->IsDead();
            }
        }
        ReviverHealthNow = ReadActorHealth(*Reviver, ReviverHealthNow);
        FVector TargetLocation = FVector::ZeroVector;
        FVector ReviverLocation = FVector::ZeroVector;
        const FMassEntityHandle ReviverMass = FMythicLifeRules::ResolveMassEntity(W, Reviver);
        if (FMythicLifeRules::ResolveEntityLocation(W, GetMassEntity(), GetOwner(), TargetLocation)
            && FMythicLifeRules::ResolveEntityLocation(W, ReviverMass, Reviver, ReviverLocation)) {
            bReviverInRange = FVector::DistSquared(TargetLocation, ReviverLocation) <= RangeSq;
        }
    }

    const bool bDamageInterrupt = Settings && Settings->bReviveInterruptOnReviverDamage
        && ShouldInterruptReviveOnDamage(ReviverHealthNow, LifeState.ReviverHealthAtLastTick);

    if (bDamageInterrupt || !ShouldContinueReviveChannel(IsDowned(), bReviverValid, bReviverIncapacitated, bReviverInRange)) {
        CancelReviveChannel();
        return;
    }

    const double Now = Clock ? Clock->GetWorldTime() : LifeState.ReviveLastSampleAt;
    const float DeltaSeconds = static_cast<float>(FMath::Max(0.0, Now - LifeState.ReviveLastSampleAt));
    LifeState.ReviveLastSampleAt = Now;
    LifeState.ReviverHealthAtLastTick = ReviverHealthNow;
    LifeState.ReviveProgressSeconds = ComputeReviveProgressAfterTick(LifeState.ReviveProgressSeconds, DeltaSeconds, ChannelSeconds);
    ReviveProgressSeconds = LifeState.ReviveProgressSeconds;
    SyncLifeState();
    if (IsReviveComplete(LifeState.ReviveProgressSeconds, ChannelSeconds)) {
        LifeState.bPayReviverOnNextRevive = true;
        ServerReviveFromDowned();
    }
}

void UMythicLifeComponent::CancelReviveChannel() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), ReviveChannelCadenceHandle);
    ActiveReviver = nullptr;
    LifeState.ReviverId.Reset();
    LifeState.ReviveLastSampleAt = 0.0;
    LifeState.ReviveProgressSeconds = 0.0f;
    LifeState.ReviverHealthAtLastTick = 0.0f;
    ReviveProgressSeconds = 0.0f;
    SyncLifeState();
}

void UMythicLifeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMythicLifeComponent, ReviveProgressSeconds);
}

bool UMythicLifeComponent::IsEligibleForSharedKillCredit(bool bIsKiller, float DistSqToVictim, float RangeSq) {
    return FMythicLifeRules::IsEligibleForSharedKillCredit(bIsKiller, DistSqToVictim, RangeSq);
}

void UMythicLifeComponent::SetReplicatedStateTag(UAbilitySystemComponent *ASC, const FGameplayTag &Tag, bool bActive) {
    if (ASC && Tag.IsValid()) {
        ASC->SetLooseGameplayTagCount(Tag, bActive ? 1 : 0, EGameplayTagReplicationState::TagOnly);
    }
}

bool UMythicLifeComponent::IsKillCreditedToOther(const AActor *Victim, const AActor *Killer, const APawn *KillerPawn) {
    if (!Victim || !Killer) {
        return false;
    }
    // A player instigates from their PlayerState, so comparing the instigator alone lets a suicide pay out
    // kill rewards. The pawn behind the instigator is what has to differ from the victim.
    return Killer != Victim && KillerPawn != Victim;
}

void UMythicLifeComponent::StartDeath(AActor *Killer) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || IsDead()) return;
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    MythicCombatQA::RecordLife(AbilitySystemComponent.Get(), TEXT("terminal"), Killer);
#endif
    FMythicDeathRecord::Resolve(*this, Killer);
}

void UMythicLifeComponent::CommitDeathState(AActor *Owner) {
    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), MovementSampleDeadlineHandle);
    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DYING, true);
    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DEAD, true);
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StopVitalRates(*this);
    AbilitySystemComponent->CancelAllAbilities();

    LifeState.Phase = EMythicLifePhase::Dead;
    LifeState.DownedBy.Reset();
    LifeState.BleedOutAt = 0.0;
    LifeState.InCombatUntil = 0.0;
    DownedKillerActor = nullptr;
    CancelReviveChannel();
    ClearInCombat();

    if (Owner) {
        if (UCharacterMovementComponent *Move = Owner->FindComponentByClass<UCharacterMovementComponent>()) {
            Move->StopMovementImmediately();
            Move->DisableMovement();
        }
        if (UCapsuleComponent *Capsule = Owner->FindComponentByClass<UCapsuleComponent>()) {
            Capsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
    }
}

void UMythicLifeComponent::FinishDeath(AActor *Owner, AActor *Killer, UAbilitySystemComponent *ASC) {
    if (const APawn *Pawn = Cast<APawn>(Owner)) {
        if (AController *Controller = Pawn->GetController()) {
            if (Controller->IsPlayerController()) {
                const UMythicDeveloperSettings *DSettings = GetDefault<UMythicDeveloperSettings>();
                const float PenaltyFrac = DSettings ? DSettings->DeathProficiencyPenaltyFraction : 0.0f;
                if (PenaltyFrac > 0.0f) {
                    if (AMythicPlayerController *MythicPC = Cast<AMythicPlayerController>(Controller)) {
                        if (UProficiencyComponent *ProfComp = const_cast<UProficiencyComponent*>(MythicPC->GetProficiencyComponent())) {
                            ProfComp->ApplyDeathPenalty(PenaltyFrac);
                        }
                    }
                }
                SpawnDeathStakeGravestone(Controller, Owner);
                if (AMythicGameMode *GM = GetWorld() ? GetWorld()->GetAuthGameMode<AMythicGameMode>() : nullptr) {
                    GM->RequestRespawn(Controller);
                }
            }
        }
    }

    if (IsValid(ASC)) {
        FGameplayEventData PostPayload;
        PostPayload.EventTag = GAS_EVENT_DEATH_POST;
        PostPayload.Instigator = Killer;
        PostPayload.Target = Owner;
        ASC->HandleGameplayEvent(GAS_EVENT_DEATH_POST, &PostPayload);
    }
}

void UMythicLifeComponent::SpawnDeathStakeGravestone(AController *PlayerController, AActor *DeadActor) {
    if (!PlayerController || !PlayerController->HasAuthority() || !DeadActor) return;
    auto *Player = PlayerController->GetPlayerState<AMythicPlayerState>();
    auto *Escrow = Player ? Player->GetHarvestRewardEscrow() : nullptr;
    if (Escrow) Escrow->ReserveDeathStake(DeadActor->GetActorTransform());
}

void UMythicLifeComponent::RestoreAfterDeath() {
    LifeState.Phase = EMythicLifePhase::Alive;
    LifeState.DownedBy.Reset();
    LifeState.BleedOutAt = 0.0;
    DownedKillerActor = nullptr;
    if (AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DYING, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DEAD, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, false);
    }
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StartVitalRates(*this);
    if (AActor *Owner = GetOwner()) {
        if (UCharacterMovementComponent *Move = Owner->FindComponentByClass<UCharacterMovementComponent>()) {
            Move->SetMovementMode(MOVE_Walking);
        }
        if (UCapsuleComponent *Capsule = Owner->FindComponentByClass<UCapsuleComponent>()) {
            Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        }
    }

    ReevaluateCrowdControl();

    ResetKillContextCapture();
    SyncLifeState();
}

AActor *UMythicLifeComponent::ResolveFallSource() const {
    auto *Victim = GetOwner();
    if (!LastStrike.Incident.IsValid() || !Victim || !Victim->GetWorld()) return nullptr;
    auto *Actions = Victim->GetWorld()->GetSubsystem<UMythicActionEventSubsystem>();
    return Actions ? Actions->GetCombatIncidents().FallSource(*Victim, LastStrike) : nullptr;
}

void UMythicLifeComponent::RememberGround(const FVector &Location) {
    const auto *World = GetWorld();
    const auto *Settings = World ? World->GetWorldSettings() : nullptr;
    if (Settings && !Location.ContainsNaN() && Location.Z > Settings->KillZ) LastGround = Location;
}

void UMythicLifeComponent::HandleWorldBoundary(AActor &Body) {
    if (bResolvingBoundary || !Body.HasAuthority() || GetOwner() != &Body || !IsInitialized() || IsDead()) return;
    TGuardValue<bool> Guard(bResolvingBoundary, true);
    const auto Subject = MythicCombat::FIncidents::Identify(Body);
    if (auto *Movement = Body.FindComponentByClass<UCharacterMovementComponent>()) Movement->StopMovementImmediately();
    // Death, inventory, the stake and the rise query all take the owner's transform during settlement.
    if (LastGround.IsSet()) Body.SetActorLocation(LastGround.GetValue(), false, nullptr, ETeleportType::TeleportPhysics);
    if (!IsValid(&Body) || !IsInitialized() || IsDead() || Subject != MythicCombat::FIncidents::Identify(Body)) return;
    if (IsDowned()) {
        // The original hit already spent all health. End the same bleed-out instead of paying twice.
        ResetLethalCause();
        LethalOrigin = GAS_HIT_ENVIRONMENT_KILLZ;
        LethalCauseTags.AddTag(LethalOrigin);
        FinishDownedDeath();
        return;
    }
    UMythicDamageApplication::ApplyWorldBoundary(Body, GetHealth());
}

void UMythicLifeComponent::ResetKillContextCapture() {
    LastGround.Reset();
    FVector Ground = FVector::ZeroVector;
    if (const auto *Body = GetOwner(); Body && Body->HasAuthority()
        && FMythicLifeRules::ResolveEntityLocation(GetWorld(), GetMassEntity(), Body, Ground)) {
        RememberGround(Ground);
    }
    LastStrike = {};
    StrikesTaken = 0;
    ResetLethalCause();
}

void UMythicLifeComponent::ResetLethalCause() {
    LethalStatus = {};
    LethalOrigin = {};
    LethalCauseTags.Reset();
    bLethalCritical = false;
    LethalOverkillFraction = 0.0f;
    LethalBodyImpact = {};
}

namespace {
constexpr float LethalHitContactToleranceCm = 25.f;
}

void UMythicLifeComponent::CaptureLethalKillContext(const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude, float OldValue,
    bool bCanTransferImpact) {
    ResetLethalCause();
    if (!DamageEffectSpec) return;
    const FGameplayEffectContextHandle ContextHandle = DamageEffectSpec->GetContext();
    const auto *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
    if (MythicCtx) {
        const auto &Paid = MythicCtx->ResolvedDamage;
        LethalOrigin = Paid.Origin;
        LethalStatus = Paid.Status;
        bLethalCritical = !Paid.bPeriodic && MythicCtx->IsCriticalHit();
        if (LethalStatus.IsValid()) {
            LethalCauseTags.AddTag(LethalStatus);
            const auto *Status = MythicCtx->GetStatusDefinition();
            if (Status && Status->StatusType == LethalStatus && Status->GrantedStateTag.IsValid()) {
                LethalCauseTags.AddTag(Status->GrantedStateTag);
            }
        } else {
            // The source's proc rolls describe possible later effects. Only the settled hit caused this death.
            if (LethalOrigin.IsValid()) LethalCauseTags.AddTag(LethalOrigin);
            LethalCauseTags.AppendTags(MythicCtx->ActionFacets);
            LethalCauseTags.AppendTags(MythicCtx->GetHitTags());
        }
    }
    const float MaxHealth = FMath::Max(1.0f, GetMaxHealth());
    LethalOverkillFraction = FMath::Max(0.0f, (DamageMagnitude - FMath::Max(0.0f, OldValue)) / MaxHealth);

    const AActor *Victim = GetOwner();
    if (!bCanTransferImpact || !Victim || !AbilitySystemComponent || UMythicCombatRelationshipLibrary::IsPlayerPawn(Victim)
        || AbilitySystemComponent->HasMatchingGameplayTag(AI_KIND_CREATURE) || DamageEffectSpec->GetPeriod() > 0.f
        || (MythicCtx && MythicCtx->DamageOrigin == GAS_HIT_PERIODIC)) {
        return;
    }
    const UAbilitySystemComponent *SourceASC = ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
    const AActor *Attacker = SourceASC ? SourceASC->GetAvatarActor() : ContextHandle.GetOriginalInstigator();
    const AActor *Causer = ContextHandle.GetEffectCauser();
    const AActor *Source = Causer && Causer != Victim && Causer->GetWorld() == Victim->GetWorld() && !Causer->IsA<AController>()
        ? Causer : Attacker;
    FVector Center = FVector::ZeroVector;
    FMythicLifeRules::ResolveEntityLocation(Victim->GetWorld(), GetMassEntity(), Victim, Center);
    FVector SourceLocation = FVector::ZeroVector;
    if (Source && Source != Victim && Source->GetWorld() == Victim->GetWorld()
        && FMythicLifeRules::ResolveEntityLocation(Source->GetWorld(), FMythicLifeRules::ResolveMassEntity(Source->GetWorld(), Source),
                                                   Source, SourceLocation)) {
        LethalBodyImpact.Direction = (Center - SourceLocation).GetSafeNormal();
        if (!LethalBodyImpact.Direction.ContainsNaN() && !LethalBodyImpact.Direction.IsNearlyZero()) {
            LethalBodyImpact.Source = EMythicCorpseImpactSource::AttackerBearing;
        }
    }
    if (const FHitResult *Hit = ContextHandle.GetHitResult(); Hit && Hit->GetActor() == Victim && Hit->GetComponent()
        && !Hit->ImpactPoint.ContainsNaN()) {
        const UCapsuleComponent *Capsule = Victim->FindComponentByClass<UCapsuleComponent>();
        if (Capsule) {
            const float Radius = Capsule->GetScaledCapsuleRadius();
            const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
            const FVector Offset = Hit->ImpactPoint - Center;
            if (Offset.Size2D() <= Radius + LethalHitContactToleranceCm && FMath::Abs(Offset.Z) <= HalfHeight + LethalHitContactToleranceCm) {
                LethalBodyImpact.Contact.X = FVector::DotProduct(Offset, Victim->GetActorRightVector()) / FMath::Max(1.f, Radius);
                LethalBodyImpact.Contact.Y = Offset.Z / FMath::Max(1.f, HalfHeight);
                if (LethalBodyImpact.Source != EMythicCorpseImpactSource::None) {
                    LethalBodyImpact.Source = EMythicCorpseImpactSource::HitContact;
                }
            }
        }
        const FVector Travel = (Hit->TraceEnd - Hit->TraceStart).GetSafeNormal();
        if (!Travel.ContainsNaN() && !Travel.IsNearlyZero()) {
            LethalBodyImpact.Direction = Travel;
            LethalBodyImpact.Source = EMythicCorpseImpactSource::HitContact;
        }
    }
    LethalBodyImpact.DamageFraction = FMath::Max(0.f, DamageMagnitude / MaxHealth);
    LethalBodyImpact.bCritical = bLethalCritical;
    if (const UAttackFragment *Attack = Cast<UAttackFragment>(ContextHandle.GetSourceObject())) {
        LethalBodyImpact.WeaponImpactScale = Attack->GetDeathImpactScale();
    }
}

void UMythicLifeComponent::HandleCrowdControlTagChanged(const FGameplayTag Tag, int32 NewCount) {
    if (Tag == GAS_STATE_SPRINTING && AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
            const float Threshold = GetDefault<UMythicCombatSettings>()->MovingSpeedThresholdCmPerSec;
            const FVector Velocity = FMythicLifeRules::ResolveEntityVelocity(GetWorld(), GetMassEntity(), GetOwner());
            ASC->SetSprintMovement(NewCount > 0 && Velocity.SizeSquared2D() > FMath::Square(Threshold));
        }
    }
    ReevaluateCrowdControl();
}

void UMythicLifeComponent::HandleMovementAttributeChanged(const FOnAttributeChangeData &ChangeData) {
    ReevaluateCrowdControl();
}

void UMythicLifeComponent::ReevaluateCrowdControl() {
    if (!AbilitySystemComponent) {
        return;
    }
    if (AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD)
        || AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DOWNED)) {
        return;
    }
    const AActor *Owner = GetOwner();
    UCharacterMovementComponent *Move = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr;
    if (!Move) {
        return;
    }

    const bool bCannotAct = AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED)
        || AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_FROZEN);

    if (bCannotAct) {
        if (Move->MovementMode != MOVE_None) {
            Move->StopMovementImmediately();
            Move->DisableMovement();
        }
        return;
    }

    if (Move->MovementMode == MOVE_None) {
        Move->SetMovementMode(MOVE_Walking);
    }
    const bool bHasted = AbilitySystemComponent->HasMatchingGameplayTag(GAS_BUFF_HASTE);
    float SpeedScale = 1.0f;
    // Each active slow carries its own rolled bite; they stack multiplicatively and can never fully stop the target.
    // Falls back to the flat SlowMultiplier when no active slow has an authored band. Gated on the tag so an
    // unslowed pawn never pays for the active-effect walk.
    if (AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_SLOWED)) {
        SpeedScale *= UMythicStatusRegistry::GetControlReductionMultiplier(AbilitySystemComponent, GAS_DEBUFF_SLOWED, 1.0f - SlowMultiplier);
    }
    if (bHasted) {
        SpeedScale *= HasteMultiplier;
    }

    SpeedScale *= ComputeEncumbranceSpeedScale();

    const FGameplayTag SprintTag = GAS_STATE_SPRINTING;
    const bool bSprinting = SprintTag.IsValid() && AbilitySystemComponent->HasMatchingGameplayTag(SprintTag)
        && !AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_EXHAUSTED);

    float SpeedMultiplier = 1.0f;
    if (const UMythicAttributeSet_Utility *SpeedUtil = AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>()) {
        SpeedMultiplier = SpeedUtil->GetMovementSpeedMultiplier();
    }

    Move->MaxWalkSpeed = BaseWalkSpeed * MythicCombat::ComposeSpeedScale(SpeedMultiplier, SpeedScale, bSprinting);
}

TConstArrayView<UMythicInventoryComponent *> UMythicLifeComponent::GetOwnerInventoryComponents() const {
    const APawn *OwnerPawn = Cast<APawn>(GetOwner());
    AController *OwnerController = OwnerPawn ? OwnerPawn->GetController() : nullptr;
    if (IInventoryProviderInterface *Provider = Cast<IInventoryProviderInterface>(OwnerController)) {
        return Provider->GetInventoryView();
    }
    return {};
}

float UMythicLifeComponent::ComputeEncumbranceSpeedScale() const {
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    if (!Settings || !Settings->bEncumbranceEnabled) {
        return 1.0f;
    }
    float TotalWeight = 0.0f;
    for (const UMythicInventoryComponent *Inv : GetOwnerInventoryComponents()) {
        if (Inv) {
            TotalWeight += Inv->GetTotalCarriedWeight();
        }
    }
    const EMythicEncumbranceTier Tier =
        MythicEncumbrance::ComputeTier(TotalWeight, Settings->EncumbranceSoftCapacity, Settings->EncumbranceHardCapacity);
    return MythicEncumbrance::SpeedMultiplierForTier(Tier, Settings->EncumbranceHeavySpeedMultiplier, Settings->EncumbranceOverloadedSpeedMultiplier);
}

void UMythicLifeComponent::HandleInventoryChanged(int32) {
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    if (Settings && Settings->bEncumbranceEnabled) {
        ReevaluateCrowdControl();
    }
}

void UMythicLifeComponent::BindEncumbranceInventoryDelegates() {
    UnbindEncumbranceInventoryDelegates();
    for (UMythicInventoryComponent *Inv : GetOwnerInventoryComponents()) {
        if (Inv) {
            Inv->OnSlotUpdated.AddDynamic(this, &UMythicLifeComponent::HandleInventoryChanged);
            EncumbranceBoundInventories.Add(Inv);
        }
    }
}

void UMythicLifeComponent::UnbindEncumbranceInventoryDelegates() {
    for (const TWeakObjectPtr<UMythicInventoryComponent> &InvPtr : EncumbranceBoundInventories) {
        if (UMythicInventoryComponent *Inv = InvPtr.Get()) {
            Inv->OnSlotUpdated.RemoveDynamic(this, &UMythicLifeComponent::HandleInventoryChanged);
        }
    }
    EncumbranceBoundInventories.Reset();
}

void UMythicLifeComponent::HandleDamageDelivered(const struct FGameplayEventData *Payload) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    if (AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
        return;
    }
    const UMythicAttributeSet_Defense *Def = AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>();
    if (!LifeSet || !Def) {
        return;
    }
    const float LifePerHit = Def->GetLifePerHit();
    if (LifePerHit <= 0.0f) {
        return;
    }
    const float Cur = LifeSet->GetHealth();
    const float Max = LifeSet->GetMaxHealth();
    if (Cur > 0.0f && Cur < Max) {
        AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(),
                                                        FMath::Min(Cur + LifePerHit, Max));
    }
}

void UMythicLifeComponent::HandleKill(const struct FGameplayEventData *Payload) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    if (AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
        return;
    }
    const UMythicAttributeSet_Defense *Def = AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>();
    if (!LifeSet || !Def) {
        return;
    }
    const float LifePerKill = Def->GetLifePerKill();
    if (LifePerKill <= 0.0f) {
        return;
    }
    const float Cur = LifeSet->GetHealth();
    const float Max = LifeSet->GetMaxHealth();
    if (Cur > 0.0f && Cur < Max) {
        AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(),
                                                        FMath::Min(Cur + LifePerKill, Max));
    }
}

void UMythicLifeComponent::SetSprintExhausted(bool bExhausted) {
    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_EXHAUSTED, bExhausted);
    ReevaluateCrowdControl();
    if (const auto *Pawn = Cast<APawn>(GetOwner())) {
        if (auto *PC = Cast<AMythicPlayerController>(Pawn->GetController())) PC->ClientNotifyExhausted(bExhausted);
    }
}

float UMythicLifeComponent::ComputeRegenTarget(float Cur, float Max, float Rate, float DeltaSeconds) {
    return FMythicLifeRules::ComputeRegenTarget(Cur, Max, Rate, DeltaSeconds);
}

float UMythicLifeComponent::ComputeStaminaAfterSprintTick(float Cur, float DrainPerSecond, float DeltaSeconds) {
    return FMythicLifeRules::ComputeStaminaAfterSprintTick(Cur, DrainPerSecond, DeltaSeconds);
}

bool UMythicLifeComponent::ShouldRecoverFromExhaustion(float CurrentStamina, float MaxStamina, float RecoverFraction) {
    return FMythicLifeRules::ShouldRecoverFromExhaustion(CurrentStamina, MaxStamina, RecoverFraction);
}

namespace {
/**
 * The stamina-cost reduction a build actually gets, after the authored ceiling. At a ceiling of 1.0 a stacked
 * build acts for free and stamina stops being a resource, so both the check and the spend read it from here.
 */
float GrantedStaminaCostReduction(float RawReduction) {
    return FMath::Min(RawReduction, GetDefault<UMythicCombatSettings>()->MaxStaminaCostReduction);
}
}

bool UMythicLifeComponent::CanSpendStamina(float Cost) const {
    if (!FMath::IsFinite(Cost) || Cost<0.0f) return false;
    if (Cost <= 0.0f) {
        return true;
    }
    const UMythicAttributeSet_Utility *Util = AbilitySystemComponent ? AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>() : nullptr;
    if (!Util) {
        return false;
    }
    return Util->GetCurrentStamina() >= EffectiveStaminaCost(Cost, GrantedStaminaCostReduction(Util->GetStaminaCostReduction()));
}

double UMythicLifeComponent::SecondsUntilStaminaCostChanges(float Cost) const {
    const auto *Utility = AbilitySystemComponent ? AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>() : nullptr;
    if (!Utility) return 0.;
    const float Required = EffectiveStaminaCost(Cost, GrantedStaminaCostReduction(Utility->GetStaminaCostReduction()));
    return Utility->GetVitalRate().SecondsUntilAffordabilityChanges(Utility->GetCurrentStamina(), Utility->GetMaxStamina(), Required);
}

float UMythicLifeComponent::EffectiveStaminaCost(float RawCost, float StaminaCostReduction) {
    return FMythicLifeRules::EffectiveStaminaCost(RawCost, StaminaCostReduction);
}

bool UMythicLifeComponent::TrySpendStamina(float Cost) {
    if (!FMath::IsFinite(Cost) || Cost<0.0f) return false;
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || Cost <= 0.0f) {
        return Cost <= 0.0f;
    }
    const UMythicAttributeSet_Utility *Util = AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>();
    if (!Util) {
        return false;
    }
    const float Effective = EffectiveStaminaCost(Cost, GrantedStaminaCostReduction(Util->GetStaminaCostReduction()));
    const float Cur = Util->GetCurrentStamina();
    if (!FMath::IsFinite(Cur) || !FMath::IsFinite(Effective) || Effective==MAX_flt || Cur < Effective) {
        return false;
    }
    AbilitySystemComponent->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute(), Cur - Effective);
    return true;
}

void UMythicLifeComponent::ClearGameplayTags() const {
    if (AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DYING, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DEAD, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_EXHAUSTED, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_INCOMBAT, false);
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_MOVING, false);
    }
}

void UMythicLifeComponent::StartMovementSampling() {
    const AActor *Owner = GetOwner();
    const APawn *OwnerPawn = Cast<APawn>(Owner);
    const bool bPlayerControlled = OwnerPawn && OwnerPawn->IsPlayerControlled();
    UWorld *World = GetWorld();
    UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!World || !Clock || !Owner || !Owner->HasAuthority() || (!bMovementSamplingEnabled && !bPlayerControlled)) {
        return;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Interval = Settings ? Settings->MovementSampleIntervalSeconds : 0.0f;
    if (Interval <= 0.0f) {
        return;
    }
    ResetMovementSampling();
    UMythicClockSubsystem::CancelHandle(World, MovementSampleDeadlineHandle);
    MovementSampleDeadlineHandle = Clock->ScheduleAt(
        Clock->GetWorldTime() + static_cast<double>(Interval),
        FSimpleDelegate::CreateUObject(this, &ThisClass::HandleMovementSampleDeadline));
}

void UMythicLifeComponent::HandleMovementSampleDeadline() {
    MovementSampleDeadlineHandle = 0;
    if (!IsInitialized() || !AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    SampleMovement();
    UWorld *World = GetWorld();
    UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Interval = Settings ? Settings->MovementSampleIntervalSeconds : 0.0f;
    if (Clock && Interval > 0.0f && IsInitialized() && !IsDead()) {
        MovementSampleDeadlineHandle = Clock->ScheduleAt(
            Clock->GetWorldTime() + static_cast<double>(Interval),
            FSimpleDelegate::CreateUObject(this, &ThisClass::HandleMovementSampleDeadline));
    }
}

void UMythicLifeComponent::LatchFallState(const bool bFalling, const float Z) {
    if (!bFalling) {
        bFallTracked = false;
        return;
    }
    if (!bFallTracked) {
        bFallTracked = true;
        FallStartZ = Z;
    }
    // A jump's rise is not depth: measure from the top of the arc so a leap off a ledge reads like its landing.
    FallStartZ = FMath::Max(FallStartZ, Z);
}

void UMythicLifeComponent::ResetMovementSampling() {
    bHasSampledLocation = false;
    bMovingTagActive = false;
    bStillBeganRaised = false;
    DistanceSinceStill = 0.0f;
    SecondsStill = 0.0f;
    bFallTracked = false;
    FallStartZ = 0.0f;
}

void UMythicLifeComponent::RaiseMovedEvent(const float Centimetres) const {
    if (Centimetres <= 0.0f || !AbilitySystemComponent) {
        return;
    }
    FGameplayEventData Payload;
    Payload.EventTag = GAS_EVENT_MOVED;
    Payload.Instigator = GetOwner();
    Payload.Target = GetOwner();
    Payload.EventMagnitude = Centimetres;
    AbilitySystemComponent->HandleGameplayEvent(GAS_EVENT_MOVED, &Payload);
}

void UMythicLifeComponent::AddDistanceSinceStill(const float Centimetres) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || !FMath::IsFinite(Centimetres)
        || Centimetres <= 0.0f) {
        return;
    }
    DistanceSinceStill += Centimetres;
    RaiseMovedEvent(Centimetres);
}

float UMythicLifeComponent::GetFallDepthMetres() const {
    if (!bFallTracked) {
        return 0.0f;
    }
    const AActor *Owner = GetOwner();
    const UCharacterMovementComponent *Move = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr;
    if (!Move || !Move->IsFalling()) {
        return 0.0f;
    }
    FVector Location = FVector::ZeroVector;
    if (!FMythicLifeRules::ResolveEntityLocation(GetWorld(), GetMassEntity(), Owner, Location)) {
        return 0.0f;
    }
    return FMath::Max(0.0f, FallStartZ - static_cast<float>(Location.Z)) / 100.0f;
}

void UMythicLifeComponent::SampleMovement() {
    AActor *Owner = GetOwner();
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Owner || !Settings || !AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }

    FVector Location = FVector::ZeroVector;
    if (!FMythicLifeRules::ResolveEntityLocation(GetWorld(), GetMassEntity(), Owner, Location)) {
        return;
    }
    FVector Delta = bHasSampledLocation ? Location - LastSampledLocation : FVector::ZeroVector;
    LastSampledLocation = Location;
    bHasSampledLocation = true;

    const UCharacterMovementComponent *Move = Owner->FindComponentByClass<UCharacterMovementComponent>();
    const bool bFalling = Move && Move->IsFalling();
    LatchFallState(bFalling, static_cast<float>(Location.Z));
    if (bFalling) {
        // A fall is not travel; only the ground covered under the arc counts.
        Delta.Z = 0.0;
        OnFallDepthSampled.Broadcast(GetFallDepthMetres());
    }

    const float Threshold = FMath::Max(0.0f, Settings->MovingSpeedThresholdCmPerSec);
    const FVector Velocity = FMythicLifeRules::ResolveEntityVelocity(GetWorld(), GetMassEntity(), Owner);
    const bool bTravelling = Velocity.SizeSquared2D() > FMath::Square(Threshold);
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
        ASC->SetSprintMovement(bTravelling && ASC->HasMatchingGameplayTag(GAS_STATE_SPRINTING));
    }
    if (bTravelling) {
        const float Step = static_cast<float>(Delta.Size());
        SecondsStill = 0.0f;
        bStillBeganRaised = false;
        DistanceSinceStill += Step;
        if (!bMovingTagActive) {
            bMovingTagActive = true;
            SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_MOVING, true);
        }
        RaiseMovedEvent(Step);
        return;
    }

    SecondsStill += FMath::Max(0.0f, Settings->MovementSampleIntervalSeconds);
    if (bMovingTagActive && !bStillBeganRaised) {
        bStillBeganRaised = true;
        OnStillBegan.Broadcast();
    }
    if (bMovingTagActive && SecondsStill + KINDA_SMALL_NUMBER >= Settings->StillGraceSeconds) {
        bMovingTagActive = false;
        DistanceSinceStill = 0.0f;
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_MOVING, false);
    }
}

void UMythicLifeComponent::MarkInCombat() {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    if (!AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_INCOMBAT)) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_INCOMBAT, true);
    }
    UMythicClockSubsystem::CancelHandle(GetWorld(), CombatTagDeadlineHandle);
    LifeState.InCombatUntil = 0.0;
    const double Duration = static_cast<double>(CombatTagDuration);
    if (Duration > 0.0) {
        if (UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
            LifeState.InCombatUntil = Clock->GetWorldTime() + Duration;
            CombatTagDeadlineHandle = Clock->ScheduleAt(
                LifeState.InCombatUntil,
                FSimpleDelegate::CreateUObject(this, &ThisClass::ClearInCombat));
        }
    }
    SyncLifeState();
}

void UMythicLifeComponent::ClearInCombat() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), CombatTagDeadlineHandle);
    LifeState.InCombatUntil = 0.0;
    if (AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_INCOMBAT, false);
    }
    SyncLifeState();
}

float UMythicLifeComponent::GetHealth() const {
    return (LifeSet ? LifeSet->GetHealth() : 0.0f);
}

float UMythicLifeComponent::GetMaxHealth() const {
    return (LifeSet ? LifeSet->GetMaxHealth() : 0.0f);
}

float UMythicLifeComponent::GetHealthNormalized() const {
    if (LifeSet) {
        const float Health = LifeSet->GetHealth();
        const float MaxHealth = LifeSet->GetMaxHealth();

        return ((MaxHealth > 0.0f) ? (Health / MaxHealth) : 0.0f);
    }

    return 0.0f;
}

void UMythicLifeComponent::TriggerGameplayEvent_DeliveredHit(AActor *DamageInstigator, const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude,
                                                             float OldValue, float NewValue) const {
    if (!OnDeliveredHitGameplayEventTag.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Skipping TriggerGameplayEvent_DeliveredHit: OnDeliveredHitGameplayEventTag is not set."));
        return;
    }

    if (auto SourceASC = DamageEffectSpec->GetEffectContext().GetOriginalInstigatorAbilitySystemComponent()) {
        if (!AbilitySystemComponent) {
            UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_DeliveredHit: AbilitySystemComponent is NULL."));
            return;
        }

        UDamageResult *DamageResult = NewObject<UDamageResult>();
        DamageResult->OldHealth = OldValue;
        DamageResult->NewHealth = NewValue;

        FGameplayEventData Payload;
        Payload.EventTag = OnDeliveredHitGameplayEventTag;
        Payload.Instigator = DamageInstigator;
        Payload.Target = AbilitySystemComponent->GetAvatarActor();
        Payload.OptionalObject = DamageEffectSpec->Def;
        Payload.OptionalObject2 = DamageResult;
        Payload.ContextHandle = DamageEffectSpec->GetContext();
        Payload.InstigatorTags = *DamageEffectSpec->CapturedSourceTags.GetAggregatedTags();
        Payload.TargetTags = *DamageEffectSpec->CapturedTargetTags.GetAggregatedTags();
        Payload.EventMagnitude = DamageMagnitude;

        FScopedPredictionWindow NewScopedWindow(SourceASC, true);

        SourceASC->HandleGameplayEvent(OnDeliveredHitGameplayEventTag, &Payload);
    }
    else {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_DeliveredHit: Source ASC is NULL."));
    }
}

void UMythicLifeComponent::TriggerGameplayEvent_DeliveredHeal(AActor *DamageInstigator, const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude,
                                                              float OldValue, float NewValue) {
    if (!OnDeliveredHealGameplayEventTag.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Skipping TriggerGameplayEvent_DeliveredHeal: OnDeliveredHealGameplayEventTag is not set."));
        return;
    }

    if (auto SourceASC = DamageEffectSpec->GetEffectContext().GetOriginalInstigatorAbilitySystemComponent()) {
        if (!AbilitySystemComponent) {
            UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_DeliveredHeal: AbilitySystemComponent is NULL."));
            return;
        }

        UDamageResult *DamageResult = NewObject<UDamageResult>();
        DamageResult->OldHealth = OldValue;
        DamageResult->NewHealth = NewValue;

        FGameplayEventData Payload;
        Payload.EventTag = OnDeliveredHealGameplayEventTag;
        Payload.Instigator = DamageInstigator;
        Payload.Target = AbilitySystemComponent->GetAvatarActor();
        Payload.OptionalObject = DamageEffectSpec->Def;
        Payload.OptionalObject2 = DamageResult;
        Payload.ContextHandle = DamageEffectSpec->GetContext();
        Payload.InstigatorTags = *DamageEffectSpec->CapturedSourceTags.GetAggregatedTags();
        Payload.TargetTags = *DamageEffectSpec->CapturedTargetTags.GetAggregatedTags();
        Payload.EventMagnitude = DamageMagnitude;

        FScopedPredictionWindow NewScopedWindow(SourceASC, true);

        SourceASC->HandleGameplayEvent(OnDeliveredHealGameplayEventTag, &Payload);
    }
    else {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_DeliveredHeal: Source ASC is NULL."));
    }
}

void UMythicLifeComponent::TriggerGameplayEvent_ReceivedHeal(AActor *DamageInstigator, const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude,
                                                             float OldValue, float NewValue) {
    if (!OnHealReceivedGameplayEventTag.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Skipping TriggerGameplayEvent_ReceivedHeal: OnHealReceivedGameplayEventTag is not set."));
        return;
    }

    if (!AbilitySystemComponent) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_ReceivedHeal: AbilitySystemComponent is NULL."));
        return;
    }

    auto SourceASC = DamageEffectSpec->GetEffectContext().GetOriginalInstigatorAbilitySystemComponent();
    if (!SourceASC) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_ReceivedHeal: Source ASC is NULL."));
        return;
    }

    UDamageResult *DamageResult = NewObject<UDamageResult>();
    DamageResult->OldHealth = OldValue;
    DamageResult->NewHealth = NewValue;

    FGameplayEventData Payload;
    Payload.EventTag = OnHealReceivedGameplayEventTag;
    Payload.Instigator = DamageInstigator;
    Payload.Target = SourceASC->GetAvatarActor();
    Payload.OptionalObject = DamageEffectSpec->Def;
    Payload.OptionalObject2 = DamageResult;
    Payload.ContextHandle = DamageEffectSpec->GetContext();
    Payload.InstigatorTags = *DamageEffectSpec->CapturedSourceTags.GetAggregatedTags();
    Payload.TargetTags = *DamageEffectSpec->CapturedTargetTags.GetAggregatedTags();
    Payload.EventMagnitude = DamageMagnitude;

    FScopedPredictionWindow NewScopedWindow(AbilitySystemComponent, true);

    AbilitySystemComponent->HandleGameplayEvent(OnHealReceivedGameplayEventTag, &Payload);
}

void UMythicLifeComponent::TriggerGameplayEvent_Death(AActor *DamageInstigator, const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude,
                                                      float OldValue, float NewValue) {
    if (!OnDeathGameplayEventTag.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Skipping TriggerGameplayEvent_Death: OnDeathGameplayEventTag is not set."));
        return;
    }
    if (!AbilitySystemComponent) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_Death: AbilitySystemComponent is NULL."));
        return;
    }

    auto SourceASC = DamageEffectSpec->GetEffectContext().GetOriginalInstigatorAbilitySystemComponent();
    if (!SourceASC) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_Death: Source ASC is NULL."));
        return;
    }

    UDamageResult *DamageResult = NewObject<UDamageResult>();
    DamageResult->OldHealth = OldValue;
    DamageResult->NewHealth = NewValue;

    FGameplayEventData Payload;
    Payload.EventTag = OnDeathGameplayEventTag;
    Payload.Instigator = DamageInstigator;
    Payload.Target = SourceASC->GetAvatarActor();
    Payload.OptionalObject = DamageEffectSpec->Def;
    Payload.OptionalObject2 = DamageResult;
    Payload.ContextHandle = DamageEffectSpec->GetContext();
    Payload.InstigatorTags = *DamageEffectSpec->CapturedSourceTags.GetAggregatedTags();
    Payload.TargetTags = *DamageEffectSpec->CapturedTargetTags.GetAggregatedTags();
    Payload.EventMagnitude = DamageMagnitude;

    FScopedPredictionWindow NewScopedWindow(AbilitySystemComponent, true);

    AbilitySystemComponent->HandleGameplayEvent(OnDeathGameplayEventTag, &Payload);
}

void UMythicLifeComponent::TriggerGameplayEvent_Kill(AActor *DamageInstigator, const FGameplayEffectSpec *DamageEffectSpec, float DamageMagnitude,
                                                     float OldValue, float NewValue) {
    if (!OnKillGameplayEventTag.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Skipping TriggerGameplayEvent_Kill: OnKillGameplayEventTag is not set."));
        return;
    }
    if (!AbilitySystemComponent) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_Kill: AbilitySystemComponent is NULL."));
        return;
    }

    auto SourceASC = DamageEffectSpec->GetEffectContext().GetOriginalInstigatorAbilitySystemComponent();
    if (!SourceASC) {
        UE_LOG(Myth, Error, TEXT("MythicHealthComponent: TriggerGameplayEvent_Kill: Source ASC is NULL."));
        return;
    }

    UDamageResult *DamageResult = NewObject<UDamageResult>();
    DamageResult->OldHealth = OldValue;
    DamageResult->NewHealth = NewValue;

    FGameplayEventData Payload;
    Payload.EventTag = OnKillGameplayEventTag;
    Payload.Instigator = DamageInstigator;
    Payload.Target = AbilitySystemComponent->GetAvatarActor();
    Payload.OptionalObject = DamageEffectSpec->Def;
    Payload.OptionalObject2 = DamageResult;
    Payload.ContextHandle = DamageEffectSpec->GetContext();
    Payload.InstigatorTags = *DamageEffectSpec->CapturedSourceTags.GetAggregatedTags();
    Payload.TargetTags = *DamageEffectSpec->CapturedTargetTags.GetAggregatedTags();
    Payload.EventMagnitude = DamageMagnitude;

    FScopedPredictionWindow NewScopedWindow(SourceASC, true);

    SourceASC->HandleGameplayEvent(OnKillGameplayEventTag, &Payload);

    if (SharedKillCreditRange > 0.0f) {
        const AActor *KillerAvatar = SourceASC->GetAvatarActor();
        const AController *KillerController = nullptr;
        if (const APawn *KillerPawn = Cast<APawn>(KillerAvatar)) {
            KillerController = KillerPawn->GetController();
        }
        if (Cast<AMythicPlayerController>(KillerController)) {
            const AActor *VictimActor = AbilitySystemComponent->GetAvatarActor();
            const FVector VictimLocation = VictimActor ? VictimActor->GetActorLocation() : FVector::ZeroVector;
            const float RangeSq = FMath::Square(SharedKillCreditRange);
            if (const UWorld *World = GetWorld()) {
                if (const AGameStateBase *GameState = World->GetGameState()) {
                    for (APlayerState *PS : GameState->PlayerArray) {
                        if (!PS) {
                            continue;
                        }
                        AMythicPlayerController *MythicPC = Cast<AMythicPlayerController>(PS->GetOwningController());
                        if (!MythicPC || MythicPC == KillerController) {
                            continue;
                        }
                        const APawn *PlayerPawn = PS->GetPawn();
                        const float DistSq = PlayerPawn
                            ? FVector::DistSquared(PlayerPawn->GetActorLocation(), VictimLocation)
                            : TNumericLimits<float>::Max();
                        if (!IsEligibleForSharedKillCredit(false, DistSq, RangeSq)) {
                            continue;
                        }
                        if (UObjectiveTracker *Tracker = MythicPC->GetObjectiveTracker()) {
                            Tracker->ApplySharedKillCredit(Payload);
                        }
                    }
                }
            }
        }
    }
}

void UMythicLifeComponent::HandleHealthChanged(AActor *DamageInstigator, AActor *DamageCauser, const FGameplayEffectSpec *DamageEffectSpec,
                                               float DamageMagnitude, float OldValue, float NewValue) {
    if (NewValue > OldValue && OldValue > 0.0f) {
        TriggerGameplayEvent_DeliveredHeal(DamageInstigator, DamageEffectSpec, DamageMagnitude, OldValue, NewValue);
        TriggerGameplayEvent_ReceivedHeal(DamageInstigator, DamageEffectSpec, DamageMagnitude, OldValue, NewValue);
    }
    else if (NewValue <= 0.0f) {
        TriggerGameplayEvent_Death(DamageInstigator, DamageEffectSpec, DamageMagnitude, OldValue, NewValue);
        TriggerGameplayEvent_Kill(DamageInstigator, DamageEffectSpec, DamageMagnitude, OldValue, NewValue);
    }
    else if (NewValue < OldValue && OldValue > 0.0f) {
        TriggerGameplayEvent_DeliveredHit(DamageInstigator, DamageEffectSpec, DamageMagnitude, OldValue, NewValue);
    }
}

void UMythicLifeComponent::HandleMaxHealthChanged(AActor *DamageInstigator, AActor *DamageCauser, const FGameplayEffectSpec *DamageEffectSpec,
                                                  float DamageMagnitude, float OldValue, float NewValue) {}

void UMythicLifeComponent::RefreshHealthBands() const {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings || !Settings->HealthBands.IsConfigured()) {
        return;
    }
    const UMythicAttributeSet_Life *Life = AbilitySystemComponent->GetSet<UMythicAttributeSet_Life>();
    if (!Life) {
        return;
    }

    const float Fraction = FMythicHealthBandRules::FractionOf(Life->GetHealth(), Life->GetMaxHealth());
    FGameplayTagContainer Active;
    FMythicHealthBandRules::ResolveBands(Settings->HealthBands.Bands, Fraction, Active);

    for (const FMythicHealthBand &Band : Settings->HealthBands.Bands) {
        if (Band.Tag.IsValid()) {
            SetReplicatedStateTag(AbilitySystemComponent, Band.Tag, Active.HasTagExact(Band.Tag));
        }
    }
}
