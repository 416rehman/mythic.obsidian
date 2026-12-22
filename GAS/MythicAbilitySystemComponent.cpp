#include "MythicAbilitySystemComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"

#include "Mythic.h"
#include "MythicTags_GAS.h"
#include "System/MythicAssetManager.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "TimerManager.h"
#include "AbilitySystemGlobals.h"
#include "Algo/AllOf.h"
#include "GameplayCueManager.h"
#include "Net/UnrealNetwork.h"

namespace {
bool IsValidActivationGroup(const EMythicAbilityActivationGroup Group) {
    return static_cast<uint8>(Group) < static_cast<uint8>(EMythicAbilityActivationGroup::MAX);
}

bool ReplicatesOnlyToOwner(const UAttributeSet &Set) {
    static TMap<TObjectKey<UClass>, bool> OwnerOnlyByClass;
    if (const bool *Known = OwnerOnlyByClass.Find(Set.GetClass())) {
        return *Known;
    }
    TArray<FLifetimeProperty> Properties;
    Set.GetLifetimeReplicatedProps(Properties);
    const bool bOwnerOnly = !Properties.IsEmpty() && Algo::AllOf(Properties, [](const FLifetimeProperty &Property) {
        return Property.Condition == COND_OwnerOnly;
    });
    return OwnerOnlyByClass.Add(Set.GetClass(), bOwnerOnly);
}
}

UMythicAbilitySystemComponent::UMythicAbilitySystemComponent(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    // Only the registered list carries a net condition per set, and it works for legacy owners and Iris alike.
    bReplicateUsingRegisteredSubObjectList = true;
}

void UMythicAbilitySystemComponent::BeginPlay() {
    Super::BeginPlay();

    ReconcileAllBoundedAttributes();

    OnAbilityProjectionChanged.Broadcast();

    if (!AbilityTagRelationshipMapping) {
        if (const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>()) {
            UMythicAssetManager::LoadAsync(this, Settings->DefaultAbilityTagRelationshipMapping,
                                           [this](UMythicAbilityTagRelationshipMapping *Mapping) {
                                               if (Mapping && !AbilityTagRelationshipMapping) {
                                                   AbilityTagRelationshipMapping = Mapping;
                                                   UE_LOG(Myth, Verbose, TEXT("ASC [%s]: Applied AbilityTagRelationshipMapping"), *GetName());
                                               }
                                           });
        }
    }
}

void UMythicAbilitySystemComponent::ReadyForReplication() {
    Super::ReadyForReplication();
    // Every client already holds a name-stable set, so only its owner needs the values. An AI body has no owner.
    for (UAttributeSet *Set : GetSpawnedAttributes()) {
        if (IsValid(Set) && Set->IsNameStableForNetworking() && ReplicatesOnlyToOwner(*Set)) {
            RemoveReplicatedSubObject(Set);
            AddReplicatedSubObject(Set, COND_OwnerOnly);
        }
    }
}

void UMythicAbilitySystemComponent::InitAbilityActorInfo(AActor *InOwnerActor, AActor *InAvatarActor) {
    if (GetAvatarActor() && GetAvatarActor() != InAvatarActor) {
        TArray<FGuid> Handles;
        for (const auto& Shield : OwnedShields) Handles.Add(Shield.Handle);
        for (FGuid Handle : Handles) RemoveOwnedShield(Handle);
    }
    Super::InitAbilityActorInfo(InOwnerActor, InAvatarActor);

    auto *Equipment = InOwnerActor && InOwnerActor->HasAuthority()
        ? IInventoryProviderInterface::FindEquipment(InOwnerActor) : nullptr;
    if (PressureEquipment.Get() != Equipment) {
        if (auto *Old = PressureEquipment.Get()) Old->OnEquipmentChanged.RemoveAll(this);
        PressureEquipment = Equipment;
        if (Equipment) Equipment->OnEquipmentChanged.AddUObject(this, &ThisClass::InvalidatePressureSnapshot);
    }

    ReconcileAllBoundedAttributes();
    InvalidatePressureSnapshot();
    OnAbilityProjectionChanged.Broadcast();

    if (!InOwnerActor || !InOwnerActor->HasAuthority()) {
        if (InOwnerActor && InOwnerActor != InAvatarActor) {
            if (AMythicCharacter_Player *AvatarPlayer = Cast<AMythicCharacter_Player>(InAvatarActor)) {
                AvatarPlayer->NotifyAbilitySystemActorInfo(this);
            }
        }
        return;
    }
    if (auto *Runes = InOwnerActor->FindComponentByClass<UMythicRuneComponent>()) {
        Runes->BindAvatar(InAvatarActor);
    }
    UMythicAffixApplicationComponent *Application =
        InOwnerActor->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (!Application && InAvatarActor) {
        Application = InAvatarActor->FindComponentByClass<UMythicAffixApplicationComponent>();
    }
    if (Application) {
        Application->NotifyAbilitySystemActorInfoChanged(this);
    }
}

