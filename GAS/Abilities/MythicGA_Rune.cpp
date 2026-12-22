#include "GAS/Abilities/MythicGA_Rune.h"

#include "AbilitySystemComponent.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"

#include "GAS/Abilities/MythicAbilityCost_Stamina.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "GAS/Abilities/MythicSkillActions.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Mythic.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Progression/Runes/MythicTags_Rune.h"
#include "Rewards/LootScaling.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatDefinition.h"

namespace {
const FName RuneRowElementName(TEXT("RuneRow"));
}

UMythicGA_Rune::UMythicGA_Rune(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) {
    ActivationPolicy = EMythicAbilityActivationPolicy::OnSpawn;
    // A rune rewrites a rule of the game, so it resolves on the server only and is never predicted.
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
}

void UMythicGA_Rune::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                     const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) {
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    UAbilitySystemComponent *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
    if (!ASC || !ActorInfo->IsNetAuthority()) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    // Being downed and dying both CancelAllAbilities. A rune that ended there would switch off until respawn,
    // and a cheat-death rune would never hear the blow it exists for.
    SetCanBeCanceled(false);

    Definition = Cast<UMythicRuneDefinition>(GetCurrentSourceObject());
    RuneComponent = ResolveRuneComponent();

    const FGameplayTag Listened[] = {GAS_EVENT_DEATH_PRE, GAS_EVENT_DMG_PRE, GAS_EVENT_DMG_DELIVERED, GAS_EVENT_DMG_RECEIVED,
                                     GAS_EVENT_KILL, GAS_EVENT_MOVED, GAS_EVENT_ITEM_ACQUIRED, GAS_EVENT_ITEM_USED,
                                     GAS_EVENT_CURRENCY_SPENT, GAS_EVENT_HARVEST_STRUCK};
    const bool bReadsHit = GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGA_Rune, OnRuneOutgoingHit))
        || GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UMythicGA_Rune, OnRuneEvent));
    for (const FGameplayTag &EventTag : Listened) {
        if (EventTag == GAS_EVENT_DMG_PRE && !bReadsHit) continue;
        const FDelegateHandle Bound = ASC->GenericGameplayEventCallbacks.FindOrAdd(EventTag).AddUObject(
            this, &UMythicGA_Rune::HandleRuneGameplayEvent, EventTag);
        BoundEvents.Add(EventTag, Bound);
    }
    MovingTagHandle = ASC->RegisterGameplayTagEvent(GAS_STATE_MOVING, EGameplayTagEventType::NewOrRemoved)
                          .AddUObject(this, &UMythicGA_Rune::HandleMovingTagChanged);
    AbilityActivatedHandle = ASC->AbilityActivatedCallbacks.AddUObject(this, &UMythicGA_Rune::HandleAbilityActivated);
    AbilityEndedHandle = ASC->OnAbilityEnded.AddUObject(this, &UMythicGA_Rune::HandleAbilityEnded);
    if (auto* MythicASC=Cast<UMythicAbilitySystemComponent>(ASC)) {
        MythicASC->OnAbilityMovementStarted.AddUObject(this, &UMythicGA_Rune::HandleMovementStarted);
        MythicASC->OnAbilityMovementEnded.AddUObject(this, &UMythicGA_Rune::NotifyRuneSkillDashEnded);
    }
    BindAvatar(ActorInfo->AvatarActor.Get());
    BindLootManager();
    bRuneBound = true;

    if (Definition && ActorInfo->OwnerActor.IsValid()) {
        Skills = ActorInfo->OwnerActor->FindComponentByClass<UMythicSkillComponent>();
        if (Skills.IsValid()) WatchCooldown(Skills->GetSourceCooldown(FSoftObjectPath(Definition)));
    }
    if (bRuneBound) OnRuneActivated();
}

