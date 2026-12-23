#include "MythicLifeComponent.h"
#include "Abilities/GameplayAbility.h"
#include "MassAbilityAction.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicCharacter_Player.h"
#include "GameFramework/WorldSettings.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include "Mythic.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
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
#include "MythicAttributeSet_Survival.h"
#include "MythicAttributeSet_Utility.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/MythicPlayerController.h"
#include "MythicAttributeSet_Life.h"
#include "Settings/MythicValuesSettings.h"
#include "AbilitySystemGlobals.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Net/UnrealNetwork.h"
#include "World/Death/MythicCorpse.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicStatComponent.h"
#include "World/Clock/MythicClockSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Combat/MythicCombatAttribution.h"
#endif

namespace {
struct FStaminaPayment {
    float After = 0.f;
    float Spent = 0.f;
};

bool QuoteStamina(const UMythicLifeComponent &Life, const UAbilitySystemComponent *System, float Cost, FStaminaPayment &Payment) {
    if (!System || !System->GetSet<UMythicAttributeSet_Utility>()) return false;
    const float Reduction = UMythicStatComponent::Read(System, UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute());
    const float Price = FMythicLifeRules::EffectiveStaminaCost(Cost, Reduction);
    const float Before = Life.GetCurrentStamina();
    Payment.After = Before;
    if (Price == MAX_flt || !FMassAbilityCost::TrySpend(Price, Payment.After)) return false;
    Payment.Spent = Before - Payment.After;
    return true;
}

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
    LifeSet = const_cast<UMythicAttributeSet_Life *>(ResolvedLifeSet);
    LifeSet->HealthBody = this;
#if WITH_DEV_AUTOMATION_TESTS
    LifeSet->UnboundTestHealth.Reset();
#endif

    if (auto *Defense = const_cast<UMythicAttributeSet_Defense *>(InASC->GetSet<UMythicAttributeSet_Defense>())) {
        Defense->BoundLife = this;
#if WITH_DEV_AUTOMATION_TESTS
        Defense->UnboundTestShield = 0.f;
        Defense->UnboundTestMeters = {};
#endif
    }
    if (auto *Needs = const_cast<UMythicAttributeSet_Survival *>(InASC->GetSet<UMythicAttributeSet_Survival>())) {
        Needs->Body = this;
    }
    ResetKillContextCapture();

    if (const UCharacterMovementComponent *Move = Owner->FindComponentByClass<UCharacterMovementComponent>()) {
        BaseWalkSpeed = Move->MaxWalkSpeed;
    }
    BindMovementTags(true);

    if (auto *Stats = UMythicStatComponent::Find(AbilitySystemComponent)) {
        Stats->OnStatChanged.AddUObject(this, &ThisClass::HandleStatChanged);
    } else {
        AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(
            UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute()).AddWeakLambda(
            this, [this](const FOnAttributeChangeData &) { ReevaluateCrowdControl(); });
    }

    StartMovementSampling();

