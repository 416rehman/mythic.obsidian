#include "GAS/MythicCombatComponent.h"
#include "AbilitySystemGlobals.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"

#include "Mythic.h"
#include "MythicTags_GAS.h"
#include "System/MythicAssetManager.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "TimerManager.h"
#include "GameplayCueManager.h"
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
    TArray<UObject *> Children;
    GetObjectsWithOuter(GetOwner(), Children, EGetObjectsFlags::None);
    for (auto *Child : Children) {
        if (auto *Set = Cast<UMythicAttributeSet>(Child); IsValid(Set)) AddSet(*Set);
    }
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

    ReconcileAllBoundedAttributes();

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

    ReconcileAllBoundedAttributes();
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

UMythicAttributeSet *UMythicCombatComponent::FindSet(const UClass *Type) const {
    if (!Type) return nullptr;
    for (const auto &Set : Sets) if (Set->IsA(Type)) return Set;
    return nullptr;
}

void UMythicCombatComponent::AddSet(UMythicAttributeSet &Set) {
    if (Sets.Contains(&Set)) return;
    Sets.Add(&Set);
    Set.Combat = this;
    if (IsOwnerActorAuthoritative()) RecordStats(Set);
}

void UMythicCombatComponent::GetAllAttributes(TArray<FGameplayAttribute> &Out) const {
    for (const auto &Set : Sets) Set->GetAttributes(Out);
}

float UMythicCombatComponent::GetNumericAttribute(const FGameplayAttribute &Attribute) const {
    const auto *Set = FindSet(Attribute.GetAttributeSetClass());
    return Set ? Attribute.GetNumericValue(Set) : 0.f;
}

float UMythicCombatComponent::GetNumericAttributeBase(const FGameplayAttribute &Attribute) const {
    const auto *Set = FindSet(Attribute.GetAttributeSetClass());
    return Set ? Attribute.GetGameplayAttributeData(Set)->GetBaseValue() : 0.f;
}

void UMythicCombatComponent::SetNumericAttributeBase(const FGameplayAttribute &Attribute, float Value) {
    auto *Set = FindSet(Attribute.GetAttributeSetClass());
    if (!ensureMsgf(Set, TEXT("%s has no %s to write"), *GetNameSafe(GetOwner()), *Attribute.GetName())) return;
    Set->PreAttributeBaseChange(Attribute, Value);
    auto &Data = *Attribute.GetGameplayAttributeData(Set);
    const float Before = Data.GetCurrentValue();
    Data.SetBaseValue(Value);
    Attribute.SetNumericValueChecked(Value, Set);
    const auto *Listeners = StatListeners.Find(Attribute);
    if (!Listeners) return;
    FOnAttributeChangeData Change;
    Change.Attribute = Attribute;
    Change.OldValue = Before;
    Change.NewValue = Data.GetCurrentValue();
    // A listener can start listening to another stat and move the map.
    const auto Told = *Listeners;
    Told.Broadcast(Change);
}

FGameplayEffectContextHandle UMythicCombatComponent::MakeEffectContext() const {
    FGameplayEffectContextHandle Handle(UAbilitySystemGlobals::Get().AllocGameplayEffectContext());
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
        && CachedPressureSnapshot.SetCount == Sets.Num()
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
    CachedPressureSnapshot.SetCount = Sets.Num();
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

void UMythicCombatComponent::NotifyAttributeChangedForPressure(
    const FGameplayAttribute &Attribute) const {
    if (!CachedPressureSnapshot.bValid) {
        return;
    }
    CachedPressureSnapshot.bValid = false;
}

void UMythicCombatComponent::ReconcileAllBoundedAttributes() {
    for (const auto &Set : Sets) Set->ReconcileAllBoundedAttributes();
}

void UMythicCombatComponent::ExecuteGameplayCueMulticast(FGameplayTag CueTag, const FGameplayCueParameters &CueParams) {
    if (!CueTag.IsValid() || !IsOwnerActorAuthoritative()) return;
    GetOwner()->ForceNetUpdate();
    MulticastPlayCue(CueTag, EGameplayCueEvent::Executed, CueParams);
}

void UMythicCombatComponent::ExecuteEffectCues(const UGameplayEffect &Definition, FGameplayCueParameters &Params,
        float Level, const FGameplayAttribute &Modified, float Amount) {
    Params.GameplayEffectLevel = static_cast<int32>(Level);
    Params.AbilityLevel = Params.EffectContext.GetAbilityLevel();
    Params.bGameplayEffectActive = true;
    for (auto Cue : Definition.GameplayCues) {
        Params.RawMagnitude = Cue.MagnitudeAttribute.IsValid() && Cue.MagnitudeAttribute == Modified ? Amount : 0.f;
        Params.NormalizedMagnitude = Cue.NormalizeLevel(Level);
        for (const auto Tag : Cue.GameplayCueTags) ExecuteGameplayCueMulticast(Tag, Params);
    }
}

void UMythicCombatComponent::ExecuteGameplayCueOwnerOnly(FGameplayTag CueTag, const FGameplayCueParameters &CueParams) {
    if (CueTag.IsValid() && IsOwnerActorAuthoritative()) ClientPlayCue(CueTag, CueParams);
}

void UMythicCombatComponent::ClientPlayCue_Implementation(FGameplayTag Cue, const FGameplayCueParameters &Parameters) {
    PlayCue(Cue, EGameplayCueEvent::Executed, Parameters);
}

void UMythicCombatComponent::MulticastPlayCue_Implementation(FGameplayTag Cue, EGameplayCueEvent::Type Event,
        const FGameplayCueParameters &Parameters) {
    PlayCue(Cue, Event, Parameters);
}

void UMythicCombatComponent::PlayCue(const FGameplayTag &Cue, EGameplayCueEvent::Type Event,
        const FGameplayCueParameters &Parameters) const {
    if (auto *Body = Avatar.Get()) UAbilitySystemGlobals::Get().GetGameplayCueManager()->HandleGameplayCue(Body, Cue, Event, Parameters);
}