void UMythicGA_Rune::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) {
    if (bRuneBound) {
        bRuneBound = false;
        if (Expiry.IsValid()) {
            if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->SkillActions()->Stop(*this);
        }
        Skills.Reset();
        OnRuneRemoved();

        if (IsRuneGuardActive()) FinishRuneGuard(false, false);

        UnbindAll(ActorInfo);
        while (!HeldBonuses.IsEmpty()) ClearRuneBonus(HeldBonuses.CreateConstIterator().Key());
        CueLastPlayedSeconds.Empty();

        // Tags the rune still holds would outlive its socket; the pipeline that reads them cannot know it left.
        if (UAbilitySystemComponent *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr) {
            for (const FGameplayTag &Held : HeldStateTags) {
                UMythicLifeComponent::SetReplicatedStateTag(ASC, Held, false);
            }
        }
        HeldStateTags.Reset();

        SetRuneHudState(EMythicRuneHudState::Hidden);
    }

    Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMythicGA_Rune::OnAvatarSet(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) {
    Super::OnAvatarSet(ActorInfo, Spec);

    // The instance lives on the player state and outlives the pawn; each new pawn needs its seams bound again.
    if (bRuneBound) {
        BindAvatar(ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr);
    }
}

// ---- Native seams ----

void UMythicGA_Rune::NotifyRunePreDeath(const FGameplayEventData &Payload) {
    OnRunePreDeath(Payload);
}

void UMythicGA_Rune::NotifyRuneKill(const FGameplayEventData &Payload) {
    OnRuneKill(Payload);
}

void UMythicGA_Rune::NotifyRuneLanded(float ImpactSpeed, float FallDamage, bool bPrevented) {
    OnRuneLanded(ImpactSpeed, FallDamage, bPrevented);
}

void UMythicGA_Rune::NotifyRuneFallBegan() {
    OnRuneFallBegan();
}

void UMythicGA_Rune::NotifyRuneFallDepth(float Metres) {
    OnRuneFallDepth(Metres);
}

void UMythicGA_Rune::NotifyRuneStillBegan() {
    OnRuneStillBegan();
}

void UMythicGA_Rune::HandleMovementStarted(const FMythicMovementStart &Event) {
    TGuardValue<const FMythicMovementStart *> Current(MovementStart, &Event);
    NotifyRuneSkillDashStarted(Event.Skill, Event.Origin);
}

void UMythicGA_Rune::NotifyRuneSkillDashStarted(UObject *Skill, const FVector &StartLocation) {
    MovingSkill.Emplace(Skill);
    OnRuneSkillDashStarted(Skill, StartLocation);
}

void UMythicGA_Rune::NotifyRuneSkillDashEnded(UObject *Skill, const FVector &EndLocation) {
    if (!MovingSkill.IsSet() || MovingSkill.GetValue() != FObjectKey(Skill)) return;
    MovingSkill.Reset();
    OnRuneSkillDashEnded(Skill, EndLocation);
}

void UMythicGA_Rune::NotifyRuneGuardEnded() {
    OnRuneGuardEnded();
}

void UMythicGA_Rune::NotifyRunePreLootRoll(APlayerController *CreditedTo) {
    OnRunePreLootRoll(CreditedTo);
}

// ---- Handlers ----

void UMythicGA_Rune::HandleRuneGameplayEvent(const FGameplayEventData *Payload, FGameplayTag EventTag) {
    if (!IsRuneAuthority()) {
        return;
    }
    const FGameplayEventData Empty;
    const FGameplayEventData &Data = Payload ? *Payload : Empty;
    TGuardValue<const FGameplayEventData *> DuringEvent(CurrentEvent, Payload);

    if (EventTag == GAS_EVENT_DEATH_PRE.GetTag()) {
        TGuardValue<bool> PreDeathScope(bInPreDeath, true);
        NotifyRunePreDeath(Data);
    }
    else if (EventTag == GAS_EVENT_DMG_PRE.GetTag()) {
        OnRuneOutgoingHit(Data);
    }
    else if (EventTag == GAS_EVENT_MOVED.GetTag()) {
        OnRuneDistance(Data.EventMagnitude);
    }
    else if (EventTag == GAS_EVENT_KILL.GetTag()) {
        NotifyRuneKill(Data);
    }
    else if (EventTag == GAS_EVENT_HARVEST_STRUCK.GetTag() && Data.InstigatorTags.HasTag(HARVEST_FELLED)) {
        const UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
        if (ASC && ASC->HasMatchingGameplayTag(RUNE_RULE_FELLEDISKILL)) {
            NotifyRuneKill(Data);
        }
    }
    OnRuneEvent(EventTag, Data);
}

void UMythicGA_Rune::WatchRuneState(FGameplayTag State) {
    if (!bRuneBound || !State.IsValid() || !IsRuneAuthority()) return;
    auto *System = GetAbilitySystemComponentFromActorInfo();
    if (!System || StateWatches.ContainsByPredicate([State](const auto &Watch) { return Watch.Key == State; })) return;
    auto &Changed = System->RegisterGameplayTagEvent(State, EGameplayTagEventType::NewOrRemoved);
    StateWatches.Emplace(State, Changed.AddUObject(this, &UMythicGA_Rune::HandleRuneState));
    HandleRuneState(State, System->GetTagCount(State));
}

void UMythicGA_Rune::HandleRuneState(FGameplayTag State, int32 Count) {
    if (!bRuneBound) return;
    if (Count > 0) OnRuneStateGained(State);
    else OnRuneStateLost(State);
}

void UMythicGA_Rune::HandleMovingTagChanged(const FGameplayTag Tag, int32 NewCount) {
    if (!IsRuneAuthority()) {
        return;
    }
    if (NewCount > 0) {
        OnRuneStartedMoving();
    }
    else {
        OnRuneStoppedMoving();
    }
}

void UMythicGA_Rune::HandleCooldownEnded() {
    if (!bRuneBound) return;
    SetRuneHudState(EMythicRuneHudState::Hidden);
    if (bRuneBound && !Expiry.IsValid()) OnRuneCooldownEnded();
}

void UMythicGA_Rune::HandleFallDamageResolved(float ImpactSpeed, float Damage, bool bPrevented) {
    if (IsRuneAuthority()) {
        NotifyRuneLanded(ImpactSpeed, Damage, bPrevented);
    }
}

void UMythicGA_Rune::HandleMovementGrace(EMythicMovementGrace Phase) {
    if (!IsRuneAuthority()) return;
    if (Phase == EMythicMovementGrace::Began) {
        NotifyRuneStillBegan();
    } else {
        OnRuneStartedMoving();
    }
}

void UMythicGA_Rune::HandleFallDepthSampled(float Metres) {
    if (IsRuneAuthority()) {
        NotifyRuneFallDepth(Metres);
    }
}

void UMythicGA_Rune::HandleMovementModeChanged(EMovementMode PrevMovementMode, uint8 PreviousCustomMode) {
    if (!IsRuneAuthority() || PrevMovementMode == MOVE_Falling) {
        return;
    }
    const AMythicCharacter *Character = BoundCharacter.Get();
    const UCharacterMovementComponent *Move = Character ? Character->GetCharacterMovement() : nullptr;
    if (Move && Move->MovementMode == MOVE_Falling) {
        NotifyRuneFallBegan();
    }
}

void UMythicGA_Rune::HandleAbilityActivated(UGameplayAbility *Ability) {
    UMythicGA_Skill *Skill = Cast<UMythicGA_Skill>(Ability);
    if (!Skill || Skill->Movement == EMythicSkillMovement::None || !IsRuneAuthority()) {
        return;
    }
    const AActor *Avatar = GetAvatarActorFromActorInfo();
    NotifyRuneSkillDashStarted(Skill, Avatar ? Avatar->GetActorLocation() : FVector::ZeroVector);
}

void UMythicGA_Rune::HandleAbilityEnded(const FAbilityEndedData &Data) {
    UMythicGA_Skill *Skill = Cast<UMythicGA_Skill>(Data.AbilityThatEnded);
    if (!Skill || Skill->Movement == EMythicSkillMovement::None || !IsRuneAuthority()) {
        return;
    }
    const AActor *Avatar = GetAvatarActorFromActorInfo();
    NotifyRuneSkillDashEnded(Skill, Avatar ? Avatar->GetActorLocation() : FVector::ZeroVector);
}

void UMythicGA_Rune::HandlePreLootRoll(APlayerController *CreditedTo, FLootTierBonus &Bonus) {
    if (!IsRuneAuthority()) {
        return;
    }
    // Scoped both ways: whatever the graph does with the call, nothing may reach the roll's stack frame after it.
    TGuardValue<FLootTierBonus *> BonusScope(PendingLootBonus, &Bonus);
    TGuardValue<APlayerController *> CreditScope(PendingLootController, CreditedTo);
    NotifyRunePreLootRoll(CreditedTo);
}

// ---- Binding ----

void UMythicGA_Rune::BindAvatar(AActor *Avatar) {
    AMythicCharacter *Character = Cast<AMythicCharacter>(Avatar);
    UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    if (Character == BoundCharacter.Get() && Life == BoundLife.Get()) {
        return;
    }
    UnbindAvatar();
    if (Character) {
        FallResolvedHandle = Character->OnFallDamageResolved.AddUObject(this, &UMythicGA_Rune::HandleFallDamageResolved);
        Character->OnMythicMovementModeChange.AddUniqueDynamic(this, &UMythicGA_Rune::HandleMovementModeChanged);
    }
    if (Life) {
        MovementGraceHandle = Life->OnMovementGrace.AddUObject(this, &UMythicGA_Rune::HandleMovementGrace);
        FallDepthHandle = Life->OnFallDepthSampled.AddUObject(this, &UMythicGA_Rune::HandleFallDepthSampled);
    }
    BoundCharacter = Character;
    BoundLife = Life;
}

void UMythicGA_Rune::UnbindAvatar() {
    MovingSkill.Reset();
    if (AMythicCharacter *Character = BoundCharacter.Get()) {
        Character->OnFallDamageResolved.Remove(FallResolvedHandle);
        Character->OnMythicMovementModeChange.RemoveDynamic(this, &UMythicGA_Rune::HandleMovementModeChanged);
    }
    if (UMythicLifeComponent *Life = BoundLife.Get()) {
        Life->OnMovementGrace.Remove(MovementGraceHandle);
        Life->OnFallDepthSampled.Remove(FallDepthHandle);
    }
    FallResolvedHandle.Reset();
    MovementGraceHandle.Reset();
    FallDepthHandle.Reset();
    BoundCharacter.Reset();
    BoundLife.Reset();
}

void UMythicGA_Rune::BindLootManager() {
    UMythicLootManagerSubsystem *LootManager = ResolveLootManager();
    if (!LootManager) {
        return;
    }
    BoundLootManager = LootManager;
    PreLootRollHandle = LootManager->OnPreLootRoll.AddUObject(this, &UMythicGA_Rune::HandlePreLootRoll);
}

void UMythicGA_Rune::UnbindLootManager() {
    if (UMythicLootManagerSubsystem *LootManager = BoundLootManager.Get()) {
        LootManager->OnPreLootRoll.Remove(PreLootRollHandle);
    }
    BoundLootManager.Reset();
    PreLootRollHandle.Reset();
}

void UMythicGA_Rune::UnbindAll(const FGameplayAbilityActorInfo *ActorInfo) {
    if (UAbilitySystemComponent *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr) {
        for (const TPair<FGameplayTag, FDelegateHandle> &Bound : BoundEvents) {
            if (FGameplayEventMulticastDelegate *Delegate = ASC->GenericGameplayEventCallbacks.Find(Bound.Key)) {
                Delegate->Remove(Bound.Value);
            }
        }
        for (const auto &Watch : StateWatches) {
            ASC->UnregisterGameplayTagEvent(Watch.Value, Watch.Key, EGameplayTagEventType::NewOrRemoved);
        }
        if (MovingTagHandle.IsValid()) {
            ASC->UnregisterGameplayTagEvent(MovingTagHandle, GAS_STATE_MOVING, EGameplayTagEventType::NewOrRemoved);
        }
        ASC->AbilityActivatedCallbacks.Remove(AbilityActivatedHandle);
        ASC->OnAbilityEnded.Remove(AbilityEndedHandle);
        if (auto* MythicASC=Cast<UMythicAbilitySystemComponent>(ASC)) {
            MythicASC->OnAbilityMovementStarted.RemoveAll(this);
            MythicASC->OnAbilityMovementEnded.RemoveAll(this);
        }
    }
    BoundEvents.Empty();
    StateWatches.Reset();
    MovingTagHandle.Reset();
    AbilityActivatedHandle.Reset();
    AbilityEndedHandle.Reset();
    UnbindAvatar();
    UnbindLootManager();
}

// ---- Resolution ----

bool UMythicGA_Rune::IsRuneAuthority() const {
    const FGameplayAbilityActorInfo *Info = GetCurrentActorInfo();
    return Info && Info->IsNetAuthority();
}

UMythicRuneComponent *UMythicGA_Rune::ResolveRuneComponent() const {
    if (const AActor *Owner = GetOwningActorFromActorInfo()) {
        if (UMythicRuneComponent *Runes = Owner->FindComponentByClass<UMythicRuneComponent>()) {
            return Runes;
        }
    }
    const AActor *Avatar = GetAvatarActorFromActorInfo();
    return Avatar ? Avatar->FindComponentByClass<UMythicRuneComponent>() : nullptr;
}

UMythicLifeComponent *UMythicGA_Rune::ResolveLifeComponent() const {
    return UMythicLifeComponent::FindHealthComponent(GetAvatarActorFromActorInfo());
}

AMythicPlayerController *UMythicGA_Rune::ResolvePlayerController() const {
    if (AMythicPlayerController *PC = GetMythicPlayerControllerFromActorInfo()) {
        return PC;
    }
    const APawn *Pawn = Cast<APawn>(GetAvatarActorFromActorInfo());
    return Pawn ? Cast<AMythicPlayerController>(Pawn->GetController()) : nullptr;
}

UMythicLootManagerSubsystem *UMythicGA_Rune::ResolveLootManager() const {
    const UWorld *World = GetWorld();
    return UWorld::GetSubsystem<UMythicLootManagerSubsystem>(World);
}

UMythicStatLedgerComponent *UMythicGA_Rune::ResolveStatLedger() const {
    if (const AActor *Owner = GetOwningActorFromActorInfo()) {
        if (UMythicStatLedgerComponent *Ledger = Owner->FindComponentByClass<UMythicStatLedgerComponent>()) {
            return Ledger;
        }
    }
    const AMythicPlayerController *PC = ResolvePlayerController();
    const AMythicPlayerState *PlayerState = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PlayerState ? PlayerState->GetStatLedgerComponent() : nullptr;
}

// ---- Verbs ----

bool UMythicGA_Rune::PreventDeath(float RestoreHealthFraction) {
    if (!bInPreDeath) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s called PreventDeath outside OnRunePreDeath; nothing was prevented"), *GetName());
        return false;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!ASC || !IsRuneAuthority()) {
        return false;
    }
    // The pipeline removes one count of the tag when it honours it. A second count would silently save the next
    // death too, so a death another rune already handled is left to that rune.
    if (ASC->HasMatchingGameplayTag(GAS_PIPELINE_DEATH_HANDLED)) {
        return false;
    }
    ASC->AddLooseGameplayTag(GAS_PIPELINE_DEATH_HANDLED);

    if (UMythicLifeComponent *Life = ResolveLifeComponent()) {
        Life->ServerSetHealthFraction(RestoreHealthFraction);
    }
    else {
        UE_LOG(Myth, Warning, TEXT("Runes: %s prevented death but %s has no life component; the owner is left at 1 health"),
               *GetName(), *GetNameSafe(GetAvatarActorFromActorInfo()));
    }
    return true;
}