    if (Owner->HasAuthority()) {
        LifeSet->ResetForRespawn();
        if (const auto *Utility = AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>()) {
            const float Full = Utility->GetMaxStamina();
            PublishStamina({0., Full, 0.f, Full});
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

    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
        if (Owner->HasAuthority()) ASC->StartVitalRates(*this);
        else OnRep_OwnerVitals();
    }
    if (!Owner->HasAuthority()) {
        NotifyHealth({}, {});
        OnRep_TimedTags();
        OnRep_Meters();
    }
    RefreshHealthBands();

    ReevaluateCrowdControl();
}

void UMythicLifeComponent::CancelVitalEffects(bool bIncludeStatuses) {
    if (!PlayerValuesEntity.IsSet()) return;
    if (auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
        Living->CancelVitalEffects(PlayerValuesEntity, bIncludeStatuses);
    }
}

void UMythicLifeComponent::UninitializeFromAbilitySystem() {
    CancelVitalEffects();
    if (!AppliedTimedTags.IsEmpty()) SyncTimedTags({});
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StopVitalRates(*this);
    ClearGameplayTags();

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

    if (AbilitySystemComponent) BindMovementTags(false);

    if (LifeSet && LifeSet->HealthBody.Get() == this) LifeSet->HealthBody.Reset();

    if (AbilitySystemComponent) {
        if (auto *Defense = const_cast<UMythicAttributeSet_Defense *>(AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>());
                Defense && Defense->BoundLife.Get() == this) Defense->BoundLife.Reset();
        if (auto *Set = const_cast<UMythicAttributeSet_Survival *>(AbilitySystemComponent->GetSet<UMythicAttributeSet_Survival>());
            Set && Set->Body.Get() == this) Set->Body.Reset();
        if (auto *Stats = UMythicStatComponent::Find(AbilitySystemComponent)) Stats->OnStatChanged.RemoveAll(this);
        AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(
            UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute()).RemoveAll(this);
    }

    LifeSet = nullptr;
    AbilitySystemComponent = nullptr;
}

void UMythicLifeComponent::RecoverFromStrike(float Amount) {
    if (Amount <= 0.f || IsDead()) return;
    const float Current = GetHealth();
    const float Next = FMythicLifeRules::HealthAfterGain(Current, GetMaxHealth(), Amount);
    if (Next > Current) CommitHealth(Next);
}

void UMythicLifeComponent::ResolveLethalDamage(AActor *Killer) {
    if (!LifeSet || !AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || IsDead()) return;
    // A reaction may have saved the victim while the lethal hit was being reported.
    if (LifeSet->ConsumeDeathHandled() || GetHealth() > 0.f) return;
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings ? Settings->DamageOrigins.Find(LethalOrigin) : nullptr;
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

void UMythicLifeComponent::BindEntityIdentity(const FMythicEntityId &InEntityId, FMassEntityHandle InMassEntity,
                                              bool bInRevivable, bool bInPracticeTarget) {
    BoundEntityId = InEntityId;
    bPracticeTarget = bInPracticeTarget;
    if (InMassEntity.IsSet()) {
        BoundMassEntity = InMassEntity;
    }
    LifeState.bRevivable = bInRevivable || IsOwnerRevivablePlayer();
    SyncLifeState();
}

void UMythicLifeComponent::ClearEntityBinding() {
    check(!IsInitialized());
    BoundEntityId.Reset();
    BoundMassEntity = {};
    Meters = {};
    bPracticeTarget = false;
    LifeState = {};
    DownedKillerActor = nullptr;
    ResetKillContextCapture();
}

void UMythicLifeComponent::SetRevivable(bool bInRevivable) {
    LifeState.bRevivable = bInRevivable || IsOwnerRevivablePlayer();
    SyncLifeState();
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
    auto *Actor = DownedKillerActor.Get();
    if (!LifeState.DownedBy.IsValid()) return Actor;
    if (const auto *World = GetWorld()) {
        if (auto *Current = MythicCombat::FIncidents::ResolveSource(*World, LifeState.DownedBy)) return Current;
    }
    return Actor && MythicCombat::FIncidents::Identify(*Actor) == LifeState.DownedBy ? Actor : nullptr;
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
    CancelVitalEffects(false);
    LifeState.DownedBy = LethalSource.IsValid() ? LethalSource : MythicCurrency::ResolveEntityId(Killer);
    DownedKillerActor = Killer;
    CancelReviveChannel();

    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DOWNED, true);
    if (auto *State = Cast<AMythicPlayerState>(AbilitySystemComponent->GetOwner())) State->GetSkillComponent()->CancelWindows();
    AbilitySystemComponent->CancelAllAbilities();

    if (UCharacterMovementComponent *Move = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr) {
        Move->StopMovementImmediately();
        Move->DisableMovement();
    }

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    MythicCombatQA::RecordLife(AbilitySystemComponent.Get(), TEXT("downed"), Killer);
#endif
    UE_LOG(Myth, Log, TEXT("LifeComponent: %s is DOWNED (co-op) by %s."), *GetNameSafe(Owner),
        LifeState.DownedBy.IsValid() ? *LifeState.DownedBy.ToDebugString() : *GetNameSafe(Killer));
    OnDownedNative.Broadcast(Owner);
    OnDowned.Broadcast(Owner);

    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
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
        if (LifeSet->ConsumeDeathHandled()) {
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
    LethalSource = LifeState.DownedBy;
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
    if (!LifeSet || !FMath::IsFinite(Fraction)) return;
    const float NewHealth = LifeSet->GetMaxHealth() * FMath::Clamp(Fraction, 0.f, 1.f);
    if (CommitHealth(NewHealth) && LifeSet) LifeSet->RefreshOutOfHealthLatch();
}

void UMythicLifeComponent::ServerReviveFromDowned() {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || !IsDowned()) {
        return;
    }
    AActor *Reviver = ActiveReviver.Get();
    const bool bPayReviver = LifeState.bPayReviverOnNextRevive;
    LifeState.bPayReviverOnNextRevive = false;
    LeaveDownedState();

    if (LifeSet) {
        const float Fraction = GetDefault<UMythicCombatSettings>()->ReviveHealthFraction;
        const float NewHealth = FMath::Max(1.f, LifeSet->GetMaxHealth() * Fraction);
        if (CommitHealth(NewHealth) && LifeSet) LifeSet->RefreshOutOfHealthLatch();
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
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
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
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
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
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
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
    DOREPLIFETIME(UMythicLifeComponent, HealthSample);
    DOREPLIFETIME_CONDITION(UMythicLifeComponent, Stamina, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicLifeComponent, Shield, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicLifeComponent, Meters, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicLifeComponent, TimedTags, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicLifeComponent, Survival, COND_OwnerOnly);
}

bool UMythicLifeComponent::IsEligibleForSharedKillCredit(bool bIsKiller, float DistSqToVictim, float RangeSq) {
    return FMythicLifeRules::IsEligibleForSharedKillCredit(bIsKiller, DistSqToVictim, RangeSq);
}

void UMythicLifeComponent::SetReplicatedStateTag(UAbilitySystemComponent *ASC, const FGameplayTag &Tag, bool bActive) {
    if (ASC && Tag.IsValid()) {
        ASC->SetLooseGameplayTagCount(Tag, bActive ? 1 : 0, EGameplayTagReplicationState::CountToOwner);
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
    CancelVitalEffects();
    UMythicClockSubsystem::CancelHandle(GetWorld(), BleedOutDeadlineHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), MovementSampleDeadlineHandle);
    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DYING, true);
    SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_DEAD, true);
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) ASC->StopVitalRates(*this);
    if (auto *State = Cast<AMythicPlayerState>(AbilitySystemComponent->GetOwner())) State->GetSkillComponent()->CancelWindows();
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
                const UMythicValuesSettings *Values = GetDefault<UMythicValuesSettings>();
                const float PenaltyFrac = Values ? Values->DeathProficiencyPenaltyFraction : 0.0f;
                if (PenaltyFrac > 0.0f) {
                    if (AMythicPlayerController *MythicPC = Cast<AMythicPlayerController>(Controller)) {
                        if (UProficiencyComponent *ProfComp = const_cast<UProficiencyComponent*>(MythicPC->GetProficiencyComponent())) {
                            ProfComp->ApplyDeathPenalty(PenaltyFrac);
                        }
                    }
                }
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
    LethalSource.Reset();
    LethalOrigin = {};
    LethalCauseTags.Reset();
    bLethalCritical = false;
    LethalOverkillFraction = 0.0f;
    LethalBodyImpact = {};
}

