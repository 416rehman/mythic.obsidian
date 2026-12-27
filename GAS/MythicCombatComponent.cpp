#include "GAS/MythicCombatComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"

#include "Mythic.h"
#include "MythicTags_GAS.h"
#include "System/MythicAssetManager.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/MythicEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "TimerManager.h"
#include "GAS/Cues/MythicCue.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"

UMythicCombatComponent::UMythicCombatComponent() {
    bWantsInitializeComponent = true;
    SetIsReplicatedByDefault(true);
}

UMythicCombatComponent *UMythicCombatComponent::Find(const AActor *Actor) {
    if (const auto *Character = Cast<AMythicCharacter>(Actor)) return Character->GetCombatComponent();
    if (const auto *Controller = Cast<AMythicPlayerController>(Actor)) return Controller->GetCombatComponent();
    if (const auto *State = Cast<AMythicPlayerState>(Actor)) return State->GetCombatComponent();
    return Actor ? Actor->FindComponentByClass<UMythicCombatComponent>() : nullptr;
}

void UMythicCombatComponent::InitializeComponent() {
    Super::InitializeComponent();
    // A Blueprint player state copies this from its defaults after the constructor runs.
    HeldCues.Character = this;
    SetAvatar(GetOwner());
}

void UMythicCombatComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicCombatComponent, Avatar, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicCombatComponent, HeldCues, Params);
}

void UMythicCombatComponent::BeginPlay() {
    Super::BeginPlay();
    OnAbilityProjectionChanged.Broadcast();

    if (!AbilityTagRelationshipMapping) {
        if (const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>()) {
            UMythicAssetManager::LoadAsync(this, Settings->DefaultAbilityTagRelationshipMapping,
                                           [this](UMythicAbilityTagRelationshipMapping *Mapping) {
                                               if (Mapping && !AbilityTagRelationshipMapping) {
                                                   AbilityTagRelationshipMapping = Mapping;
                                                   UE_LOG(Myth, Verbose, TEXT("%s uses its ability tag rules"), *GetNameSafe(GetOwner()));
                                               }
                                           });
        }
    }
}

void UMythicCombatComponent::SetAvatar(AActor *Next) {
    if (!Stats && IsOwnerActorAuthoritative()) RecordStats();
    if (Avatar.IsValid() && Avatar != Next) ClearOwnedShields();
    Avatar = Next;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicCombatComponent, Avatar, this);
    BindAvatar();
}

void UMythicCombatComponent::OnRep_Avatar() {
    BindAvatar();
}

void UMythicCombatComponent::BindAvatar() {
    auto *Owner = GetOwner();
    auto *Body = Avatar.Get();
    auto *Equipment = Owner->HasAuthority() ? IInventoryProviderInterface::FindEquipment(Owner) : nullptr;
    if (PressureEquipment.Get() != Equipment) {
        if (auto *Old = PressureEquipment.Get()) Old->OnEquipmentChanged.RemoveAll(this);
        PressureEquipment = Equipment;
        if (Equipment) Equipment->OnEquipmentChanged.AddUObject(this, &ThisClass::InvalidatePressureSnapshot);
    }

    InvalidatePressureSnapshot();
    OnAbilityProjectionChanged.Broadcast();

    if (!Owner->HasAuthority()) {
        for (auto &Held : HeldCues.Items) Held.Show(*this);
        if (auto *Player = Cast<AMythicCharacter_Player>(Body)) Player->NotifyAvatarSet(this);
        return;
    }
    if (auto *Runes = Owner->FindComponentByClass<UMythicRuneComponent>()) Runes->BindAvatar(Body);
    auto *Affixes = Owner->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (!Affixes && Body) Affixes = Body->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (Affixes) Affixes->NotifyAvatarSet(this);
}

FMythicEffectContextHandle UMythicCombatComponent::MakeEffectContext() const {
    auto Handle = FMythicEffectContextHandle::Make();
    Handle.AddInstigator(GetOwner(), Avatar.Get());
    return Handle;
}

void UMythicCombatComponent::SetTagRelationshipMapping(UMythicAbilityTagRelationshipMapping *NewMapping) {
    AbilityTagRelationshipMapping = NewMapping;
    OnAbilityProjectionChanged.Broadcast();
}

bool UMythicCombatComponent::CanAcceptAbilityInput() const {
    if (bAbilityInputSuppressed || UMythicTagComponent::Has(this, GAS_INPUT_BLOCKED)) return false;
    const auto *State = Cast<AMythicPlayerState>(GetOwner());
    const auto *Controller = State ? Cast<AMythicPlayerController>(State->GetPlayerController()) : nullptr;
    return !Controller || !Controller->IsGameplayAbilityInputBlocked();
}

void UMythicCombatComponent::SetAbilityInputSuppressed(bool bSuppressed) {
    if (bAbilityInputSuppressed==bSuppressed) return;
    bAbilityInputSuppressed=bSuppressed;
    if (bSuppressed) ClearAbilityInput();
    OnAbilityProjectionChanged.Broadcast();
}

void UMythicCombatComponent::ClearAbilityInput() {
    if (auto *State = Cast<AMythicPlayerState>(GetOwner())) State->GetSkillComponent()->ClearSkillInput();
}