void UMythicAbilitySystemComponent::NotifyAbilityActivated(
    const FGameplayAbilitySpecHandle Handle, UGameplayAbility *Ability) {
    // Register first: activation delegates are allowed to query groups or synchronously end the ability.
    if (UMythicGameplayAbility *MythicAbility = Cast<UMythicGameplayAbility>(Ability)) {
        AddAbilityToActivationGroup(MythicAbility->GetActivationGroup(), MythicAbility);
    }

    Super::NotifyAbilityActivated(Handle, Ability);
}

void UMythicAbilitySystemComponent::NotifyAbilityEnded(
    const FGameplayAbilitySpecHandle Handle, UGameplayAbility *Ability, const bool bWasCancelled) {
    // Unregister first so end delegates can immediately activate abilities that the ending group blocked.
    if (UMythicGameplayAbility *MythicAbility = Cast<UMythicGameplayAbility>(Ability)) {
        RemoveAbilityFromActivationGroup(MythicAbility->GetActivationGroup(), MythicAbility);
    }

    Super::NotifyAbilityEnded(Handle, Ability, bWasCancelled);
}

void UMythicAbilitySystemComponent::SetTagRelationshipMapping(UMythicAbilityTagRelationshipMapping *NewMapping) {
    AbilityTagRelationshipMapping = NewMapping;
    OnAbilityProjectionChanged.Broadcast();
}

bool UMythicAbilitySystemComponent::ObservesEvent(const UAbilitySystemComponent &Source, FGameplayTag Event) {
    // Other classes can override HandleGameplayEvent and consume a hit without registering a listener.
    const auto *System = ExactCast<UMythicAbilitySystemComponent>(&Source);
    if (!System) return true;
    if (const auto *Exact = Source.GenericGameplayEventCallbacks.Find(Event); Exact && Exact->IsBound()) return true;
    for (const auto &Filter : System->GameplayEventTagContainerDelegates) {
        if ((Filter.Key.IsEmpty() || Event.MatchesAny(Filter.Key)) && Filter.Value.IsBound()) return true;
    }
    if (!System->GameplayEventTriggeredAbilities.IsEmpty()) {
        for (auto Tag = Event; Tag.IsValid(); Tag = Tag.RequestDirectParent()) {
            if (System->GameplayEventTriggeredAbilities.Contains(Tag)) return true;
        }
    }
    return false;
}

bool UMythicAbilitySystemComponent::CanAcceptAbilityInput() const {
    if (bAbilityInputSuppressed || HasMatchingGameplayTag(GAS_INPUT_BLOCKED)) return false;
    const auto* Controller=AbilityActorInfo.IsValid() ? Cast<AMythicPlayerController>(AbilityActorInfo->PlayerController.Get()) : nullptr;
    return !Controller || !Controller->IsGameplayAbilityInputBlocked();
}

void UMythicAbilitySystemComponent::AbilityInputTagPressed(const FGameplayTag& InputTag) {
    if (!InputTag.IsValid() || !CanAcceptAbilityInput() || PressedInputOwners.Contains(InputTag)) return;
    auto& Owners=PressedInputOwners.Add(InputTag);
    ABILITYLIST_SCOPE_LOCK();
    for (const auto& Spec:ActivatableAbilities.Items) {
        if (!Spec.Ability || !Spec.GetDynamicSpecSourceTags().HasTagExact(InputTag)) {
            continue;
        }
        Owners.Add(Spec.Handle);
    }
    // Copy before callbacks/overflow cleanup can invalidate the map entry.
    const auto Handles=Owners;
    for (auto Handle:Handles) AbilityInputSpecPressed(Handle);
}

void UMythicAbilitySystemComponent::AbilityInputTagReleased(const FGameplayTag& InputTag) {
    TArray<FGameplayAbilitySpecHandle> Handles;
    if (!PressedInputOwners.RemoveAndCopyValue(InputTag,Handles)) return;
    for (auto Handle:Handles) AbilityInputSpecReleased(Handle);
}