namespace {
constexpr float LethalHitContactToleranceCm = 25.f;
}

void UMythicLifeComponent::CaptureLethalKillContext(const FMythicDamageInput *Input, float DamageMagnitude, float OldValue,
    bool bCanTransferImpact) {
    ResetLethalCause();
    if (!Input) return;
    const auto &ContextHandle = Input->Context;
    const auto *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
    if (MythicCtx) {
        const auto &Paid = MythicCtx->ResolvedDamage;
        LethalOrigin = Paid.Origin;
        LethalStatus = Paid.Status;
        if (Paid.bPeriodic || MythicCtx->MassSource) LethalSource = MythicCtx->StatusSource;
        bLethalCritical = !Paid.bPeriodic && MythicCtx->IsCriticalHit();
        const auto *Status = MythicCtx->GetStatusDefinition();
        const auto State = Status && Status->StatusType == LethalStatus ? Status->GrantedStateTag : FGameplayTag{};
        LethalCauseTags = FMythicDeathRecord::CauseTags(LethalOrigin, LethalStatus, State, bLethalCritical,
            MythicCtx->ActionFacets, MythicCtx->GetHitTags());
    }
    const float MaxHealth = FMath::Max(1.0f, GetMaxHealth());
    LethalOverkillFraction = FMath::Max(0.0f, (DamageMagnitude - FMath::Max(0.0f, OldValue)) / MaxHealth);

    const AActor *Victim = GetOwner();
    if (!bCanTransferImpact || !Victim || !AbilitySystemComponent || UMythicCombatRelationshipLibrary::IsPlayerPawn(Victim)
        || Input->Period > 0.f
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

void UMythicLifeComponent::BindMovementTags(bool bBind) {
    const FGameplayTag Tags[] = {GAS_STATE_DEAD, GAS_STATE_DOWNED, GAS_DEBUFF_STUNNED, GAS_DEBUFF_FROZEN, GAS_DEBUFF_SLOWED,
        GAS_BUFF_HASTE, GAS_STATE_SPRINTING, GAS_STATE_EXHAUSTED};
    for (const auto Tag : Tags) {
        const auto Change = Tag == GAS_DEBUFF_SLOWED ? EGameplayTagEventType::AnyCountChange : EGameplayTagEventType::NewOrRemoved;
        auto &Event = AbilitySystemComponent->RegisterGameplayTagEvent(Tag, Change);
        if (bBind) Event.AddUObject(this, &ThisClass::HandleCrowdControlTagChanged);
        else Event.RemoveAll(this);
    }
}

void UMythicLifeComponent::HandleCrowdControlTagChanged(const FGameplayTag Tag, int32 NewCount) {
    if (NewCount > 0 && (Tag == GAS_DEBUFF_STUNNED || Tag == GAS_DEBUFF_FROZEN)) {
        if (auto *Player = Cast<AMythicCharacter_Player>(GetOwner())) Player->InterruptWeapon();
        if (auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent); System && System->IsOwnerActorAuthoritative()) {
            if (auto *State = Cast<AMythicPlayerState>(System->GetOwner())) State->GetSkillComponent()->CancelWindows(true);
        }
    }
    if (Tag == GAS_STATE_SPRINTING && AbilitySystemComponent && AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
            const float Threshold = GetDefault<UMythicCombatSettings>()->MovingSpeedThresholdCmPerSec;
            const FVector Velocity = FMythicLifeRules::ResolveEntityVelocity(GetWorld(), GetMassEntity(), GetOwner());
            ASC->SetSprintMovement(NewCount > 0 && Velocity.SizeSquared2D() > FMath::Square(Threshold));
        }
    }
    ReevaluateCrowdControl();
}