FMythicCombatPressureSnapshot UMythicCombatComponent::GetCachedAuthorityPressureSnapshot(
    const UObject *WorldContext, const AActor *Actor) const {
    const UWorld *World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull)
        : nullptr;
    const AGameStateBase *GameState = World ? World->GetGameState<AMythicGameState>() : nullptr;
    const APawn *Pawn = Cast<APawn>(Actor);
    const bool bIsPlayerControlled = Pawn && Pawn->IsPlayerControlled();
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const auto PtrMatches = [](const auto *Current, const bool bHad, const auto &CachedWeak) {
        return Current ? (bHad && CachedWeak.Get() == Current) : !bHad;
    };

    if (CachedPressureSnapshot.bValid
        && PtrMatches(Actor, CachedPressureSnapshot.bHasActor, CachedPressureSnapshot.Actor)
        && PtrMatches(World, CachedPressureSnapshot.bHasWorld, CachedPressureSnapshot.World)
        && PtrMatches(GameState, CachedPressureSnapshot.bHasGameState, CachedPressureSnapshot.GameState)
        && CachedPressureSnapshot.bIsPlayerControlled == bIsPlayerControlled
        && CachedPressureSnapshot.WeaponDamageMaximumMultiplier == Settings->WeaponDamageMaximumMultiplier
        && CachedPressureSnapshot.CombatRatingFallbackAttacksPerSecond == Settings->CombatRatingFallbackAttacksPerSecond
        && CachedPressureSnapshot.MinAttackSpeedPlayRate == Settings->MinAttackSpeedPlayRate
        && CachedPressureSnapshot.MaxAttackSpeedPlayRate == Settings->MaxAttackSpeedPlayRate
        && CachedPressureSnapshot.ProbabilitySoftCap == Settings->ProbabilitySoftCap
        && CachedPressureSnapshot.MaxDodgeChance == Settings->MaxDodgeChance
        && CachedPressureSnapshot.MaxArmorMitigation == Settings->MaxArmorMitigation) {
        return CachedPressureSnapshot.Snapshot;
    }

    FMythicCombatPressureSnapshot Computed =
        FMythicCombatPresentationProjectionRules::BuildAuthorityPressureSnapshotUncached(
            WorldContext, Actor, this);
    CachedPressureSnapshot.Snapshot = Computed;
    CachedPressureSnapshot.EffectivePressure =
        FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(Computed);
    CachedPressureSnapshot.Actor = Actor;
    CachedPressureSnapshot.bHasActor = Actor != nullptr;
    CachedPressureSnapshot.World = World;
    CachedPressureSnapshot.bHasWorld = World != nullptr;
    CachedPressureSnapshot.GameState = GameState;
    CachedPressureSnapshot.bHasGameState = GameState != nullptr;
    CachedPressureSnapshot.bIsPlayerControlled = bIsPlayerControlled;
    CachedPressureSnapshot.WeaponDamageMaximumMultiplier = Settings->WeaponDamageMaximumMultiplier;
    CachedPressureSnapshot.CombatRatingFallbackAttacksPerSecond = Settings->CombatRatingFallbackAttacksPerSecond;
    CachedPressureSnapshot.MinAttackSpeedPlayRate = Settings->MinAttackSpeedPlayRate;
    CachedPressureSnapshot.MaxAttackSpeedPlayRate = Settings->MaxAttackSpeedPlayRate;
    CachedPressureSnapshot.ProbabilitySoftCap = Settings->ProbabilitySoftCap;
    CachedPressureSnapshot.MaxDodgeChance = Settings->MaxDodgeChance;
    CachedPressureSnapshot.MaxArmorMitigation = Settings->MaxArmorMitigation;
    CachedPressureSnapshot.bValid = true;
    return Computed;
}

double UMythicCombatComponent::GetCachedEffectivePressure(
    const UObject *WorldContext, const AActor *Actor) const {
    GetCachedAuthorityPressureSnapshot(WorldContext, Actor);
    return CachedPressureSnapshot.EffectivePressure;
}

void UMythicCombatComponent::InvalidatePressureSnapshot() const {
    CachedPressureSnapshot.bValid = false;
}

void UMythicCombatComponent::ExecuteCue(FGameplayTag CueTag, const FMythicCueParameters &CueParams) {
    if (!CueTag.IsValid() || !IsOwnerActorAuthoritative()) return;
    GetOwner()->ForceNetUpdate();
    MulticastPlayCue(CueTag, CueParams);
}

void UMythicCombatComponent::ExecuteCueForOwner(FGameplayTag CueTag, const FMythicCueParameters &CueParams) {
    if (CueTag.IsValid() && IsOwnerActorAuthoritative()) ClientPlayCue(CueTag, CueParams);
}

void UMythicCombatComponent::ClientPlayCue_Implementation(FGameplayTag Cue, const FMythicCueParameters &Parameters) {
    if (auto *Body = Avatar.Get()) UMythicCueDefinition::Play(Cue, *Body, Parameters);
}

void UMythicCombatComponent::MulticastPlayCue_Implementation(FGameplayTag Cue, const FMythicCueParameters &Parameters) {
    if (auto *Body = Avatar.Get()) UMythicCueDefinition::Play(Cue, *Body, Parameters);
}