void UMythicGA_Rune::SetOutgoingHitMultiplier(FGameplayEffectContextHandle Context, float Multiplier, FGameplayTag HitTag) {
    FMythicGameplayEffectContext *MythicContext = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    if (!MythicContext) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s cannot empower a hit with no Mythic effect context"), *GetName());
        return;
    }
    MythicContext->SetBonusDamageMultiplier(MythicContext->GetBonusDamageMultiplier() * FMath::Max(0.0f, Multiplier));
    if (HitTag.IsValid()) {
        MythicContext->AddHitTag(HitTag);
    }
}

bool UMythicGA_Rune::IsOwnHit(FGameplayEffectContextHandle Context) const {
    return Definition && Context.IsValid() && Context.GetSourceObject() == Definition.Get();
}

float UMythicGA_Rune::ReadRolled(FGameplayTag Parameter, float Fallback) const {
    if (!Definition || !Parameter.IsValid()) {
        return Fallback;
    }
    float Rolled = 0.0f;
    const UMythicRuneComponent *Runes = RuneComponent.Get();
    if (Runes && Runes->GetRolledRuneValue(Definition, Parameter, Rolled)) {
        return Rolled;
    }
    return Definition->GetParameterMidpoint(Parameter, Fallback);
}

bool UMythicGA_Rune::WearerHasState(FGameplayTag State) const {
    const auto *System = GetAbilitySystemComponentFromActorInfo();
    return System && System->HasMatchingGameplayTag(State);
}