void UMythicLifeComponent::HandleStatChanged(const FGameplayAttribute &Stat, float Before, float After) {
    if (Stat == UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute()) ReevaluateCrowdControl();
}

float UMythicLifeComponent::MovementScale(float Multiplier, float Slow, bool bHasted, bool bSprinting) const {
    return MythicCombat::ComposeSpeedScale(Multiplier, bHasted ? Slow * HasteMultiplier : Slow, bSprinting);
}

void UMythicLifeComponent::ReevaluateCrowdControl() {
    if (!AbilitySystemComponent) return;
    const auto *Owner = GetOwner();
    auto *Move = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr;
    const bool bCannotAct = AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DEAD)
        || AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_DOWNED)
        || AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED)
        || AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_FROZEN);
    if (bCannotAct) {
        if (Move && Move->MovementMode != MOVE_None) {
            Move->StopMovementImmediately();
            Move->DisableMovement();
        }
        FMythicLifeRules::ApplyMovementScale(GetWorld(), BoundMassEntity, BoundEntityId, 0.f);
        return;
    }
    if (Move && Move->MovementMode == MOVE_None) Move->SetMovementMode(MOVE_Walking);
    const bool bHasted = AbilitySystemComponent->HasMatchingGameplayTag(GAS_BUFF_HASTE);
    const float Slow = AbilitySystemComponent->HasMatchingGameplayTag(GAS_DEBUFF_SLOWED)
        ? UMythicStatusRegistry::GetControlReductionMultiplier(AbilitySystemComponent, GAS_DEBUFF_SLOWED, 1.f - SlowMultiplier) : 1.f;
    const FGameplayTag SprintTag = GAS_STATE_SPRINTING;
    const bool bSprinting = SprintTag.IsValid() && AbilitySystemComponent->HasMatchingGameplayTag(SprintTag)
        && !AbilitySystemComponent->HasMatchingGameplayTag(GAS_STATE_EXHAUSTED);

    const float SpeedMultiplier = UMythicStatComponent::Read(AbilitySystemComponent,
        UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute(), 1.f);
    const float Scale = MovementScale(SpeedMultiplier, Slow, bHasted, bSprinting);
    if (Move) Move->MaxWalkSpeed = BaseWalkSpeed * Scale;
    FMythicLifeRules::ApplyMovementScale(GetWorld(), BoundMassEntity, BoundEntityId, Scale);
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

FMythicPlayerValuesFragment *UMythicLifeComponent::FindPlayerValues() const {
    if (!PlayerValuesEntity.IsSet()) return nullptr;
    auto *Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld());
    if (!Mass) return nullptr;
    auto &Manager = Mass->GetMutableEntityManager();
    return Manager.IsEntityActive(PlayerValuesEntity) ? Manager.GetFragmentDataPtr<FMythicPlayerValuesFragment>(PlayerValuesEntity) : nullptr;
}

void UMythicLifeComponent::SetPlayerStats(FMythicPlayerValuesFragment *Values) {
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (System && System->VitalOwner.Get() == this) System->SetPlayerStats(Values);
}

void UMythicLifeComponent::ResumeEffects() {
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (System && System->VitalOwner.Get() == this) FMythicVitalSchedule::Resume(*System);
}

FMythicStrainSample &UMythicLifeComponent::EditStrain() {
    if (auto *Values = FindPlayerValues()) return Values->Strain;
    return DetachedStrain;
}

float UMythicLifeComponent::ReadEncounterStrain(double Now) const {
    const auto *Values = FindPlayerValues();
    return (Values ? Values->Strain : DetachedStrain).Read(Now);
}

void UMythicLifeComponent::AddEncounterStrain(float Amount, double Now) {
    if (const auto *Owner = GetOwner(); Owner && Owner->HasAuthority()) EditStrain().Add(Amount, Now);
}

FMassAbilityResourceSample UMythicLifeComponent::GetHealthSample() const {
    if (const auto *Values = FindPlayerValues()) return Values->Health;
    return HealthSample;
}

float UMythicLifeComponent::GetHealth() const {
    const auto Sample = GetHealthSample();
    return Sample.PerSecond != 0.f ? Sample.Read(UMythicClockSubsystem::Now(*GetWorld())) : Sample.Value;
}

float UMythicLifeComponent::GetMaxHealth() const {
    if (!LifeSet || !GetOwner()->HasAuthority()) return HealthSample.Maximum;
    return LifeSet->GetMaxHealth();
}

float UMythicLifeComponent::GetHealthNormalized() const {
    const float Maximum = GetMaxHealth();
    return Maximum > 0.f ? GetHealth() / Maximum : 0.f;
}

bool UMythicLifeComponent::CommitHealth(float Value, const FGameplayEffectContextHandle &Context) {
    if (!LifeSet || !AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || !FMath::IsFinite(Value)) return false;
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (System && System->VitalOwner.Get() == this) {
        System->RefreshVital(EMythicVital::Health, true, {}, Value, Context);
    } else {
        const float Maximum = GetMaxHealth();
        PublishHealth({0., FMath::Clamp(Value, 0.f, Maximum), 0.f, Maximum}, Context);
    }
    return true;
}