void UMythicAbilitySystemComponent::AbilityInputTagCanceled(const FGameplayTag& InputTag) {
    TArray<FGameplayAbilitySpecHandle> Handles;
    if (!PressedInputOwners.RemoveAndCopyValue(InputTag,Handles)) return;
    for (auto Handle:Handles) AbilityInputSpecCanceled(Handle);
}

void UMythicAbilitySystemComponent::AbilityInputSpecPressed(FGameplayAbilitySpecHandle Handle) {
    if (!CanAcceptAbilityInput() || !FindAbilitySpecFromHandle(Handle) || InputHeldSpecHandles.Contains(Handle)) return;
    if (AbilityInputEdges.Num()>=128) { ClearAbilityInput(); return; }
    InputHeldSpecHandles.Add(Handle);
    AbilityInputEdges.Add({Handle,true,InputCancelEpochs.FindRef(Handle)});
}

void UMythicAbilitySystemComponent::AbilityInputSpecReleased(FGameplayAbilitySpecHandle Handle) {
    if (!InputHeldSpecHandles.Remove(Handle)) return;
    if (!CanAcceptAbilityInput() || AbilityInputEdges.Num()>=128) { AbilityInputSpecCanceled(Handle); return; }
    AbilityInputEdges.Add({Handle,false,InputCancelEpochs.FindRef(Handle)});
}

void UMythicAbilitySystemComponent::CancelActiveAbilityInput(FGameplayAbilitySpecHandle Handle,const FPredictionKey* RequiredKey) {
    ABILITYLIST_SCOPE_LOCK();
    auto* Spec=FindAbilitySpecFromHandle(Handle);
    if (!Spec || !Spec->IsActive()) return;
    const auto Instances=Spec->GetAbilityInstances();
    for (auto* Instance:Instances) {
        auto* Ability=Cast<UMythicGameplayAbility>(Instance);
        if (!Ability || !Ability->IsActive()) continue;
        const auto Info=Ability->GetCurrentActivationInfo();
        const auto Key=Info.GetActivationPredictionKey();
        if (RequiredKey && Key!=*RequiredKey) continue;
        Spec->InputPressed=false;
        if (!RequiredKey && AbilityActorInfo.IsValid() && AbilityActorInfo->IsLocallyControlled() && !IsOwnerActorAuthoritative() && Key.IsValidKey()) {
            ServerAbilityInputCanceled(Handle,Key);
        }
        if (Ability->ShouldCancelOnInputInterrupted()) Ability->CancelAbility(Handle,AbilityActorInfo.Get(),Info,IsOwnerActorAuthoritative());
    }
}

void UMythicAbilitySystemComponent::ServerAbilityInputCanceled_Implementation(FGameplayAbilitySpecHandle Handle,FPredictionKey ActivationKey) {
    if (!ActivationKey.IsValidKey()) return;
    CancelActiveAbilityInput(Handle,&ActivationKey);
}

void UMythicAbilitySystemComponent::AbilityInputSpecCanceled(FGameplayAbilitySpecHandle Handle) {
    ++InputCancelEpochs.FindOrAdd(Handle);
    InputHeldSpecHandles.Remove(Handle);
    AbilityInputEdges.RemoveAll([Handle](const auto& Edge){ return Edge.Handle==Handle; });
    if (auto* Spec=FindAbilitySpecFromHandle(Handle)) Spec->InputPressed=false;
    CancelActiveAbilityInput(Handle);
}

void UMythicAbilitySystemComponent::SetAbilityInputSuppressed(bool bSuppressed) {
    if (bAbilityInputSuppressed==bSuppressed) return;
    bAbilityInputSuppressed=bSuppressed;
    if (bSuppressed) ClearAbilityInput();
    OnAbilityProjectionChanged.Broadcast();
}