float UMythicGA_Rune::ReadRuneStat(const UMythicStatDefinition *Stat) const {
    const auto *System = GetAbilitySystemComponentFromActorInfo();
    return System && Stat && Stat->Attribute.IsValid() && System->HasAttributeSetForAttribute(Stat->Attribute)
        ? System->GetNumericAttribute(Stat->Attribute) : 0.f;
}

float UMythicGA_Rune::GetWearerHealthFraction() const {
    const auto *Life = ResolveLifeComponent();
    return Life ? Life->GetHealthNormalized() : 0.f;
}

bool UMythicGA_Rune::IsWearerDead() const {
    const auto *Life = ResolveLifeComponent();
    return !Life || Life->IsDead();
}

bool UMythicGA_Rune::AdjustRuneStamina(float Delta) {
    auto *Life = ResolveLifeComponent();
    return bRuneBound && IsRuneAuthority() && Life && Life->AdjustStamina(Delta);
}

float UMythicGA_Rune::ImpactDropMetres(float ImpactSpeed) const {
    const auto *Character = BoundCharacter.Get();
    const auto *Movement = Character ? Character->GetCharacterMovement() : nullptr;
    const float Gravity = Movement ? FMath::Abs(Movement->GetGravityZ()) : 0.f;
    return Gravity > 0.f && FMath::IsFinite(ImpactSpeed) ? FMath::Square(ImpactSpeed) / (2.f * Gravity * 100.f) : 0.f;
}