void UMythicLifeComponent::PublishHealth(const FMassAbilityResourceSample &Sample, const FGameplayEffectContextHandle &Context) {
    if (auto *Values = FindPlayerValues()) Values->Health = Sample;
    if (HealthSample == Sample) return;
    const auto Previous = HealthSample;
    HealthSample = Sample;
    if (SkillPayment && SkillPayment->HealthEvent && SkillPayment->HealthEvent->ContextHandle.Get() == Context.Get()) {
        SkillPayment->HealthBefore = Previous;
        return;
    }
    NotifyHealth(Previous, Context);
}

void UMythicLifeComponent::OnRep_HealthSample(const FMassAbilityResourceSample &Previous) {
    if (auto *Values = FindPlayerValues()) Values->Health = HealthSample;
    if (LifeSet) NotifyHealth(Previous, {});
}

void UMythicLifeComponent::NotifyHealth(const FMassAbilityResourceSample &Previous, const FGameplayEffectContextHandle &Context) {
    const double Now = Previous.PerSecond != 0.f || HealthSample.PerSecond != 0.f ? UMythicClockSubsystem::Now(*GetWorld()) : 0.;
    const float Before = Previous.Read(Now);
    const float After = HealthSample.Read(Now);
    // The projected values can match exactly when a recovery deadline changes a low-health tag.
    RefreshHealthBands(After);
    if (LifeSet) LifeSet->OnHealthSampleChanged.Broadcast(Before, After);
    if (Before != After) OnHealthChanged.Broadcast(After, Before, Context);
    if (auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) System->OnVitalRateChanged.Broadcast();
}

FMassAbilityResourceSample UMythicLifeComponent::GetShieldSample() const {
    if (const auto *Values = FindPlayerValues()) return Values->Shield;
    return Shield;
}

bool UMythicLifeComponent::CommitShield(float Value, const FGameplayEffectContextHandle &Context) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || !FMath::IsFinite(Value)) return false;
    if (auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent); System && System->VitalOwner.Get() == this) {
        System->RefreshVital(EMythicVital::Shield, true, {}, Value, Context);
    } else {
        const auto *Defense = AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>();
        if (!Defense) return false;
        const float Maximum = Defense->GetMaxShield();
        PublishShield({0., FMath::Clamp(Value, 0.f, Maximum), 0.f, Maximum}, Context);
    }
    return true;
}

void UMythicLifeComponent::PublishShield(const FMassAbilityResourceSample &Sample, const FGameplayEffectContextHandle &Context) {
    if (auto *Values = FindPlayerValues()) Values->Shield = Sample;
    if (Shield == Sample) return;
    const float Before = Shield.PerSecond == 0.f ? Shield.Value : Shield.Read(UMythicClockSubsystem::Now(*GetWorld()));
    Shield = Sample;
    if (auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
        if (Before > Sample.Value) System->SettleShieldLoss(Before, Sample.Value, Context);
        System->OnVitalRateChanged.Broadcast();
    }
}

const FMythicStatusMeters &UMythicLifeComponent::GetStatusMeters() const {
    if (const auto *Values = FindPlayerValues()) return Values->Meters;
    return Meters;
}

void UMythicLifeComponent::ReadTimedControl(FGameplayTag StateTag, FMythicControlMagnitudes &Out) const {
    for (const auto &Entry : TimedTags) {
        if (Entry.Tag.MatchesTag(StateTag)) Out.AddFactor(Out.bBonus ? Entry.Bonus : Entry.Reduction);
    }
}

void UMythicLifeComponent::ChangeTimedTags(const FGameplayTagContainer &Tags, int32 Delta,
        const FMythicVitalSchedule &Schedule, const FGameplayEffectSpec *Spec) {
    const auto *Amount = Spec ? Spec->SetByCallerTagMagnitudes.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE) : nullptr;
    for (const auto Tag : Tags) {
        int32 Index = TimedTags.IndexOfByKey(Tag);
        if (Index == INDEX_NONE) {
            check(Delta > 0);
            Index = TimedTags.Add({Tag});
        }
        auto &Entry = TimedTags[Index];
        Entry.Sources += Delta;
        if (!Entry.Sources) {
            TimedTags.RemoveAtSwap(Index, 1, EAllowShrinking::No);
            continue;
        }
        if (!Amount && Entry.Reduction < 0.f) continue;
        const auto &Settings = *GetDefault<UMythicCombatSettings>();
        FMythicControlMagnitudes Reduction{false, Settings.MaxControlReduction, Settings.MinControlMultiplier};
        FMythicControlMagnitudes Bonus{true, Settings.MaxControlReduction, Settings.MinControlMultiplier};
        if (Delta > 0) {
            Reduction.AddFactor(Entry.Reduction);
            Bonus.AddFactor(Entry.Bonus);
            if (Amount) {
                Reduction.Add(*Amount);
                Bonus.Add(*Amount);
            }
        } else if (AbilitySystemComponent) {
            // A zero factor cannot be divided out. Fold the remaining groups in application order.
            Schedule.VisitStatuses(*AbilitySystemComponent, [&](const FMythicTimedStatus &Group) {
                const auto &Active = *Group.Spec.Data;
                if (Group.bInhibited || !Active.Def->GetGrantedTags().HasTagExact(Tag)) return;
                const float Strength = Active.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, -1.f);
                Reduction.Add(Strength);
                Bonus.Add(Strength);
            });
        }
        Entry.Reduction = Reduction.bAuthored ? Reduction.Combined : -1.f;
        Entry.Bonus = Bonus.bAuthored ? Bonus.Combined : -1.f;
    }
    if (!Delta && Tags.HasTag(GAS_DEBUFF_SLOWED)) ReevaluateCrowdControl();
}