void UMythicAbilitySystemComponent::ProcessAbilityInput(float DeltaTime,bool bGamePaused) {
    if (bProcessingAbilityInput) return;
    TGuardValue<bool> Processing(bProcessingAbilityInput,true);
    if (bGamePaused || !CanAcceptAbilityInput()) {
        if (!bInputWasBlocked || !AbilityInputEdges.IsEmpty() || !InputHeldSpecHandles.IsEmpty()) ClearAbilityInput();
        bInputWasBlocked=true; return;
    }
    bInputWasBlocked=false;
    const auto Edges=MoveTemp(AbilityInputEdges);
    AbilityInputEdges.Reset();
    const uint32 ClearEpoch=InputClearEpoch;
    for (const auto& Edge:Edges) ProcessingInputOwners.AddUnique(Edge.Handle);
    TSet<FGameplayAbilitySpecHandle> Attempted;
    for (const auto& Edge:Edges) {
        if (ClearEpoch!=InputClearEpoch) break;
        if (Edge.CancelEpoch!=InputCancelEpochs.FindRef(Edge.Handle)) continue;
        if (!CanAcceptAbilityInput()) { ClearAbilityInput(); break; }
        auto* Spec=FindAbilitySpecFromHandle(Edge.Handle);
        if (!Spec || !Spec->Ability) continue;
        Spec->InputPressed=Edge.bPressed;
        if (Spec->IsActive()) {
            if (Edge.bPressed) AbilitySpecInputPressed(*Spec);
            else AbilitySpecInputReleased(*Spec);
        } else if (Edge.bPressed) {
            const auto* Ability=Cast<UMythicGameplayAbility>(Spec->Ability);
            if (Ability && (Ability->GetActivationPolicy()==EMythicAbilityActivationPolicy::OnInputTriggered || Ability->GetActivationPolicy()==EMythicAbilityActivationPolicy::WhileInputActive)) {
                Attempted.Add(Edge.Handle);
                TryActivateAbility(Edge.Handle);
            }
        }
    }
    ProcessingInputOwners.Reset();
    TArray<FAbilityInputEdge,TInlineAllocator<8>> Held;
    for (auto Handle:InputHeldSpecHandles) Held.Add({Handle,false,InputCancelEpochs.FindRef(Handle)});
    for (const auto& Retry:Held) {
        const auto Handle=Retry.Handle;
        if (ClearEpoch!=InputClearEpoch) break;
        if (!InputHeldSpecHandles.Contains(Handle) || Retry.CancelEpoch!=InputCancelEpochs.FindRef(Handle)) continue;
        if (!CanAcceptAbilityInput()) { ClearAbilityInput(); break; }
        auto* Spec=FindAbilitySpecFromHandle(Handle);
        const auto* Ability=Spec ? Cast<UMythicGameplayAbility>(Spec->Ability) : nullptr;
        if (Ability && !Spec->IsActive() && !Attempted.Contains(Handle) && Ability->GetActivationPolicy()==EMythicAbilityActivationPolicy::WhileInputActive) TryActivateAbility(Handle);
    }
}

void UMythicAbilitySystemComponent::ClearAbilityInput() {
    if (bClearingAbilityInput) return;
    TGuardValue<bool> Clearing(bClearingAbilityInput,true);
    ++InputClearEpoch;
    if (auto *State = Cast<AMythicPlayerState>(GetOwner())) State->GetSkillComponent()->ClearSkillInput();
    auto Handles=MoveTemp(InputHeldSpecHandles);
    for (const auto& Edge:AbilityInputEdges) Handles.AddUnique(Edge.Handle);
    for (auto Handle:ProcessingInputOwners) Handles.AddUnique(Handle);
    // A placement preview can outlive the physical press. Its explicit interruption
    // policy, rather than a held-key array, owns the continuing input-dependent work.
    for (const auto& Spec:ActivatableAbilities.Items) {
        const auto* Ability=Cast<UMythicGameplayAbility>(Spec.Ability);
        if (Spec.IsActive() && Ability && Ability->ShouldCancelOnInputInterrupted()) Handles.AddUnique(Spec.Handle);
    }
    ProcessingInputOwners.Reset();
    AbilityInputEdges.Reset(); InputHeldSpecHandles.Reset(); PressedInputOwners.Reset();
    for (auto Handle:Handles) {
        if (auto* Spec=FindAbilitySpecFromHandle(Handle)) Spec->InputPressed=false;
        CancelActiveAbilityInput(Handle);
    }
}

void UMythicAbilitySystemComponent::OnGiveAbility(FGameplayAbilitySpec& Spec) {
    Super::OnGiveAbility(Spec);
    InvalidatePressureSnapshot();
    OnAbilityProjectionChanged.Broadcast();
}