bool UMythicGA_Rune::SetRuneBonus(TSubclassOf<UGameplayEffect> Bonus, float Magnitude, float DurationSeconds) {
    if (!bRuneBound || !IsRuneAuthority() || !Bonus || !FMath::IsFinite(Magnitude) || !FMath::IsFinite(DurationSeconds)
        || (DurationSeconds <= 0.f && DurationSeconds != FGameplayEffectConstants::INFINITE_DURATION)) return false;
    const auto *Effect = Bonus.GetDefaultObject();
    if (Effect->DurationPolicy == EGameplayEffectDurationType::Instant
        || Effect->GetStackingType() != EGameplayEffectStackingType::None) return false;
    auto *System = GetAbilitySystemComponentFromActorInfo();
    if (!System) return false;

    if (const auto *Handle = HeldBonuses.Find(Bonus)) {
        if (!Handle->IsValid()) return false;
        const auto *Current = System->GetActiveGameplayEffect(*Handle);
        if (Current && Current->Spec.GetDuration() == FGameplayEffectConstants::INFINITE_DURATION
            && DurationSeconds == FGameplayEffectConstants::INFINITE_DURATION
            && Current->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, false) == Magnitude) return true;
    }

    const auto Spec = MakeOutgoingGameplayEffectSpec(Bonus, GetAbilityLevel());
    if (!Spec.IsValid()) return false;
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Magnitude);
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, DurationSeconds);
    ClearRuneBonus(Bonus);
    if (!bRuneBound || HeldBonuses.Contains(Bonus)) return false;

    // Granting tags can synchronously clear the bonus or take the rune out of its socket.
    HeldBonuses.Add(Bonus);
    const auto Applied = System->ApplyGameplayEffectSpecToSelf(*Spec.Data);
    auto *Slot = HeldBonuses.Find(Bonus);
    if (!Slot || Slot->IsValid()) {
        if (Applied.IsValid()) System->RemoveActiveGameplayEffect(Applied);
        return false;
    }
    if (!Applied.IsValid()) {
        HeldBonuses.Remove(Bonus);
        return false;
    }
    *Slot = Applied;
    return true;
}

void UMythicGA_Rune::ClearRuneBonus(TSubclassOf<UGameplayEffect> Bonus) {
    FActiveGameplayEffectHandle Handle;
    if (!HeldBonuses.RemoveAndCopyValue(Bonus, Handle) || !Handle.IsValid()) return;
    if (auto *System = GetAbilitySystemComponentFromActorInfo()) System->RemoveActiveGameplayEffect(Handle);
}

void UMythicGA_Rune::SetRuneHudState(EMythicRuneHudState State, float DurationSeconds, int32 Stacks) {
    UMythicRuneComponent *Runes = RuneComponent.Get();
    if (!Runes || !Definition || !IsRuneAuthority() || (bRuneBound && Expiry.IsValid())) {
        return;
    }
    const EMythicRuneHudState Previous = Runes->GetRuneHudState(Runes->FindSlotOfRune(Definition));
    Runes->SetRuneHudStateForRune(Definition, State, DurationSeconds, Stacks);

    // A rune becoming ready is the one HUD moment worth pulling the eye to; every other change is a quiet redraw.
    if (Previous == EMythicRuneHudState::Hidden && State == EMythicRuneHudState::Ready) {
        if (AMythicPlayerController *PC = ResolvePlayerController()) {
            PC->ClientPokeHudElement(RuneRowElementName);
        }
    }
}

void UMythicGA_Rune::ApplyRuneEffect(const TSoftClassPtr<UGameplayEffect> &EffectClass, float Magnitude, FGameplayTag HitTag) {
    UClass *Loaded = EffectClass.Get();
    if (!Loaded) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s needs a rune effect that Mythic Combat settings do not name (%s)"), *GetName(),
               *EffectClass.ToString());
        return;
    }
    const auto Spec = MakeOutgoingGameplayEffectSpec(Loaded, GetAbilityLevel());
    auto *Owner = GetAbilitySystemComponentFromActorInfo();
    if (!Spec.IsValid() || !Owner || !IsRuneAuthority()) return;
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Magnitude);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.Data->GetContext());
    if (EffectClass == GetDefault<UMythicCombatSettings>()->RuneSelfDamageEffect) {
        if (!Context) return;
        Context->DamageOrigin = GAS_HIT_SELF;
    }
    if (Context && HitTag.IsValid()) Context->AddHitTag(HitTag);
    if (FMythicVitalEffect::TryApplySkill(*Owner, *Spec.Data).IsSet()) return;
    ApplyGameplayEffectSpecToOwner(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfo(), Spec);
}

void UMythicGA_Rune::BeginRuneGuard(float ShieldAmount, float DurationSeconds) {
    auto *ASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponentFromActorInfo());
    if (!ASC || !IsRuneAuthority()) return;
    if (IsRuneGuardActive()) FinishRuneGuard(false, false);
    OwnedGuardHandle = ASC->GrantOwnedShield(this, FGuid::NewGuid(), TEXT("RuneGuard"), ShieldAmount, DurationSeconds);
    if (!IsRuneGuardActive()) return;
    OwnedGuardRemovedListener = ASC->OnOwnedShieldRemoved.AddWeakLambda(this, [this](FGuid Handle) {
        if (Handle == OwnedGuardHandle) FinishRuneGuard(true, true);
    });
}

void UMythicGA_Rune::EndRuneGuard() {
    if (IsRuneGuardActive() && IsRuneAuthority()) FinishRuneGuard(false, true);
}

void UMythicGA_Rune::FinishRuneGuard(bool bAlreadyRemoved, bool bNotify) {
    const FGuid Handle = OwnedGuardHandle;
    OwnedGuardHandle.Invalidate();
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponentFromActorInfo())) {
        ASC->OnOwnedShieldRemoved.Remove(OwnedGuardRemovedListener);
        if (!bAlreadyRemoved) ASC->RemoveOwnedShield(Handle);
    }
    OwnedGuardRemovedListener.Reset();
    if (bNotify) NotifyRuneGuardEnded();
}

void UMythicGA_Rune::DealRuneSelfDamage(float Amount, FGameplayTag HitTag) {
    if (Amount <= 0.0f || !IsRuneAuthority()) {
        return;
    }
    ApplyRuneEffect(GetDefault<UMythicCombatSettings>()->RuneSelfDamageEffect, Amount, HitTag);
}