void UMythicLifeComponent::OnRep_TimedTags() {
    SyncTimedTags(TimedTags);
}

void UMythicLifeComponent::SyncTimedTags(TConstArrayView<FMythicTimedTag> Desired) {
    auto *System = AbilitySystemComponent.Get();
    if (!System) return;
    for (int32 I = AppliedTimedTags.Num() - 1; I >= 0; --I) {
        const auto Previous = AppliedTimedTags[I];
        const auto *New = Desired.FindByKey(Previous.Tag);
        const int32 Remaining = New ? New->Sources : 0;
        if (Remaining >= Previous.Sources) continue;
        if (Remaining) AppliedTimedTags[I].Sources = Remaining;
        else AppliedTimedTags.RemoveAtSwap(I, 1, EAllowShrinking::No);
        System->RemoveLooseGameplayTag(Previous.Tag, Previous.Sources - Remaining);
        if (AbilitySystemComponent != System) return;
    }
    for (const auto &Entry : Desired) {
        auto *Applied = AppliedTimedTags.FindByKey(Entry.Tag);
        const int32 Added = Entry.Sources - (Applied ? Applied->Sources : 0);
        const bool bRefresh = Applied && !Added && Applied->Reduction != Entry.Reduction && Entry.Tag.MatchesTag(GAS_DEBUFF_SLOWED);
        if (Applied) *Applied = Entry;
        else AppliedTimedTags.Add(Entry);
        if (Added > 0) System->AddLooseGameplayTag(Entry.Tag, Added);
        else if (bRefresh) ReevaluateCrowdControl();
        if (AbilitySystemComponent != System) return;
    }
}

void UMythicLifeComponent::PublishMeters(const FMythicStatusMeters &Sample) {
    if (auto *Values = FindPlayerValues()) Values->Meters = Sample;
    Meters = Sample;
    OnRep_Meters();
}

void UMythicLifeComponent::OnRep_Meters() {
    if (const auto *Defense = AbilitySystemComponent ? AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>() : nullptr) {
        if (Defense->BoundLife.Get() == this) Defense->OnBuildupChanged.Broadcast();
    }
}

const FMythicSurvivalValues &UMythicLifeComponent::GetSurvivalValues() const {
    if (const auto *Values = FindPlayerValues()) return Values->Survival;
    return Survival;
}

void UMythicLifeComponent::PublishSurvival(const FMythicSurvivalValues &Sample) {
    if (auto *Values = FindPlayerValues()) Values->Survival = Sample;
    if (Survival == Sample) return;
    Survival = Sample;
    OnRep_OwnerVitals();
}

bool UMythicLifeComponent::TrySpendHealth(float Fraction, const UObject *Ability, bool bCommit) {
    auto *System = AbilitySystemComponent.Get();
    const auto *Origin = UMythicCombatSettings::Get().DamageOrigins.Find(GAS_HIT_SELF);
    if (!Origin || !System || !LifeSet || LifeSet->HealthBody.Get() != this || System->GetAvatarActor() != GetOwner()) return false;
    const float Cost = GetMaxHealth() * Fraction;
    const float Before = GetHealth();
    float After = Before;
    if (!FMythicTargetDamageRules{*Origin}.SpendHealth(Cost, After)) return false;
    if (!bCommit) return true;
    if (!System->IsOwnerActorAuthoritative()) return false;

    TOptional<FScopedSkillPayment> Local;
    if (!SkillPayment || SkillPayment->HealthEvent) Local.Emplace(*this);
    auto Handle = System->MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    auto &Event = SkillPayment->HealthEvent.Emplace();
    Event.ContextHandle = MoveTemp(Handle);
    Event.EventMagnitude = Cost;
    if (const auto *GameplayAbility = Cast<UGameplayAbility>(Ability)) Event.ContextHandle.SetAbility(GameplayAbility);
    else if (Ability) Event.ContextHandle.AddSourceObject(Ability);
    Context->DamageOrigin = GAS_HIT_SELF;
    Context->ResolvedDamage.bAccepted = true;
    Context->ResolvedDamage.Attempted = Cost;
    Event.Instigator = Event.ContextHandle.GetOriginalInstigator();
    Event.Target = GetOwner();
    Event.InstigatorTags = Event.TargetTags = System->GetOwnedGameplayTags();
    UMythicAttributeSet_Life::AppendHitTags(Event.ContextHandle, Event.InstigatorTags);

    SkillPayment->PaidFrom = Before;
    SkillPayment->HealthLost = Before - After;
    if (CommitHealth(After, Event.ContextHandle)) return true;
    SkillPayment->HealthEvent.Reset();
    return false;
}