void UMythicAbilitySystemComponent::OnRemoveAbility(FGameplayAbilitySpec& Spec) {
    InputCancelEpochs.Remove(Spec.Handle);
    AbilityInputEdges.RemoveAll([Handle=Spec.Handle](const auto& Edge){ return Edge.Handle==Handle; });
    InputHeldSpecHandles.Remove(Spec.Handle);
    for (auto& Pair:PressedInputOwners) Pair.Value.Remove(Spec.Handle);
    Spec.InputPressed=false;
    Super::OnRemoveAbility(Spec);
    InvalidatePressureSnapshot();
    OnAbilityProjectionChanged.Broadcast();
}

void UMythicAbilitySystemComponent::ResetNpcBases(TConstArrayView<TPair<FGameplayAttribute, float>> Bases) {
    InvalidatePressureSnapshot();
    for (const auto &[Attribute, Value] : Bases) {
        if (GetNumericAttributeBase(Attribute) != Value) SetNumericAttributeBase(Attribute, Value);
    }
}

bool UMythicAbilitySystemComponent::SeedNpcProficiencies(TConstArrayView<FRolledAttributeSpec> Rolls) {
    for (const auto &Roll : Rolls) {
        if (!Roll.Attribute.IsValid() || !HasAttributeSetForAttribute(Roll.Attribute)) return false;
        ApplyModToAttribute(Roll.Attribute, Roll.Definition.Modifier, Roll.Value);
    }
    return true;
}