void UMythicGA_Rune::HealRune(float Amount) {
    if (Amount <= 0.0f || !IsRuneAuthority()) {
        return;
    }
    ApplyRuneEffect(GetDefault<UMythicCombatSettings>()->RuneHealEffect, Amount, FGameplayTag());
}

bool UMythicGA_Rune::TryChargeCurrency(int32 Amount) {
    AMythicPlayerController *PC = ResolvePlayerController();
    return PC && IsRuneAuthority() && PC->TryChargeCurrency(Amount);
}

int32 UMythicGA_Rune::GetCarriedGold() const {
    const AMythicPlayerController *PC = ResolvePlayerController();
    return PC ? PC->GetCarriedCurrency() : 0;
}

int32 UMythicGA_Rune::GrantGold(int32 Amount) {
    AMythicPlayerController *PC = ResolvePlayerController();
    if (!PC || Amount <= 0 || !IsRuneAuthority()) {
        return 0;
    }
    return PC->GrantCurrency(Amount);
}

FLootTierBonus *UMythicGA_Rune::ResolvePendingLootBonus(const TCHAR *Verb) {
    if (!PendingLootBonus) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s called %s outside OnRunePreLootRoll; the loot roll was left alone"), *GetName(), Verb);
    }
    return PendingLootBonus;
}

void UMythicGA_Rune::AddRuneLootDrops(int32 Extra) {
    if (FLootTierBonus *Bonus = ResolvePendingLootBonus(TEXT("AddRuneLootDrops"))) {
        Bonus->ExtraDropCount += Extra;
    }
}

void UMythicGA_Rune::SetRuneLootMinRarity(int32 MinRarity) {
    if (FLootTierBonus *Bonus = ResolvePendingLootBonus(TEXT("SetRuneLootMinRarity"))) {
        Bonus->GuaranteedMinRarity = FMath::Max(Bonus->GuaranteedMinRarity, MinRarity);
    }
}

void UMythicGA_Rune::SetRuneLootDropScale(float Scale) {
    if (FLootTierBonus *Bonus = ResolvePendingLootBonus(TEXT("SetRuneLootDropScale"))) {
        // Multiplies rather than overwrites, so two runes on one credit both get their say.
        Bonus->DropCountScale *= FMath::Max(0.0f, Scale);
    }
}

bool UMythicGA_Rune::IsRuneLootForOwner() const {
    if (!PendingLootBonus) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s asked IsRuneLootForOwner outside OnRunePreLootRoll; there is no credit to own"),
               *GetName());
        return false;
    }
    const FGameplayAbilityActorInfo *Info = GetCurrentActorInfo();
    const APlayerController *Owner = Info ? Info->PlayerController.Get() : nullptr;
    if (!Owner) {
        Owner = ResolvePlayerController();
    }
    return PendingLootController != nullptr && PendingLootController == Owner;
}

void UMythicGA_Rune::ShowRuneCallout(FText Text, FLinearColor Color, float LifetimeSeconds) {
    AMythicPlayerController *PC = ResolvePlayerController();
    if (!PC || !IsRuneAuthority()) {
        return;
    }
    const float Lifetime = LifetimeSeconds > 0.0f ? LifetimeSeconds : GetDefault<UMythicCombatSettings>()->RuneCalloutLifetimeSeconds;
    PC->ClientShowCombatCallout(Text, Color, Lifetime);
}

void UMythicGA_Rune::RaiseRuneNotice(EMythicNoticeKind Kind, FText Text) {
    AMythicPlayerController *PC = ResolvePlayerController();
    if (!PC || !IsRuneAuthority()) {
        return;
    }
    FMythicHudNotice Notice;
    Notice.Kind = Kind;
    Notice.Text = Text;
    PC->ClientRaiseHudNotice(Notice);
}

void UMythicGA_Rune::PlayRuneCue(FGameplayTag CueTag, bool bOwnerOnly) {
    const AActor *Avatar = GetAvatarActorFromActorInfo();
    ExecuteRuneCue(CueTag, Avatar ? Avatar->GetActorLocation() : FVector::ZeroVector, bOwnerOnly);
}

void UMythicGA_Rune::PlayRuneCueAt(FGameplayTag CueTag, FVector Location, bool bOwnerOnly) {
    ExecuteRuneCue(CueTag, Location, bOwnerOnly);
}

bool UMythicGA_Rune::ShouldThrottleRuneCue(double SecondsSinceLastPlay, float ThrottleSeconds) {
    return ThrottleSeconds > 0.0f && SecondsSinceLastPlay < ThrottleSeconds;
}

void UMythicGA_Rune::ExecuteRuneCue(FGameplayTag CueTag, const FVector &Location, bool bOwnerOnly) {
    UMythicAbilitySystemComponent *ASC = GetMythicAbilitySystemComponentFromActorInfo();
    const UWorld *World = GetWorld();
    if (!ASC || !World || !CueTag.IsValid() || !IsRuneAuthority()) {
        return;
    }
    const double Now = World->GetTimeSeconds();
    if (const double *Last = CueLastPlayedSeconds.Find(CueTag)) {
        if (ShouldThrottleRuneCue(Now - *Last, GetDefault<UMythicCombatSettings>()->RuneCueThrottleSeconds)) {
            return;
        }
    }
    CueLastPlayedSeconds.Add(CueTag, Now);

    AActor *Avatar = GetAvatarActorFromActorInfo();
    FGameplayCueParameters Params;
    Params.Instigator = Avatar;
    Params.EffectCauser = Avatar;
    Params.SourceObject = Definition.Get();
    Params.Location = Location;
    if (bOwnerOnly) {
        ASC->ExecuteGameplayCueOwnerOnly(CueTag, Params);
    }
    else {
        ASC->ExecuteGameplayCueMulticast(CueTag, Params);
    }
}