bool UMythicLifeComponent::ReceiveHealing(FGameplayEventData &Event) {
    if (!LifeSet || LifeSet->HealthBody.Get() != this || !AbilitySystemComponent
        || !AbilitySystemComponent->IsOwnerActorAuthoritative() || Event.Target != GetOwner()) return false;
    LifeSet->ReceiveHealing(Event);
    return true;
}

bool UMythicLifeComponent::AdjustNeeds(const FMythicNeedLevels &Change) {
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (!System || !System->IsOwnerActorAuthoritative() || System->VitalOwner.Get() != this) return false;
    System->SettleDueCondition();
    FMythicNeedLevels Levels;
    if (System->VitalOwner.Get() != this || !GetSurvivalValues().Adjust(UMythicClockSubsystem::Now(*GetWorld()), Change, Levels)) return false;
    return System->UpdateNeeds(Levels, Change.Nourishment != 0.f || Change.Hydration != 0.f, Change.Warmth != 0.f || Change.Wetness != 0.f);
}

bool UMythicLifeComponent::CommitNeeds(const FMythicNeedLevels &Levels) {
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (!System || !System->IsOwnerActorAuthoritative() || System->VitalOwner.Get() != this) return false;
    return System->UpdateNeeds(Levels, true, true);
}

FMassAbilityResourceSample UMythicLifeComponent::GetStaminaSample() const {
    if (const auto *Values = FindPlayerValues()) return Values->Stamina;
    return Stamina;
}

float UMythicLifeComponent::GetCurrentStamina() const {
    const auto Sample = GetStaminaSample();
    return Sample.PerSecond != 0.f ? Sample.Read(UMythicClockSubsystem::Now(*GetWorld())) : Sample.Value;
}

void UMythicLifeComponent::OnRep_OwnerVitals() {
    if (auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) System->OnVitalRateChanged.Broadcast();
}

UMythicLifeComponent::FScopedSkillPayment::FScopedSkillPayment(UMythicLifeComponent &Owner)
    : Life(Owner), Outer(Owner.SkillPayment), StaminaBefore(Owner.Stamina) {
    Life.SkillPayment = this;
}

UMythicLifeComponent::FScopedSkillPayment::~FScopedSkillPayment() {
    Life.SkillPayment = Outer;
    if (!HealthEvent) {
        if (!Outer && !(StaminaBefore == Life.Stamina)) Life.OnRep_OwnerVitals();
        return;
    }
    auto &Event = HealthEvent.GetValue();
    auto *System = Event.ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
    auto *Recipient = Life.LifeSet.Get();
    if (!Recipient || !System || System != Life.AbilitySystemComponent || System->GetAvatarActor() != Event.Target) return;
    Life.NotifyHealth(HealthBefore, Event.ContextHandle);
    if (Life.LifeSet == Recipient && System->GetAvatarActor() == Event.Target) {
        Recipient->SettleDamage(Event, PaidFrom, Event.EventMagnitude, HealthLost, false, nullptr);
    }
}

void UMythicLifeComponent::PublishStamina(const FMassAbilityResourceSample &Sample) {
    if (auto *Values = FindPlayerValues()) Values->Stamina = Sample;
    if (Stamina == Sample) return;
    Stamina = Sample;
    if (!SkillPayment) OnRep_OwnerVitals();
}

bool UMythicLifeComponent::CommitStamina(float Value) {
    auto *System = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent);
    if (!System || !System->IsOwnerActorAuthoritative() || System->VitalOwner.Get() != this || !FMath::IsFinite(Value)) return false;
    System->RefreshVital(EMythicVital::Stamina, true, {}, Value);
    return true;
}

bool UMythicLifeComponent::CanSpendStamina(float Cost) const {
    FStaminaPayment Payment;
    return Cost == 0.f || QuoteStamina(*this, AbilitySystemComponent, Cost, Payment);
}

double UMythicLifeComponent::SecondsUntilStaminaCostChanges(float Cost) const {
    if (!AbilitySystemComponent || !AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>()) return 0.;
    const float Reduction = UMythicStatComponent::Read(AbilitySystemComponent,
        UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute());
    const float Required = FMythicLifeRules::EffectiveStaminaCost(Cost, Reduction);
    return GetStaminaSample().SecondsUntilAffordabilityChanges(UMythicClockSubsystem::Now(*GetWorld()), Required);
}

float UMythicLifeComponent::EffectiveCooldownReduction(const UAbilitySystemComponent *System) {
    const float Limit = UMythicStatComponent::Read(System, UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute());
    const float Reduction = UMythicStatComponent::Read(System, UMythicAttributeSet_Utility::GetCooldownReductionAttribute());
    return FMath::Clamp(Reduction, 0.f, FMath::Clamp(Limit, 0.f, 1.f));
}

bool UMythicLifeComponent::TrySpendStamina(float Cost) {
    float Paid = 0.f;
    return PayStamina(Cost, Paid);
}