FMythicCombatPressureSnapshot UMythicAbilitySystemComponent::GetCachedAuthorityPressureSnapshot(
    const UObject *WorldContext, const AActor *Actor) const {
    const UWorld *World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull)
        : nullptr;
    const AGameStateBase *GameState = World ? World->GetGameState<AMythicGameState>() : nullptr;
    const APawn *Pawn = Cast<APawn>(Actor);
    const bool bIsPlayerControlled = Pawn && Pawn->IsPlayerControlled();
    const UClass *NpcAttackClass = FMythicNpcCombat::AttackClass(Actor);
    const int32 AttributeCount = GetSpawnedAttributes().Num();
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const auto PtrMatches = [](const auto *Current, const bool bHad, const auto &CachedWeak) {
        return Current ? (bHad && CachedWeak.Get() == Current) : !bHad;
    };

    if (CachedPressureSnapshot.bValid
        && PtrMatches(Actor, CachedPressureSnapshot.bHasActor, CachedPressureSnapshot.Actor)
        && PtrMatches(World, CachedPressureSnapshot.bHasWorld, CachedPressureSnapshot.World)
        && PtrMatches(GameState, CachedPressureSnapshot.bHasGameState, CachedPressureSnapshot.GameState)
        && CachedPressureSnapshot.bIsPlayerControlled == bIsPlayerControlled
        && CachedPressureSnapshot.NpcAttackAbilityClass == NpcAttackClass
        && CachedPressureSnapshot.SpawnedAttributeCount == AttributeCount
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
    CachedPressureSnapshot.NpcAttackAbilityClass = NpcAttackClass;
    CachedPressureSnapshot.SpawnedAttributeCount = AttributeCount;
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

double UMythicAbilitySystemComponent::GetCachedEffectivePressure(
    const UObject *WorldContext, const AActor *Actor) const {
    GetCachedAuthorityPressureSnapshot(WorldContext, Actor);
    return CachedPressureSnapshot.EffectivePressure;
}

void UMythicAbilitySystemComponent::InvalidatePressureSnapshot() const {
    CachedPressureSnapshot.bValid = false;
}

void UMythicAbilitySystemComponent::NotifyAttributeChangedForPressure(
    const FGameplayAttribute &Attribute) const {
    if (!CachedPressureSnapshot.bValid) {
        return;
    }
    if (Attribute == UMythicAttributeSet_Life::GetHealthChangeAttribute()
        || Attribute == UMythicAttributeSet_Life::GetDamageAttribute()
        || Attribute == UMythicAttributeSet_Life::GetHealingAttribute()
        || Attribute == UMythicAttributeSet_Defense::GetShieldChangeAttribute()
        || Attribute == UMythicAttributeSet_Survival::GetNourishmentChangeAttribute()) {
        return;
    }
    CachedPressureSnapshot.bValid = false;
}

const TArray<UMythicAttributeSet *> &UMythicAbilitySystemComponent::GetAttributeSets() const {
    return reinterpret_cast<const TArray<UMythicAttributeSet *> &>(this->GetSpawnedAttributes());
}

void UMythicAbilitySystemComponent::ReconcileAllBoundedAttributes() {
    for (UAttributeSet *AttributeSet : GetSpawnedAttributes()) {
        if (UMythicAttributeSet *MythicSet = Cast<UMythicAttributeSet>(AttributeSet)) {
            MythicSet->ReconcileAllBoundedAttributes();
        }
    }
}

void UMythicAbilitySystemComponent::ExecuteGameplayCueMulticast(FGameplayTag CueTag, const FGameplayCueParameters &CueParams) {
    if (!CueTag.IsValid()) {
        return;
    }

    // No client predicts these cues, so an open prediction window must not skip the client that owns it.
    if (GetOwnerRole() == ROLE_Authority) {
        UAbilitySystemGlobals::Get().GetGameplayCueManager()->InvokeGameplayCueExecuted_WithParams(
            this, CueTag, FPredictionKey(), CueParams);
    }
}

void UMythicAbilitySystemComponent::ExecuteEffectCues(const UGameplayEffect &Definition, FGameplayCueParameters &Params,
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

void UMythicAbilitySystemComponent::ExecuteGameplayCueOwnerOnly(FGameplayTag CueTag, const FGameplayCueParameters &CueParams) {
    if (!CueTag.IsValid()) {
        return;
    }

    if (GetOwnerRole() == ROLE_Authority) {
        Client_ExecuteGameplayCue(CueTag, CueParams);
    }
}

void UMythicAbilitySystemComponent::Client_ExecuteGameplayCue_Implementation(FGameplayTag CueTag, FGameplayCueParameters Parameters) {
    ExecuteGameplayCue(CueTag, Parameters);
}

bool UMythicAbilitySystemComponent::IsActivationGroupBlocked(EMythicAbilityActivationGroup Group) const {
    if (!ensureMsgf(IsValidActivationGroup(Group),
                    TEXT("IsActivationGroupBlocked: Invalid activation group [%d]."),
                    static_cast<uint8>(Group))) {
        return true;
    }

    bool bBlocked = false;

    switch (Group) {
    case EMythicAbilityActivationGroup::Independent:
        bBlocked = false;
        break;

    case EMythicAbilityActivationGroup::Exclusive_Replaceable:
    case EMythicAbilityActivationGroup::Exclusive_Blocking:
        bBlocked = ActivationGroupCounts[static_cast<uint8>(EMythicAbilityActivationGroup::Exclusive_Blocking)] > 0;
        if (const auto *Player = Cast<AMythicCharacter_Player>(GetAvatarActor())) bBlocked |= Player->IsSwinging();
        break;

    default:
        return true;
    }

    return bBlocked;
}

void UMythicAbilitySystemComponent::AddAbilityToActivationGroup(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *MythicAbility) {
    if (!ensureMsgf(MythicAbility, TEXT("AddAbilityToActivationGroup requires a valid Mythic ability."))
        || !ensureMsgf(IsValidActivationGroup(Group),
                       TEXT("AddAbilityToActivationGroup: Invalid activation group [%d]."),
                       static_cast<uint8>(Group))) {
        return;
    }

    int32 &GroupCount = ActivationGroupCounts[static_cast<uint8>(Group)];
    if (!ensureMsgf(GroupCount < INT32_MAX,
                    TEXT("AddAbilityToActivationGroup overflow for group [%d] and ability [%s]."),
                    static_cast<uint8>(Group), *GetNameSafe(MythicAbility))) {
        return;
    }

    ++GroupCount;

    constexpr bool bReplicateCancelAbility = false;

    switch (Group) {
    case EMythicAbilityActivationGroup::Independent:
        break;

    case EMythicAbilityActivationGroup::Exclusive_Replaceable:
    case EMythicAbilityActivationGroup::Exclusive_Blocking:
        if (auto *Player = Cast<AMythicCharacter_Player>(GetAvatarActor())) Player->StopDefense(true);
        CancelActivationGroupAbilities(EMythicAbilityActivationGroup::Exclusive_Replaceable, MythicAbility, bReplicateCancelAbility);
        break;

    default:
        return;
    }

    const int32 ExclusiveCount = ActivationGroupCounts[static_cast<uint8>(EMythicAbilityActivationGroup::Exclusive_Replaceable)] + ActivationGroupCounts[
        static_cast<uint8>(EMythicAbilityActivationGroup::Exclusive_Blocking)];
    if (!ensure(ExclusiveCount <= 1)) {
        UE_LOG(Myth, Error, TEXT("AddAbilityToActivationGroup: Multiple exclusive abilities are running."));
    }
}

void UMythicAbilitySystemComponent::RemoveAbilityFromActivationGroup(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *MythicAbility) {
    if (!ensureMsgf(MythicAbility, TEXT("RemoveAbilityFromActivationGroup requires a valid Mythic ability."))
        || !ensureMsgf(IsValidActivationGroup(Group),
                       TEXT("RemoveAbilityFromActivationGroup: Invalid activation group [%d]."),
                       static_cast<uint8>(Group))) {
        return;
    }

    int32 &GroupCount = ActivationGroupCounts[static_cast<uint8>(Group)];
    if (!ensureMsgf(GroupCount > 0,
                    TEXT("RemoveAbilityFromActivationGroup underflow for group [%d] and ability [%s]."),
                    static_cast<uint8>(Group), *GetNameSafe(MythicAbility))) {
        return;
    }

    --GroupCount;
}

void UMythicAbilitySystemComponent::CancelActivationGroupAbilities(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *IgnoreMythicAbility,
                                                                   bool bReplicateCancelAbility) {
    auto ShouldCancelFunc = [this, Group, IgnoreMythicAbility](const UMythicGameplayAbility *MythicAbility, FGameplayAbilitySpecHandle Handle) {
        return ((MythicAbility->GetActivationGroup() == Group) && (MythicAbility != IgnoreMythicAbility));
    };

    CancelAbilitiesByFunc(ShouldCancelFunc, bReplicateCancelAbility);
}

void UMythicAbilitySystemComponent::CancelAbilitiesByFunc(TShouldCancelAbilityFunc ShouldCancelFunc, bool bReplicateCancelAbility) {
    ABILITYLIST_SCOPE_LOCK();
    for (const FGameplayAbilitySpec &AbilitySpec : ActivatableAbilities.Items) {
        if (!AbilitySpec.IsActive()) {
            continue;
        }

        UMythicGameplayAbility *MythicAbilityCDO = Cast<UMythicGameplayAbility>(AbilitySpec.Ability);
        if (!MythicAbilityCDO) {
            UE_LOG(Myth, Error, TEXT("CancelAbilitiesByFunc: Non-MythicGameplayAbility %s was Granted to ASC. Skipping."), *AbilitySpec.Ability.GetName());
            continue;
        }

        PRAGMA_DISABLE_DEPRECATION_WARNINGS
        ensureMsgf(AbilitySpec.Ability->GetInstancingPolicy() != EGameplayAbilityInstancingPolicy::NonInstanced,
                   TEXT("CancelAbilitiesByFunc: All Abilities should be Instanced (NonInstanced is being deprecated due to usability issues)."));
        PRAGMA_ENABLE_DEPRECATION_WARNINGS

        TArray<UGameplayAbility *> Instances = AbilitySpec.GetAbilityInstances();
        for (UGameplayAbility *AbilityInstance : Instances) {
            UMythicGameplayAbility *MythicAbilityInstance = CastChecked<UMythicGameplayAbility>(AbilityInstance);

            if (ShouldCancelFunc(MythicAbilityInstance, AbilitySpec.Handle)) {
                if (MythicAbilityInstance->CanBeCanceled()) {
                    MythicAbilityInstance->CancelAbility(AbilitySpec.Handle, AbilityActorInfo.Get(), MythicAbilityInstance->GetCurrentActivationInfo(),
                                                         bReplicateCancelAbility);
                }
                else {
                    UE_LOG(Myth, Error, TEXT("CancelAbilitiesByFunc: Can't cancel ability [%s] because CanBeCanceled is false."),
                           *MythicAbilityInstance->GetName());
                }
            }
        }
    }
}

void UMythicAbilitySystemComponent::GetAbilityTargetData(const FGameplayAbilitySpecHandle AbilityHandle, FGameplayAbilityActivationInfo ActivationInfo,
                                                         FGameplayAbilityTargetDataHandle &OutTargetDataHandle) {
    TSharedPtr<FAbilityReplicatedDataCache> ReplicatedData = AbilityTargetDataMap.Find(
        FGameplayAbilitySpecHandleAndPredictionKey(AbilityHandle, ActivationInfo.GetActivationPredictionKey()));
    if (ReplicatedData.IsValid()) {
        OutTargetDataHandle = ReplicatedData->TargetData;
    }
}