void UMythicGA_Rune::SetRuneStateTag(FGameplayTag Tag, bool bOn) {
    UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!ASC || !Tag.IsValid() || !IsRuneAuthority()) {
        return;
    }
    UMythicLifeComponent::SetReplicatedStateTag(ASC, Tag, bOn);
    if (bOn) {
        HeldStateTags.AddTag(Tag);
    }
    else {
        HeldStateTags.RemoveTag(Tag);
    }
}

void UMythicGA_Rune::WatchCooldown(const FMassAbilityCooldown &Timer) {
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock || (Timer.GetDuration().IsZero() && !Expiry.IsValid())) return;
    Clock->SkillActions()->Watch(*this, Timer);
    if (Expiry.IsValid() && RuneComponent.IsValid()) RuneComponent->ShowCooldown(*Definition, Timer);
}

bool UMythicGA_Rune::StartRuneCooldown(float Seconds) {
    if (!bRuneBound || !IsRuneAuthority() || !Skills.IsValid() || !(Seconds > 0.f) || !FMath::IsFinite(Seconds)
        || !UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) return false;
    const float Reduction = UMythicLifeComponent::EffectiveCooldownReduction(GetAbilitySystemComponentFromActorInfo());
    FMassAbilityCooldown Timer;
    if (!Skills->RestartSourceCooldown(FSoftObjectPath(Definition), Seconds * (1.f - Reduction), Timer)) return false;
    WatchCooldown(Timer);
    if (Timer.GetDuration().IsZero()) HandleCooldownEnded();
    return true;
}

bool UMythicGA_Rune::IsRuneOnCooldown() const {
    return GetRuneCooldownRemaining() > 0.f;
}

float UMythicGA_Rune::GetRuneCooldownRemaining() const {
    if (!Expiry.IsValid() || !Skills.IsValid()) return 0.f;
    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    return Skills->GetSourceCooldown(FSoftObjectPath(Definition)).Remaining(Now).GetTotalSeconds();
}

float UMythicGA_Rune::GetDistanceSinceStill() const {
    const UMythicLifeComponent *Life = ResolveLifeComponent();
    return Life ? Life->GetDistanceSinceStill() : 0.0f;
}

float UMythicGA_Rune::GetSecondsStill() const {
    const UMythicLifeComponent *Life = ResolveLifeComponent();
    return Life ? Life->GetSecondsStill() : 0.0f;
}

float UMythicGA_Rune::GetFallDepthMetres() const {
    const UMythicLifeComponent *Life = ResolveLifeComponent();
    return Life ? Life->GetFallDepthMetres() : 0.0f;
}

void UMythicGA_Rune::CreditRuneTravel(float Metres) {
    UMythicLifeComponent *Life = ResolveLifeComponent();
    if (Life && Metres > 0.0f && IsRuneAuthority()) {
        Life->AddDistanceSinceStill(Metres * 100.0f);
    }
}

float UMythicGA_Rune::RuneRadius(float Metres) const {
    const auto *System = GetAbilitySystemComponentFromActorInfo();
    if (!System || !FMath::IsFinite(Metres) || Metres < 0.f) return 0.f;
    const auto *Offense = System->GetSet<UMythicAttributeSet_Offense>();
    return UMythicGA_Skill::ScaleRadius(Metres * 100.f, Offense ? Offense->GetSkillRadiusBonus() : 0.f);
}

bool UMythicGA_Rune::PassedEnemy(FVector Start, FVector End, float RadiusMetres) const {
    if (!IsRuneAuthority()) return false;
    const auto *Avatar = GetAvatarActorFromActorInfo();
    const float Radius = RuneRadius(RadiusMetres);
    if (!Avatar || !(Radius > 0.f)) return false;
    const auto Id = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    return FMythicCombatQueryResolver::CrossedEnemy(*Avatar->GetWorld(), Id, Start, End, Radius);
}

FGameplayEffectContextHandle UMythicGA_Rune::MakeRuneStrike(const FMythicEntityId &Other) const {
    auto Source = MakeEffectContext(CurrentSpecHandle, CurrentActorInfo);
    if (!CurrentEvent) return Source;
    const auto *Cause = FMythicGameplayEffectContext::ExtractEffectContext(CurrentEvent->ContextHandle);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Source);
    if (!Cause || !Context || !Definition || !CurrentEvent->EventTag.IsValid()) return {};
    auto Path = Cause->GetReactions();
    const auto Owner = UMythicCombatRelationshipLibrary::ResolveEntityId(GetAvatarActorFromActorInfo());
    const FMythicReactionStep Step{Owner, Other, {{}, Definition->GetOutermost()->GetFName()}, CurrentEvent->EventTag.GetTagName()};
    if (!Path.TryAppend(Step)) return {};
    Context->SetReactions(Path);
    Context->SourceActivationId = Cause->SourceActivationId;
    Context->RollBranch = Cause->RollBranch;
    return Source;
}

int32 UMythicGA_Rune::StrikeRuneArea(const FMythicDamageContainer &Damage, float RadiusMetres, FGameplayTag Status, float DurationSeconds) {
    auto *ASC = GetAbilitySystemComponentFromActorInfo();
    if (!bRuneBound || !IsRuneAuthority() || !ASC || !FMath::IsFinite(DurationSeconds) || DurationSeconds < 0.f) return 0;
    FMythicSkillShape Shape;
    Shape.Radius = RuneRadius(RadiusMetres);
    FGameplayTagContainer Scratch;
    const auto Strike = DamageAction(*ASC, Scratch);
    const FMythicAreaAction Area{Shape, &Damage, Status, 1.f, DurationSeconds, true};
    return Area.Apply(Strike, MakeRuneStrike({}), GetAbilityLevel());
}