bool UMythicLifeComponent::PayStamina(float Cost, float &TotalPaid) {
    if (Cost == 0.f) return true;
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) return false;
    FStaminaPayment Payment;
    if (!QuoteStamina(*this, AbilitySystemComponent, Cost, Payment)) return false;
    const float Previous = TotalPaid;
    TotalPaid += Payment.Spent;
    if (Payment.Spent == 0.f || CommitStamina(Payment.After)) return true;
    TotalPaid = Previous;
    return false;
}

bool UMythicLifeComponent::AdjustStamina(float Delta) {
    auto *System = AbilitySystemComponent.Get();
    if (!System || !System->IsOwnerActorAuthoritative() || IsDead() || IsDowned()) return false;
    const auto Sample = GetStaminaSample();
    const float Current = Sample.Read(UMythicClockSubsystem::Now(*GetWorld()));
    UE::MassAbilities::FResourceBalance Balance{Current};
    if (!Balance.Adjust(Delta, Sample.Maximum)) return false;
    return Balance.Value == Current || CommitStamina(Balance.Value);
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
    if (!World || !Clock || !Owner || !Owner->HasAuthority() || !bPlayerControlled) {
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
    auto *Owner = GetOwner();
    FVector Location;
    if (!Owner || !FMythicLifeRules::ResolveEntityLocation(GetWorld(), GetMassEntity(), Owner, Location)) return;
    const auto *Move = Owner->FindComponentByClass<UCharacterMovementComponent>();
    SampleMovement(Location, FMythicLifeRules::ResolveEntityVelocity(GetWorld(), GetMassEntity(), Owner), Move && Move->IsFalling());
}

void UMythicLifeComponent::SampleMovement(const FVector &Location, const FVector &Velocity, bool bFalling) {
    if (!AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative() || IsDead()) return;
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    FVector Delta = bHasSampledLocation ? Location - LastSampledLocation : FVector::ZeroVector;
    LastSampledLocation = Location;
    bHasSampledLocation = true;

    LatchFallState(bFalling, static_cast<float>(Location.Z));
    if (bFalling) {
        // A fall is not travel; only the ground covered under the arc counts.
        Delta.Z = 0.0;
        OnFallDepthSampled.Broadcast(GetFallDepthMetres());
    }

    const float Threshold = FMath::Max(0.0f, Settings->MovingSpeedThresholdCmPerSec);
    const bool bTravelling = Velocity.SizeSquared2D() > FMath::Square(Threshold);
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilitySystemComponent)) {
        ASC->SetSprintMovement(bTravelling && ASC->HasMatchingGameplayTag(GAS_STATE_SPRINTING));
    }
    if (bTravelling) {
        const float Step = static_cast<float>(Delta.Size());
        const bool bResumed = bStillBeganRaised;
        SecondsStill = 0.0f;
        bStillBeganRaised = false;
        DistanceSinceStill += Step;
        if (!bMovingTagActive) {
            bMovingTagActive = true;
            SetReplicatedStateTag(AbilitySystemComponent, GAS_STATE_MOVING, true);
        } else if (bResumed) {
            OnMovementGrace.Broadcast(EMythicMovementGrace::Interrupted);
        }
        RaiseMovedEvent(Step);
        return;
    }

    SecondsStill += FMath::Max(0.0f, Settings->MovementSampleIntervalSeconds);
    if (!bStillBeganRaised) {
        bStillBeganRaised = true;
        OnMovementGrace.Broadcast(EMythicMovementGrace::Began);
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
    auto *Clock = CombatTagDuration > 0.f ? UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld()) : nullptr;
    const double Until = Clock ? Clock->GetWorldTime() + CombatTagDuration : 0.;
    // An area attack can hit many targets at the same Clock instant.
    if (CombatTagDeadlineHandle && LifeState.InCombatUntil == Until) return;
    UMythicClockSubsystem::CancelHandle(GetWorld(), CombatTagDeadlineHandle);
    LifeState.InCombatUntil = Until;
    if (Clock) {
        CombatTagDeadlineHandle = Clock->ScheduleAt(Until, FSimpleDelegate::CreateUObject(this, &ThisClass::ClearInCombat));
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

void UMythicLifeComponent::RefreshHealthBands() const {
    RefreshHealthBands(GetHealth());
}

void UMythicLifeComponent::RefreshHealthBands(float Current) const {
    if (!LifeSet || !AbilitySystemComponent || !AbilitySystemComponent->IsOwnerActorAuthoritative()) {
        return;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings || !Settings->HealthBands.IsConfigured()) {
        return;
    }
    const float Fraction = FMythicHealthBandRules::FractionOf(Current, LifeSet->GetMaxHealth());
    FGameplayTagContainer Active;
    FMythicHealthBandRules::ResolveBands(Settings->HealthBands.Bands, Fraction, Active);

    for (const FMythicHealthBand &Band : Settings->HealthBands.Bands) {
        if (Band.Tag.IsValid()) {
            SetReplicatedStateTag(AbilitySystemComponent, Band.Tag, Active.HasTagExact(Band.Tag));
        }
    }
}