void UMythicGA_Rune::StrikeRuneEventTarget(const FMythicDamageContainer &Damage) {
    if (!CurrentEvent || !bRuneBound || !IsRuneAuthority()) return;
    auto *ASC = GetAbilitySystemComponentFromActorInfo();
    auto *Avatar = GetAvatarActorFromActorInfo();
    if (!ASC || !IsValid(Avatar) || ASC->GetAvatarActor() != Avatar) return;
    FMythicTriggerParty Other;
    Other.ReadOther(*CurrentEvent);
    const auto &Hit = Other.Contact;
    const auto Owner = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    if (!Other.IsPresent() || Avatar == Hit.Actor.Get() || (Owner.IsValid() && Owner == Hit.EntityId)) return;
    const bool bMass = Hit.Kind == EMythicCombatQueryHitKind::MassEntity;
    FMythicHarmScope Harm(*this, Avatar);
    if (bMass) {
        if (!MythicWeaponDamage::CanApplyToMass(Damage.DamageApplicationEffect.GetDefaultObject())
            || !FMythicHarmScope::Admit(*this, Avatar->GetWorld(), Owner, Hit.EntityId)) return;
    } else if (!FMythicHarmScope::Admit(*this, Avatar, Hit.Actor.Get())) return;

    const auto Source = MakeRuneStrike(Hit.EntityId);
    if (!Source.IsValid()) return;
    FGameplayTagContainer Scratch;
    const auto Strike = DamageAction(*ASC, Scratch);
    using EDispatch = FMythicDamageAction::EDispatch;
    auto Spec = Strike.Prepare(Damage, Source, GetAbilityLevel(), bMass ? EDispatch::MassOnly : EDispatch::Immediate);
    const auto Trace = Hit.ToHitResult(Avatar->GetActorLocation());
    if (bMass) {
        const FMythicMassContact Contact{{Hit.MassEntity, Hit.EntityId}, Trace};
        Strike.Apply(Spec, MakeArrayView(&Contact, 1));
    } else {
        Spec.AddTargets({Trace}, {}, this, Avatar);
        Strike.Apply(Spec, {});
    }
}

float UMythicGA_Rune::GetSkillStaminaCost(UObject *Action) const {
    if (MovementStart && MovementStart->Skill == Action) return MovementStart->StaminaPaid;
    const auto *Skill = Cast<UMythicGA_Skill>(Action);
    if (!Skill) {
        return 0.0f;
    }
    FMassAbilityPrice Raw;
    for (const auto &Cost : Skill->AdditionalCosts) {
        const auto *Stamina = Cast<UMythicAbilityCost_Stamina>(Cost);
        if (Stamina && !Raw.Add(Stamina->AtLevel(Skill->GetAbilityLevel()))) return 0.f;
    }
    if (Raw.Total() == 0.f) return 0.f;
    const auto *ASC = GetAbilitySystemComponentFromActorInfo();
    const auto *Utility = ASC ? ASC->GetSet<UMythicAttributeSet_Utility>() : nullptr;
    return FMythicLifeRules::EffectiveStaminaCost(Raw.Total(), Utility ? Utility->GetStaminaCostReduction() : 0.f);
}

void UMythicGA_Rune::DeferToNextTick(FMythicRuneDeferredDelegate Callback) {
    if (!bRuneBound || !Callback.IsBound() || !IsRuneAuthority()) return;
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock) return;
    Clock->SkillActions()->Defer(FSimpleDelegate::CreateWeakLambda(this, [this, Callback] {
        if (bRuneBound) Callback.ExecuteIfBound();
    }));
}

void UMythicGA_Rune::RecordRuneStat(FGameplayTag Stat, int32 Delta) {
    if (!Stat.IsValid() || Delta == 0 || !IsRuneAuthority()) {
        return;
    }
    if (UMythicStatLedgerComponent *Ledger = ResolveStatLedger()) {
        Ledger->RecordStat(Stat, Delta);
    }
    else {
        UE_LOG(Myth, Warning, TEXT("Runes: %s has no stat ledger to record %s on"), *GetName(), *Stat.ToString());
    }
}

int32 UMythicGA_Rune::RepairRuneGear(int32 Amount) {
    if (Amount <= 0 || !IsRuneAuthority()) {
        return 0;
    }
    AMythicPlayerController *PC = ResolvePlayerController();
    if (!PC) {
        return 0;
    }

    // A repair can grant talents and dispatch slot callbacks. Finish reading the equipped layout first.
    TArray<TWeakObjectPtr<UDurabilityFragment>, TInlineAllocator<8>> Targets;
    for (const auto *Inventory : PC->GetInventoryView()) {
        if (!Inventory) continue;
        for (const auto &Slot : Inventory->GetAllSlots()) {
            if (!Slot.AppliesEquipmentEffects() || !Slot.SlottedItemInstance) continue;
            for (UItemFragment *Fragment : Slot.SlottedItemInstance->GetFragmentsView()) {
                if (auto *Durability = Cast<UDurabilityFragment>(Fragment)) {
                    Targets.Add(Durability);
                    break;
                }
            }
        }
    }
    int32 Mended = 0;
    for (const auto &Target : Targets) {
        auto *Durability = Target.Get();
        const auto *Item = Durability ? Durability->GetOwningItemInstance() : nullptr;
        if (!Item || !Item->IsEquipped() || !PC->GetInventoryView().Contains(Item->GetInventoryComponent())) continue;
        Durability->ServerRepair(Amount);
        ++Mended;
    }
    return Mended;
}

int32 UMythicGA_Rune::GetRuneSlotIndex() const {
    const UMythicRuneComponent *Runes = RuneComponent.Get();
    return Runes && Definition ? Runes->FindSlotOfRune(Definition) : INDEX_NONE;
}
