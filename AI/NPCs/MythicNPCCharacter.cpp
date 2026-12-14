

#include "MythicNPCCharacter.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "MythicNPCManager.h"

#include "Mythic.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "AI/MythicTags_AI.h"
#include "GAS/MythicTags_GAS.h"
#include "AI/MonsterAffixes/MonsterAffixPool.h"
#include "AI/MonsterAffixes/MonsterAffixTypes.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GameplayEffect.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Net/UnrealNetwork.h"
#include "Replication/MythicIrisReplication.h"
#include "MassEntitySubsystem.h"
#include "MassCommandBuffer.h"
#include "MassEntityView.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCAIController.h"
#include "AI/Party/PartySubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Appearance/AppearanceTypes.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Factions/FactionColor.h"
#include "TimerManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Objectives/ObjectiveTracker.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/NPCs/MythicSocialVerbs.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "GameFramework/GameStateBase.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"

namespace {
constexpr int32 ResidentCarriedSlots = 16;

UInventoryProfile *CreateResidentInventoryProfile(UObject *Outer) {
    UInventorySlotDefinition *Weapon = LoadObject<UInventorySlotDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Player/DA_Equip_Weapon.DA_Equip_Weapon"));
    UInventorySlotDefinition *Chest = LoadObject<UInventorySlotDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Player/DA_Equip_Chest.DA_Equip_Chest"));
    UInventorySlotDefinition *Helmet = LoadObject<UInventorySlotDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Player/DA_Equip_Head.DA_Equip_Head"));
    UInventorySlotDefinition *Storage = LoadObject<UInventorySlotDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Storage/SD_Storage.SD_Storage"));
    if (!Weapon || !Chest || !Helmet || !Storage) {
        return nullptr;
    }

    UInventoryProfile *Profile = NewObject<UInventoryProfile>(Outer);
    FInventorySlotGroup &ArmorGroup = Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Equipment.Armor")));
    ArmorGroup.SlotDomain = EMythicInventorySlotDomain::Equipment;
    ArmorGroup.Slots.Add({Chest, 1});
    ArmorGroup.Slots.Add({Helmet, 1});
    FInventorySlotGroup &WeaponGroup = Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Equipment.Weapon")));
    WeaponGroup.SlotDomain = EMythicInventorySlotDomain::Equipment;
    WeaponGroup.Slots.Add({Weapon, 1});
    FInventorySlotGroup &Carried = Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Storage")));
    Carried.bAppliesEquipmentEffects = false;
    Carried.Slots.Add({Storage, ResidentCarriedSlots});
    return Profile;
}
}


const FMythicNPCData AMythicNPCCharacter::GetNPCData() const {
    return this->NPCData;
}

void AMythicNPCCharacter::SetEngagedTarget(AActor *Target) {
    if (!HasAuthority()) {
        return;
    }

    if (EngagedTarget != Target || !EngagementTarget.IsValid()) {
        const bool bCancel = EngagedTarget && AttackAbilityHandle.IsValid() && AbilitySystemComponent;
        EngagementTarget.Reset();
        EngagedTarget = IsValid(Target) ? Target : nullptr;
        if (bCancel) {
            ReleaseStrike();
            AbilitySystemComponent->CancelAbilityHandle(AttackAbilityHandle);
        }
        if (EngagedTarget && EngagedTarget->Implements<UMythicPresentableEntity>()) {
            auto *Subject = IMythicPresentableEntity::Execute_GetEntityPresentationComponent(EngagedTarget);
            if (Subject && Subject->GetOwner() == EngagedTarget) {
                EngagementTarget = FMythicEntityInstanceHandle(Subject->GetPresentationInstance(), Subject);
            }
        }
    }
    ApplyNetRate();
    if (!EntityPresentationComponent) {
        return;
    }

    if (!EngagedTarget || bUnarmedCivilian) {
        EntityPresentationComponent->ClearObservableFact(
            MythicEntityPresentationTags::ObservableSlotBehavior);
        return;
    }

    EntityPresentationComponent->SetObservableFact(
        MythicEntityPresentationTags::ObservableSlotBehavior,
        MythicEntityPresentationTags::ObservableBehaviorFighting,
        FMythicPresentationHandle());
}

void AMythicNPCCharacter::SetFleeingPresentation(const bool bIsFleeing) {
    if (!HasAuthority() || !EntityPresentationComponent) {
        return;
    }
    if (!EngagedTarget) {
        EntityPresentationComponent->ClearObservableFact(
            MythicEntityPresentationTags::ObservableSlotBehavior);
        return;
    }

    EntityPresentationComponent->SetObservableFact(
        MythicEntityPresentationTags::ObservableSlotBehavior,
        bIsFleeing
            ? MythicEntityPresentationTags::ObservableBehaviorFleeing
            : MythicEntityPresentationTags::ObservableBehaviorFighting,
        FMythicPresentationHandle());
}

bool AMythicNPCCharacter::OnSpawnedFromPool(const struct FMythicNPCData &InNPCData) {
    if (!HasAuthority() || ResidentInventory) {
        return false;
    }
    PresentationLifecycle = EPresentationLifecycle::Managed;
    // The body remains invisible and unregistered until every field for its next logical person is complete.
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    this->NPCData = InNPCData;
    SetMeshParked(false);
    ParkMovementForPool();

    RestoreEmbodimentController();

    this->InitializeASC();

    InitializeBrainFromNPCData();

    FMythicPublicIdentitySnapshot SafeIdentity;
    BuildDirectPublicIdentity(SafeIdentity);
    if (!EntityPresentationComponent || !EntityPresentationComponent->AuthorityPrepareEmbodiment(NPCData.EntityId, SafeIdentity, GetKindTag())) return false;

    const bool bActivated = ActivatePreparedEmbodiment();
    if (!bActivated) {
        UE_LOG(Myth, Error,
               TEXT("AMythicNPCCharacter::OnSpawnedFromPool left %s parked because its authoritative combat commit failed."),
               *GetNameSafe(this));
    }
    return bActivated;
}

void AMythicNPCCharacter::SetMeshParked(bool bParked) {
    USkeletalMeshComponent *CharacterMesh = GetMesh();
    if (!CharacterMesh) {
        return;
    }
    if (bParked) {
        if (!MeshTickBeforePool.IsSet()) {
            MeshTickBeforePool = CharacterMesh->IsComponentTickEnabled();
        }
        CharacterMesh->SetComponentTickEnabled(false);
    } else if (MeshTickBeforePool.IsSet()) {
        CharacterMesh->SetComponentTickEnabled(MeshTickBeforePool.GetValue());
        MeshTickBeforePool.Reset();
    }
}

void AMythicNPCCharacter::ParkMovementForPool() {
    if (UCharacterMovementComponent *CMC = GetCharacterMovement()) {
        CMC->StopMovementImmediately();
        CMC->DisableMovement();
        CMC->SetComponentTickEnabled(false);
    }
}

void AMythicNPCCharacter::RestoreMovementFromPool() {
    if (UCharacterMovementComponent *CMC = GetCharacterMovement()) {
        CMC->SetComponentTickEnabled(true);
        CMC->StopMovementImmediately();
        CMC->SetMovementMode(MOVE_Walking);
    }
}

void AMythicNPCCharacter::InitializeBrainFromNPCData() {
    if (!CognitiveBrain || !NPCData.Faction.IsValid()) {
        return;
    }
    const UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const UMythicFactionDatabase *FactionDB = LWS ? LWS->GetFactionDatabase() : nullptr;
    if (!FactionDB) {
        return;
    }
    const FMythicFactionId FactionId = FactionDB->FindFactionId(NPCData.Faction);
    if (!FactionId.IsValid()) {
        UE_LOG(Myth, Warning, TEXT("InitializeBrainFromNPCData: %s carries faction %s which the faction database does not know."),
               *GetNameSafe(this), *NPCData.Faction.ToString());
        return;
    }

    // The per-faction fight map collapses to scalar vent weights until a per-faction threat consumer
    // exists; the full map stays authored on NPCData for that day.
    FMythicPersonalityFragment Personality;
    if (NPCData.FlightOrFightOverrides.Num() > 0) {
        float Sum = 0.0f;
        for (const TPair<FGameplayTag, float> &Pair : NPCData.FlightOrFightOverrides) {
            Sum += Pair.Value;
        }
        const float Fight = FMath::Clamp(Sum / NPCData.FlightOrFightOverrides.Num(), 0.0f, 1.0f);
        Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)] = Fight;
        Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Flee)] = 1.0f - Fight;
    }

    FMythicCellCoord HomeCell;
    if (const UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
        HomeCell = Grid->WorldToCell(GetActorLocation());
    }

    CognitiveBrain->InitializeBrain(FactionId, HomeCell, Personality, FMassEntityHandle());
}

void AMythicNPCCharacter::GrantAttackAbility() {
    const TSubclassOf<UMythicGameplayAbility> RoleAttackAbility = GetAttackAbility();
    if (!HasAuthority() || !AbilitySystemComponent || !RoleAttackAbility) {
        return;
    }
    if (AttackAbilityHandle.IsValid() && AbilitySystemComponent->FindAbilitySpecFromHandle(AttackAbilityHandle)) {
        return;
    }
    if (!AttackEnded.IsValid()) {
        AttackEnded = AbilitySystemComponent->OnAbilityEnded.AddWeakLambda(this, [this](const FAbilityEndedData &Data) {
            if (Data.AbilitySpecHandle == AttackAbilityHandle) ReleaseStrike();
        });
    }
    AttackAbilityHandle = AbilitySystemComponent->GiveAbility(
        FGameplayAbilitySpec(RoleAttackAbility.GetDefaultObject(), 1, INDEX_NONE, this));
}

void AMythicNPCCharacter::CapturePristineAttributeBases() {
    if (!HasAuthority() || !AbilitySystemComponent
        || bPristineAttributeBasesCaptured) {
        return;
    }

    TArray<FGameplayAttribute> Attributes;
    AbilitySystemComponent->GetAllAttributes(Attributes);
    PristineAttributeBases.Empty(Attributes.Num());
    for (const FGameplayAttribute &Attribute : Attributes) {
        if (!Attribute.IsValid()
            || !AbilitySystemComponent->HasAttributeSetForAttribute(Attribute)) {
            continue;
        }
        const float Base =
            AbilitySystemComponent->GetNumericAttributeBase(Attribute);
        if (FMath::IsFinite(Base)) {
            PristineAttributeBases.Add(Attribute, Base);
        }
    }
    bPristineAttributeBasesCaptured = !PristineAttributeBases.IsEmpty();
    if (!bPristineAttributeBasesCaptured) {
        UE_LOG(Myth, Error,
               TEXT("AMythicNPCCharacter::CapturePristineAttributeBases found no GAS attributes on %s."),
               *GetNameSafe(this));
    }
}

void AMythicNPCCharacter::RestorePristineAttributeBases() {
    if (!HasAuthority() || !AbilitySystemComponent
        || !bPristineAttributeBasesCaptured) {
        return;
    }
    for (const TPair<FGameplayAttribute, float> &Pair :
         PristineAttributeBases) {
        if (Pair.Key.IsValid()
            && AbilitySystemComponent->HasAttributeSetForAttribute(Pair.Key)
            && FMath::IsFinite(Pair.Value)) {
            AbilitySystemComponent->SetNumericAttributeBase(Pair.Key,
                                                            Pair.Value);
        }
    }
}

void AMythicNPCCharacter::ResetAbilityGrants() {
    auto &ASC = *AbilitySystemComponent;
    const auto &Grants = ASC.GetActivatableAbilities();
    FGameplayAbilitySpec *Attack = AttackAbilityHandle.IsValid() ? ASC.FindAbilitySpecFromHandle(AttackAbilityHandle) : nullptr;
    const auto *Instance = Attack ? Cast<UMythicGameplayAbility>(Attack->GetPrimaryInstance()) : nullptr;
    if (!Instance || Attack->Ability != GetAttackAbility().GetDefaultObject() || Attack->SourceObject.Get() != this
        || Attack->IsActive() || Attack->PendingRemove || Attack->RemoveAfterActivation || Attack->bActivateOnce
        || Attack->Level != 1 || Attack->InputID != INDEX_NONE || !Attack->GetDynamicSpecSourceTags().IsEmpty()
        || !Attack->SetByCallerTagMagnitudes.IsEmpty() || !Instance->CanRemainGrantedWhilePooled()) {
        AttackAbilityHandle = FGameplayAbilitySpecHandle();
        if (!Grants.IsEmpty()) ASC.ClearAllAbilities();
        return;
    }

    Attack->InputPressed = false;
    if (Grants.Num() > 1) {
        FScopedAbilityListLock Scope(ASC);
        for (const auto &Grant : Grants) {
            if (Grant.Handle != AttackAbilityHandle) ASC.ClearAbility(Grant.Handle);
        }
    }
}

void AMythicNPCCharacter::ResetCombatRuntimeStateToPristine() {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return;
    }

    bCombatInitialized = false;
    CastChecked<UMythicAbilitySystemComponent>(AbilitySystemComponent)->ClearAbilityInput();
    AbilitySystemComponent->CancelAllAbilities();
    FMonsterAffixGranter::RemoveMonsterAffixes(AbilitySystemComponent,
                                               MonsterAffixHandles);
    AbilitySystemComponent->RemoveActiveEffects(FGameplayEffectQuery());
    ResetAbilityGrants();
    AbilitySystemComponent->RemoveAllGameplayCues();

    FGameplayTagContainer OwnedTags;
    AbilitySystemComponent->GetOwnedGameplayTags(OwnedTags);
    for (const FGameplayTag &Tag : OwnedTags) {
        AbilitySystemComponent->SetLooseGameplayTagCount(Tag, 0);
    }

    DefaultEffectHandles.Reset();
    CombatScalingHandle.Invalidate();
    MonsterAffixHandles.Reset();
    RestorePristineAttributeBases();
}

bool AMythicNPCCharacter::HasCanonicalCombatAttributeSets() const {
    return AbilitySystemComponent
        && AbilitySystemComponent->GetSet<UMythicAttributeSet_Life>()
        && AbilitySystemComponent->GetSet<UMythicAttributeSet_Offense>()
        && AbilitySystemComponent->GetSet<UMythicAttributeSet_Defense>()
        && AbilitySystemComponent->GetSet<UMythicAttributeSet_Utility>()
        && AbilitySystemComponent->GetSet<UMythicAttributeSet_Survival>();
}

bool AMythicNPCCharacter::CommitCombatInitializationForEmbodiment() {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return false;
    }
    if (bCombatInitialized) {
        return true;
    }

    InitializeASC();
    if (!bPristineAttributeBasesCaptured || !HasCanonicalCombatAttributeSets()) {
        UE_LOG(Myth, Error,
               TEXT("Combat commit rejected %s: every combat entity requires canonical Life, Offense, Defense, Utility and Survival AttributeSets."),
               *GetNameSafe(this));
        return false;
    }

    ResetCombatRuntimeStateToPristine();

    auto RollBackCommit = [this]() -> bool {
        ResetCombatRuntimeStateToPristine();
        SetActorHiddenInGame(true);
        SetActorEnableCollision(false);
        SetActorTickEnabled(false);
        ParkMovementForPool();
        return false;
    };

    auto ApplyAuthoredEffect = [this](
                                   const TSubclassOf<UGameplayEffect> &Effect,
                                   const bool bExpectActiveHandle) -> bool {
        if (!Effect) {
            UE_LOG(Myth, Error,
                   TEXT("Combat commit rejected %s: DefaultGameplayEffects contains a null entry."),
                   *GetNameSafe(this));
            return false;
        }
        FGameplayEffectContextHandle Context =
            AbilitySystemComponent->MakeEffectContext();
        Context.AddSourceObject(this);
        const FGameplayEffectSpecHandle Spec =
            AbilitySystemComponent->MakeOutgoingSpec(Effect, 1.0f, Context);
        if (!Spec.IsValid()) {
            UE_LOG(Myth, Error,
                   TEXT("Combat commit rejected %s: could not construct %s."),
                   *GetNameSafe(this), *GetNameSafe(Effect.Get()));
            return false;
        }
        const FActiveGameplayEffectHandle Applied =
            AbilitySystemComponent->ApplyGameplayEffectSpecToSelf(
                *Spec.Data.Get());
        if (bExpectActiveHandle && !Applied.IsValid()) {
            UE_LOG(Myth, Error,
                   TEXT("Combat commit rejected %s: persistent effect %s did not produce an active handle."),
                   *GetNameSafe(this), *GetNameSafe(Effect.Get()));
            return false;
        }
        if (Applied.IsValid()) {
            DefaultEffectHandles.Add(Applied);
        }
        return true;
    };

    // Authoritative order is binding: base values first, rolled proficiencies second, then all derived layers.
    for (const TSubclassOf<UGameplayEffect> &Effect :
         DefaultGameplayEffects) {
        const UGameplayEffect *EffectCDO = Effect.GetDefaultObject();
        if (!EffectCDO
            || EffectCDO->DurationPolicy
                   != EGameplayEffectDurationType::Instant) {
            continue;
        }
        if (!ApplyAuthoredEffect(Effect, false)) {
            return RollBackCommit();
        }
    }

    for (const FRolledAttributeSpec &Roll : NPCData.Proficiencies) {
        if (!Roll.Attribute.IsValid()
            || !AbilitySystemComponent->HasAttributeSetForAttribute(
                Roll.Attribute)) {
            continue;
        }
        if (const float *Pristine =
                PristineAttributeBases.Find(Roll.Attribute)) {
            const float Baseline =
                AbilitySystemComponent->GetNumericAttributeBase(
                    Roll.Attribute);
            if (!FMath::IsNearlyEqual(Baseline, *Pristine)) {
                UE_LOG(Myth, Warning,
                       TEXT("%s composes both an authored instant baseline (%.2f) and an NPC proficiency on %s; verify that this explicit composition is intended."),
                       *GetNameSafe(this), Baseline,
                       *Roll.Attribute.GetName());
            }
        }
    }
    SeedAttributesFromData();

    for (const TSubclassOf<UGameplayEffect> &Effect :
         DefaultGameplayEffects) {
        const UGameplayEffect *EffectCDO = Effect.GetDefaultObject();
        if (!EffectCDO) {
            return RollBackCommit();
        }
        if (EffectCDO->DurationPolicy
            == EGameplayEffectDurationType::Instant) {
            continue;
        }
        if (!ApplyAuthoredEffect(Effect, true)) {
            return RollBackCommit();
        }
    }

    GrantAttackAbility();
    ApplyCombatScaling(false);
    if (!CombatScalingHandle.IsValid()) {
        UE_LOG(Myth, Error,
               TEXT("Combat commit rejected %s: canonical combat scaling failed to apply."),
               *GetNameSafe(this));
        return RollBackCommit();
    }

    PublishIdentityTags();
    if (!NPCData.Traits.IsEmpty()) {
        AbilitySystemComponent->AddLooseGameplayTags(NPCData.Traits);
    }
    ApplyMonsterAffixes();

    const FGameplayAttribute MaxHealthAttribute =
        UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const FGameplayAttribute HealthAttribute =
        UMythicAttributeSet_Life::GetHealthAttribute();
    const float MaximumHealth =
        AbilitySystemComponent->GetNumericAttribute(MaxHealthAttribute);
    // MaxHealth is assigned by the authored baseline, derivation and scaling layers above. The AttributeSet's
    // one-point corruption floor is not an NPC lifecycle sentinel: rejecting an actor because evaluation reached
    // that floor only hides the calculation defect and repeatedly re-runs it on the next pool attempt.
    if (!FMath::IsFinite(MaximumHealth) || MaximumHealth <= 0.0f) {
        UE_LOG(Myth, Error,
               TEXT("Combat commit rejected %s: the completed authored vitality pipeline produced non-positive or non-finite MaxHealth %.3f."),
               *GetNameSafe(this), MaximumHealth);
        return RollBackCommit();
    }

    if (LifeAttributes) {
        LifeAttributes->ResetForRespawn();
    }
    if (LifeComponent) {
        LifeComponent->RestoreAfterDeath();
    }

    const float FinalHealth =
        AbilitySystemComponent->GetNumericAttribute(HealthAttribute);
    if (!FMath::IsFinite(FinalHealth) || FinalHealth <= 0.0f
        || !FMath::IsNearlyEqual(FinalHealth, MaximumHealth, 0.01f)) {
        UE_LOG(Myth, Error,
               TEXT("Combat commit rejected %s: final vitality is %.3f / %.3f."),
               *GetNameSafe(this), FinalHealth, MaximumHealth);
        return RollBackCommit();
    }

    bCombatInitialized = true;
    return true;
}

void AMythicNPCCharacter::ApplyMonsterAffixes() {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return;
    }

    if (!MonsterAffixHandles.IsEmpty()) {
        FMonsterAffixGranter::RemoveMonsterAffixes(AbilitySystemComponent, MonsterAffixHandles);
    }

    const TArray<FGameplayTag> Selected = ResolveIndividualAffixes();
    if (!Selected.IsEmpty()) {
        MonsterAffixHandles = FMonsterAffixGranter::GrantMonsterAffixes(AbilitySystemComponent, Selected, MonsterAffixPool);
    }
}

TArray<FGameplayTag> AMythicNPCCharacter::ResolveIndividualAffixes() const {
    const int32 EnemyTierInt = GetAITierInt(EnemyTier);
    if (EnemyTierInt <= 1) {
        return {};
    }

    uint8 Danger = static_cast<uint8>(EMythicDangerTier::Safe);
    if (const UMythicLivingWorldSubsystem *LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
        if (const UMythicTerritoryGrid *Grid = LW->GetTerritoryGrid()) {
            Danger = static_cast<uint8>(Grid->GetCellDangerTier(Grid->WorldToCell(GetActorLocation())));
        }
    }

    const int32 Budget = FMonsterAffixSelector::ComputeAffixBudget(EnemyTierInt, Danger);
    if (Budget <= 0) {
        return {};
    }

    const TArray<FMonsterAffixDef> &Pool =
        (MonsterAffixPool && MonsterAffixPool->Defs.Num() > 0) ? MonsterAffixPool->Defs : UMonsterAffixPool::GetDefaultPool();

    const FMythicEntityId EntityId = GetCombatEntityId();
    if (!EntityId.IsValid()) return {};
    FRandomStream Rng(static_cast<int32>(GetTypeHash(EntityId)));

    return FMonsterAffixSelector::Select(EnemyTierInt, Danger, Budget, Pool, Rng);
}

FGameplayTag AMythicNPCCharacter::GetKindTag() const {
    return UMythicIdentitySettings::Get().RoleKind;
}

void AMythicNPCCharacter::PublishIdentityTags() {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return;
    }

    auto PublishOnce = [this](const FGameplayTag &Tag) {
        if (Tag.IsValid() && !AbilitySystemComponent->HasMatchingGameplayTag(Tag)) {
            AbilitySystemComponent->AddLooseGameplayTag(Tag);
        }
    };

    PublishOnce(CreatureKind);
    PublishOnce(GetKindTag());
    PublishOnce(EnemyTier);

    // CodexBestiaryKey is the explicit override and the mapper reads it first. Without the type published too,
    // there was nothing to derive from when no override was authored - which was every NPC, since the key is
    // assigned nowhere - so every humanoid kill credited the generic page.
    PublishOnce(NPCData.NPCType);
    PublishOnce(CodexBestiaryKey);
}

FMythicEntityId AMythicNPCCharacter::GetCombatEntityId() const {
    return NPCData.EntityId.IsValid() || !EntityPresentationComponent
        ? NPCData.EntityId : EntityPresentationComponent->GetAuthorityEntityId();
}

float AMythicNPCCharacter::ResolveStableScalingPercentile(
    const uint32 Salt) const {
    const FMythicEntityId StableEntityId = GetCombatEntityId();
    if (!StableEntityId.IsValid()) {
        UE_LOG(Myth, Error,
               TEXT("%s has no typed logical entity identity for deterministic combat scaling; using the neutral percentile."),
               *GetNameSafe(this));
        return 0.5f;
    }

    const uint32 Seed =
        HashCombineFast(GetTypeHash(StableEntityId), Salt);
    FRandomStream Stream(static_cast<int32>(Seed));
    return Stream.FRand();
}

void AMythicNPCCharacter::ApplyCombatScaling(
    const bool bPreserveHealthRatio) {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return;
    }

    const FGameplayAttribute HealthAttribute =
        UMythicAttributeSet_Life::GetHealthAttribute();
    const FGameplayAttribute MaxHealthAttribute =
        UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const float PreviousHealth =
        AbilitySystemComponent->GetNumericAttribute(HealthAttribute);
    const float PreviousMaximumHealth =
        AbilitySystemComponent->GetNumericAttribute(MaxHealthAttribute);
    const bool bRestoreHealthRatio = bPreserveHealthRatio
        && bCombatInitialized && FMath::IsFinite(PreviousHealth)
        && FMath::IsFinite(PreviousMaximumHealth)
        && PreviousMaximumHealth > UE_SMALL_NUMBER;
    const bool bWasDead = bRestoreHealthRatio && PreviousHealth <= 0.0f;
    const float PreviousHealthRatio = bRestoreHealthRatio
        ? FMath::Clamp(PreviousHealth / PreviousMaximumHealth, 0.0f, 1.0f)
        : 1.0f;

    if (EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityBeginAbilitySystemProjectionBatch();
    }

    int32 PartySize = 1;
    float WorldHealthMult = 1.0f;
    float WorldDamageMult = 1.0f;
    if (const UWorld *World = GetWorld()) {
        if (const AMythicGameState *GS = World->GetGameState<AMythicGameState>()) {
            PartySize = GS->PlayerArray.Num();
            if (const UWorldTierAttributes *WTA = GS->WorldTierAttributes) {
                WorldHealthMult = WTA->GetEnemyHealthMultiplier();
                WorldDamageMult = WTA->GetEnemyDamageMultiplier();
            }
        }
    }

    const FVector2D PartyWorldMult = FMythicEnemyScaling::ComputeStatMultiplier(
        PartySize, PerExtraMemberHealth, PerExtraMemberDamage, WorldHealthMult, WorldDamageMult);
    const FMythicTierScaling Tier = FMythicEnemyScaling::GetTierScaling(EnemyTier);

    // The level half: sample a stable percentile of the GameState's min/max curves. The percentile belongs to the
    // typed logical entity, so a live tier/party update or a different pooled body never rerolls that NPC.
    //
    // Combatants only. A living world spawns merchants, farmers and wanderers from these same pools, and their
    // disposition is flee-or-talk, not fight - an authored attack ability is what marks an entity as combat-trained, so a
    // civilian keeps its authored stats no matter how dangerous its home territory is. CombatLevel
    // still stamps on everyone: it is world context (loot, trade stock, XP), not a threat statement.
    float LevelHealthMult = 1.0f;
    float LevelDamageMult = 1.0f;
    if (const UWorld *World = GetAttackAbility() ? GetWorld() : nullptr) {
        if (const AMythicGameState *GS = World->GetGameState<AMythicGameState>()) {
            if (!bScalingPercentilesInitialized) {
                HealthLevelPercentile =
                    ResolveStableScalingPercentile(0x48EA17u);
                DamageLevelPercentile =
                    ResolveStableScalingPercentile(0xD4A6E3u);
                bScalingPercentilesInitialized = true;
            }
            const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
            const float Level = static_cast<float>(FMath::Max(1, NPCData.CombatLevel));
            const float HealthTailGrowth =
                Settings ? Settings->CombatantHealthTailGrowth : 0.0f;
            const float DamageTailGrowth =
                Settings ? Settings->CombatantDamageTailGrowth : 0.0f;
            const float HealthLow = MythicCombat::SampleOpenEnded(GS->HealthMinCurveRowHandle, Level, HealthTailGrowth);
            const float HealthHigh = MythicCombat::SampleOpenEnded(GS->HealthMaxCurveRowHandle, Level, HealthTailGrowth);
            const float DamageLow = MythicCombat::SampleOpenEnded(GS->DamageMinCurveRowHandle, Level, DamageTailGrowth);
            const float DamageHigh = MythicCombat::SampleOpenEnded(GS->DamageMaxCurveRowHandle, Level, DamageTailGrowth);
            LevelHealthMult = FMath::Lerp(
                FMath::Min(HealthLow, HealthHigh),
                FMath::Max(HealthLow, HealthHigh),
                HealthLevelPercentile);
            LevelDamageMult = FMath::Lerp(
                FMath::Min(DamageLow, DamageHigh),
                FMath::Max(DamageLow, DamageHigh),
                DamageLevelPercentile);
        }
    }

    const float UnvalidatedHealthMult =
        static_cast<float>(PartyWorldMult.X) * Tier.HealthMult
        * LevelHealthMult;
    const float UnvalidatedDamageMult =
        static_cast<float>(PartyWorldMult.Y) * Tier.DamageMult
        * LevelDamageMult;
    const float HealthMult =
        FMath::IsFinite(UnvalidatedHealthMult)
            && UnvalidatedHealthMult > 0.0f
        ? UnvalidatedHealthMult
        : 1.0f;
    const float DamageMult =
        FMath::IsFinite(UnvalidatedDamageMult)
            && UnvalidatedDamageMult > 0.0f
        ? UnvalidatedDamageMult
        : 1.0f;

    if (CombatScalingHandle.IsValid()) {
        AbilitySystemComponent->RemoveActiveGameplayEffect(CombatScalingHandle);
        CombatScalingHandle.Invalidate();
    }
    FGameplayEffectContextHandle Ctx = AbilitySystemComponent->MakeEffectContext();
    Ctx.AddSourceObject(this);
    const FGameplayEffectSpecHandle Spec =
        AbilitySystemComponent->MakeOutgoingSpec(UMythicGE_CombatScaling::StaticClass(), 1.0f, Ctx);
    if (Spec.IsValid()) {
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_HEALTH, HealthMult);
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_DAMAGE, DamageMult);
        CombatScalingHandle = AbilitySystemComponent->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
    }

    if (bRestoreHealthRatio && CombatScalingHandle.IsValid()) {
        const float NewMaximumHealth =
            AbilitySystemComponent->GetNumericAttribute(MaxHealthAttribute);
        if (FMath::IsFinite(NewMaximumHealth)
            && NewMaximumHealth > UE_SMALL_NUMBER) {
            AbilitySystemComponent->SetNumericAttributeBase(
                HealthAttribute,
                bWasDead ? 0.0f : NewMaximumHealth * PreviousHealthRatio);
        }
    }

    if (LifeComponent) {
        if (!bBaseXPRewardCaptured) {
            BaseXPReward = LifeComponent->XPReward;
            bBaseXPRewardCaptured = true;
        }
        LifeComponent->XPReward = BaseXPReward * Tier.XpMult;
    }

    if (EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityEndAbilitySystemProjectionBatch();
    }
}

void AMythicNPCCharacter::ReleaseStrike() {
    if (!EntityPresentationComponent) return;
    if (auto *Decisions = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>()) {
        Decisions->ReleaseStrike(EntityPresentationComponent->GetAuthorityEntityId());
    }
}

bool AMythicNPCCharacter::HasStrikeSlot(const AActor *Target) const {
    if (!HasAuthority() || EngagedTarget != Target || !EngagementTarget.IsValid() || !EntityPresentationComponent
        || !EntityPresentationComponent->GetPresentationInstance().IsValid()) return false;
    const auto *Decisions = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    return Decisions && Decisions->GetEngagements().Holds(EntityPresentationComponent->GetAuthorityEntityId(),
        EngagementTarget.Component->GetAuthorityEntityId());
}

bool AMythicNPCCharacter::TryActivateAttack() {
    if (!HasAuthority() || !bCombatInitialized || !AbilitySystemComponent || !AttackAbilityHandle.IsValid()
        || !EntityPresentationComponent || !EntityPresentationComponent->GetPresentationInstance().IsValid()
        || !IsValid(EngagedTarget) || !EngagementTarget.IsValid()) return false;
    auto *Decisions = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const auto *Attack = AbilitySystemComponent->FindAbilitySpecFromHandle(AttackAbilityHandle);
    if (!Decisions || !Attack || !Attack->Ability || Attack->IsActive()) return false;

    const FVector TargetLocation = EngagedTarget->GetActorLocation();
    const FVector OffsetFromTarget = GetActorLocation() - TargetLocation;
    EMythicStrikeRole StrikeRole = EMythicStrikeRole::Ranged;
    if (!Attack->Ability->GetAssetTags().HasTag(GetDefault<UMythicDecisionSettings>()->RangedReach)) {
        StrikeRole = FVector::DotProduct(OffsetFromTarget, EngagedTarget->GetActorForwardVector()) < 0.
            ? EMythicStrikeRole::Flank : EMythicStrikeRole::Melee;
    }
    const auto &Subject = *EngagementTarget.Component.Get();
    const auto Action = Decisions->RequestStrike(EntityPresentationComponent->GetAuthorityEntityId(),
        Subject.GetAuthorityEntityId(), StrikeRole, Subject.GetPublicIdentitySnapshot().PublicIdentityDefinitionId);
    if (Action != EMythicEngagementAction::Strike) {
        if (auto *AI = Cast<AMythicAIController>(GetController())) {
            if (Action == EMythicEngagementAction::Wait) {
                AI->ClearFocus(EAIFocusPriority::Gameplay);
            } else {
                AI->SetFocus(EngagedTarget);
                if (Action == EMythicEngagementAction::Circle && AI->GetMoveStatus() != EPathFollowingStatus::Moving) {
                    const FVector Tangent = FVector::CrossProduct(OffsetFromTarget, FVector::UpVector);
                    AI->MoveToLocation(TargetLocation + Tangent);
                }
            }
        }
        return false;
    }
    if (AbilitySystemComponent->TryActivateAbility(AttackAbilityHandle)) {
        if (!IsA<AMythicCreatureCharacter>()) {
            MythicMassRowEvents::RecordForActor(*this, EMythicMassRowEventKind::Swing, static_cast<uint8>(StrikeRole));
        }
        return true;
    }
    ReleaseStrike();
    return false;
}

void AMythicNPCCharacter::SeedAttributesFromData() {
    if (!HasAuthority() || !AbilitySystemComponent) {
        return;
    }

    for (FRolledAttributeSpec &Roll : NPCData.Proficiencies) {
        if (!Roll.Attribute.IsValid()) {
            UE_LOG(Myth, Error, TEXT("AMythicNPCCharacter::SeedAttributesFromData: invalid attribute on %s; skipping spec."),
                   *GetNameSafe(this));
            continue;
        }

        if (!AbilitySystemComponent->HasAttributeSetForAttribute(Roll.Attribute)) {
            UE_LOG(Myth, Warning, TEXT("AMythicNPCCharacter::SeedAttributesFromData: %s has no attribute set for %s; skipping seed."),
                   *GetNameSafe(this), *Roll.Attribute.GetName());
            continue;
        }

        AbilitySystemComponent->ApplyModToAttribute(Roll.Attribute, Roll.Definition.Modifier, Roll.Value);
    }
}

void AMythicNPCCharacter::OnReturnedToPool() {
    if (!HasAuthority() || !ReleaseLinkedBody(false)) {
        return;
    }
    if (!RetireResidentInventory()) return;
    PresentationLifecycle = EPresentationLifecycle::Pooled;
    bDirectAuthoredBodyActive = false;

    // Revoke presentation first while the old handle still resolves for owner-grant cleanup.
    if (EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
    }
    EngagementTarget.Reset();
    EngagedTarget = nullptr;
    CurrentActivityTag = FGameplayTag();
    Appearance = FMythicAppearance();

    if (LifeComponent) {
        LifeComponent->UninitializeFromAbilitySystem();
    }
    if (DefenseAttributes) DefenseAttributes->ClearBuildupDeadlines();
    ResetCombatRuntimeStateToPristine();

    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearAllTimersForObject(this);
        if (AController *AIController = GetController()) {
            World->GetTimerManager().ClearAllTimersForObject(AIController);
            // Retain the controller for the next wake; without this the recycled NPC comes back
            // controller-less and the old controller leaks in the world.
            PooledController = AIController;
            AIController->UnPossess();
        }
    }

    if (CognitiveBrain) {
        CognitiveBrain->StopThinking();
        CognitiveBrain->ResetForReuse();
    }

    // Pooled actors must not linger in the world: invisible, intangible, and parked until reuse.
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    ParkMovementForPool();
    ClearAmbientAppearance();
    SetMeshParked(true);

    bScalingPercentilesInitialized = false;
    HealthLevelPercentile = 0.5f;
    DamageLevelPercentile = 0.5f;
    NPCData.ClearAll();
    SyncIrisPoolExclusion();
}

void AMythicNPCCharacter::SleepToPool() {
    if (!HasAuthority()) {
        return;
    }

    OnReturnedToPool();
}

void AMythicNPCCharacter::WakeFromPool() {
    if (!HasAuthority()) {
        return;
    }
    PresentationLifecycle = EPresentationLifecycle::Managed;
    SetMeshParked(false);

    InitializeASC();

    if (!bMassEmbodimentSpawn) {
        RestoreEmbodimentController();
    }

    ParkMovementForPool();
}

void AMythicNPCCharacter::ConfigureMassEmbodimentSpawn(bool bConditionOnly) {
    if (!HasAuthority()) {
        return;
    }
    bMassEmbodimentSpawn = true;
    if (bConditionOnly) bReplicates = false;
    bNetLoadOnClient = false;
    AutoPossessAI = EAutoPossessAI::Disabled;
    if (USkeletalMeshComponent* DriverMesh = GetMesh(); DriverMesh && IsNetMode(NM_DedicatedServer)) {
        // Server bodies start hidden. Evaluate their gameplay pose on the first animation tick.
        DriverMesh->bUseRefPoseOnInitAnim = true;
    }
    PresentationLifecycle = EPresentationLifecycle::Managed;
}

bool AMythicNPCCharacter::RestoreEmbodimentController() {
    if (GetController()) {
        return true;
    }

    static const FTopLevelAssetPath LegacyDummyController(FName(TEXT("/Game/Mythic/AI/NPCs/Dummy/NPC_Dummy")), FName(TEXT("NPC_Dummy_C")));
    TSubclassOf<AController> DesiredController = AIControllerClass;
    if (bAmbientMassController && DesiredController && DesiredController->GetClassPathName() == LegacyDummyController) {
        DesiredController = AMythicNPCAIController::StaticClass();
    }
    AController *Retained = PooledController.Get();
    PooledController.Reset();
    if (Retained && (!bMassEmbodimentSpawn || Retained->GetClass() == DesiredController.Get())) {
        Retained->Possess(this);
    } else {
        if (Retained) {
            Retained->Destroy();
        }
        TGuardValue<TSubclassOf<AController>> ControllerClass(AIControllerClass, DesiredController);
        SpawnDefaultController();
    }
    return !DesiredController || GetController();
}

void AMythicNPCCharacter::PrepareForEmbodiment() {
    if (!HasAuthority()) {
        return;
    }
    if (!RetireResidentInventory()) return;
    PresentationLifecycle = EPresentationLifecycle::Managed;
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    if (EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
    }
    ClearAmbientAppearance();
    EngagementTarget.Reset();
    EngagedTarget = nullptr;
    CurrentActivityTag = FGameplayTag();
    Appearance = FMythicAppearance();
    WakeFromPool();
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    SyncIrisPoolExclusion();
}

FMassEntityHandle AMythicNPCCharacter::GetMassSource() const {
    return CognitiveBrain ? CognitiveBrain->GetSourceEntity() : FMassEntityHandle{};
}

bool AMythicNPCCharacter::ActivatePreparedEmbodiment() {
    if (!HasAuthority() || bMassEmbodimentSpawn || BodyLink.IsSet() || !EntityPresentationComponent) return false;
    const auto Prepared = EntityPresentationComponent->GetAuthorityEntityId();
    if (!Prepared.IsValid() || (NPCData.EntityId.IsValid() && Prepared != NPCData.EntityId)) return false;
    NPCData.EntityId = Prepared;
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    if (!Living || !Living->CanBindIdentity(GetWorld())) return ActivatePreparedEmbodiment(nullptr);
    const auto *Registry = Living->GetPersistentNPCRegistry();
    const auto *Record = Registry ? Registry->FindIdentityRecord(NPCData.EntityId) : nullptr;
    const auto *Grid = Living->GetTerritoryGrid();
    if (!Record || Record->IsPermaDead() || !Grid) return false;
    FMythicIdentityFragment Identity;
    Identity.EntityId = NPCData.EntityId;
    Identity.NameSeed = Record->NameSeed;
    Identity.Cell = Grid->WorldToCell(GetActorLocation());
    if (CognitiveBrain) Identity.Faction = CognitiveBrain->GetFaction();
    return ActivateLinkedBody(Identity);
}

bool AMythicNPCCharacter::ActivateLinkedBody(const FMythicIdentityFragment &Identity) {
    if (!HasAuthority() || !CognitiveBrain || BodyLink.IsSet() || !Identity.EntityId.IsValid() || Identity.EntityId != NPCData.EntityId) return false;
    auto *World = GetWorld();
    auto *Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    if (!Mass || !Living || Living->GetWorld() != World) return false;
    auto &Manager = Mass->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands()) return false;
    const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct()};
    BodyLink = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(BodyLink) = Identity;
    if (auto *Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>()) {
        Census->SyncEntity(Manager, BodyLink);
    }
    CognitiveBrain->BindSourceEntity(BodyLink);
    if (Living->ActivateEmbodiedActor(BodyLink, this)) return true;
    ReleaseLinkedBody(true);
    return false;
}

bool AMythicNPCCharacter::ReleaseLinkedBody(bool bDiscard) {
    if (!BodyLink.IsSet()) return true;
    auto *World = GetWorld();
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const auto Link = BodyLink;
    if (Living && Living->GetWorld() == World && Living->FindEmbodiedActor(Link) == this) {
        if (bDiscard || !World || World->bIsTearingDown) Living->UnregisterEmbodiedActor(Link);
        else if (!Living->ReleaseEmbodiedActor(Link, this, EMythicBodyRelease::Detach)) return false;
    }
    // GAS can end the actor while settling a queued hit.
    if (BodyLink != Link) return true;
    BodyLink.Reset();
    if (CognitiveBrain && CognitiveBrain->GetSourceEntity() == Link) CognitiveBrain->BindSourceEntity({});
    auto *Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    if (Mass && !World->bIsTearingDown) {
        auto &Manager = Mass->GetMutableEntityManager();
        if (Manager.IsEntityValid(Link)) {
            if (Manager.RequiresDeferredCommands()) Manager.Defer().DestroyEntity(Link);
            else Manager.DestroyEntity(Link);
        }
    }
    return true;
}

bool AMythicNPCCharacter::RestorePreparedCondition(const FMythicCondition &Condition) {
    return HasAuthority() && Condition.Subject == NPCData.EntityId && CommitCombatInitializationForEmbodiment()
        && Condition.Restore(*CastChecked<UMythicAbilitySystemComponent>(AbilitySystemComponent));
}

bool AMythicNPCCharacter::ActivatePreparedEmbodiment(const FMythicCondition *Condition) {
    if (!HasAuthority() || !EntityPresentationComponent || (bMassEmbodimentSpawn && !Condition)
        || !EntityPresentationComponent->GetAuthorityEntityId().IsValid()
        || (ResidentInventory && ResidentInventoryEntityId != NPCData.EntityId)
        || GetPreparedBodyStatus() != EMythicNPCBodyStatus::Ready) {
        return false;
    }
    PresentationLifecycle = EPresentationLifecycle::Managed;
    FMythicCondition Fresh;
    if (!Condition) {
        Fresh.Subject = NPCData.EntityId;
        Fresh.WrittenAt = UMythicClockSubsystem::Now(*GetWorld());
        Condition = &Fresh;
    }
    if (!RestorePreparedCondition(*Condition)) return false;
    if (bMassEmbodimentSpawn && !RestoreEmbodimentController()) {
        return false;
    }

    // Bind only after final attributes exist. The presentation component then publishes one coherent initial
    // vitality/status snapshot when the prepared embodiment becomes active.
    EntityPresentationComponent->AuthorityBindAbilitySystem(
        AbilitySystemComponent);
    if (!EntityPresentationComponent->AuthorityActivateEmbodiment()) {
        return false;
    }
    if (CognitiveBrain) {
        CognitiveBrain->StartThinking();
    }
    RestoreMovementFromPool();
    SetActorTickEnabled(PrimaryActorTick.bCanEverTick);
    SetActorEnableCollision(true);
    SetActorHiddenInGame(false);
    ApplyNetRate();
    ForceNetUpdate();
    SyncIrisPoolExclusion();
    return true;
}

void AMythicNPCCharacter::ApplyNetRate() {
    if (!HasAuthority()) {
        return;
    }
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const UMythicLivingWorldSettings *Settings = LivingWorld ? LivingWorld->GetSettings() : nullptr;
    if (!Settings) {
        return;
    }
    const bool bEngaged = IsValid(EngagedTarget) || IsPlayerControlled();
    const float Rate = bEngaged ? Settings->EngagedNetUpdateFrequency : Settings->AmbientNetUpdateFrequency;
    NetPriority = bEngaged ? Settings->EngagedNetPriority : Settings->AmbientNetPriority;
    if (GetNetUpdateFrequency() == Rate) {
        return;
    }
    SetNetUpdateFrequency(Rate);
    if (bEngaged) {
        ForceNetUpdate();
    }
}

const FGuid &AMythicNPCCharacter::GetNPCId() const {
    return this->NPCData.NPCId;
}

const FGameplayTag &AMythicNPCCharacter::GetNPCType() const {
    return this->NPCData.NPCType;
}

AMythicNPCCharacter::AMythicNPCCharacter(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) {
    AmbientAppearanceRenderer = CreateDefaultSubobject<UMythicAppearanceRenderer>(TEXT("AmbientAppearanceRenderer"));
    AmbientAppearanceRenderer->UsePreparedAmbientBody();
    PrimaryActorTick.bCanEverTick = false;

    AbilitySystemComponent = CreateDefaultSubobject<UMythicAbilitySystemComponent>("AbilitySystemComponent");
    AbilitySystemComponent->SetIsReplicated(true);
    AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);

    LifeAttributes = CreateDefaultSubobject<UMythicAttributeSet_Life>("LifeAttributes");
    DefenseAttributes = CreateDefaultSubobject<UMythicAttributeSet_Defense>("DefenseAttributes");
    OffenseAttributes = CreateDefaultSubobject<UMythicAttributeSet_Offense>("OffenseAttributes");
    UtilityAttributes = CreateDefaultSubobject<UMythicAttributeSet_Utility>("UtilityAttributes");
    SurvivalAttributes = CreateDefaultSubobject<UMythicAttributeSet_Survival>(TEXT("SurvivalAttributes"));

    EnemyTier = AI_TIER_NORMAL;

    CreatureKind = AI_KIND_HUMANOID;

    CognitiveBrain = CreateDefaultSubobject<UMythicCognitiveBrainComponent>("CognitiveBrain");

    LifeComponent = CreateDefaultSubobject<UMythicLifeComponent>("LifeComponent");

    EntityPresentationComponent =
        CreateDefaultSubobject<UMythicEntityPresentationComponent>(
            TEXT("EntityPresentationComponent"));

    AIControllerClass = AMythicNPCAIController::StaticClass();
    AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;

    // ACharacter defaults bUseControllerRotationYaw to true, so AAIController::Tick rotates the pawn through
    // APawn::FaceRotation. That write does not replay during movement re-simulation, and on any pawn whose Blueprint
    // also sets bOrientRotationToMovement the two fight every frame: FaceRotation snaps yaw to the control rotation
    // and PhysicsRotation turns it straight back toward velocity. Taking facing from the movement component instead
    // leaves one authority, inside PerformMovement.
    bUseControllerRotationYaw = false;
    bUseControllerRotationPitch = false;
    bUseControllerRotationRoll = false;

    if (UCharacterMovementComponent *CMC = GetCharacterMovement()) {
        // Blueprints that set bOrientRotationToMovement still win: PhysicsRotation checks that flag first.
        CMC->bUseControllerDesiredRotation = true;
    }

    if (UCapsuleComponent *Capsule = GetCapsuleComponent()) {
        Capsule->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    }

    if (USkeletalMeshComponent *MeshComp = GetMesh()) {
        MeshComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
        MeshComp->bEnableUpdateRateOptimizations = true;
    }
}


void AMythicNPCCharacter::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AController *C = Cast<AController>(Interactor);
    if (!C) {
        if (const APawn *P = Cast<APawn>(Interactor)) {
            C = P->GetController();
        }
    }
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(C);
    if (!PC || !PC->IsLocalController()) {
        return;
    }

    if (IsRecruitable()) {
        PC->ServerRecruitNpc(this);
        return;
    }

    PC->ServerRequestNpcDialogue(this);
}

FText AMythicNPCCharacter::SelectDialogueFor(APlayerController *Interactor) const {
    return CognitiveBrain ? CognitiveBrain->SelectDialogue(Interactor) : FText::GetEmpty();
}

void AMythicNPCCharacter::FireBark(const FText &Line, APlayerController *Interactor) {
    OnNpcBark(Line, Interactor);
}

void AMythicNPCCharacter::OpenTradeForLocalController(
    APlayerController *Interactor) {
    if (IsMerchant() && Interactor && Interactor->IsLocalController()) {
        OnTradeOpened(Interactor);
    }
}

const UMythicContextActionDefinition *
AMythicNPCCharacter::ResolveContextActionDefinition(
    const FGameplayTag ActionTag) const {
    if (!ActionTag.IsValid()) {
        return nullptr;
    }
    const UMythicContextActionDefinition *Definitions[] = {
        QuestTurnInContextActionDefinition,
        QuestOfferContextActionDefinition,
        ServiceContextActionDefinition,
        TalkContextActionDefinition,
    };
    for (const UMythicContextActionDefinition *Definition : Definitions) {
        if (IsValid(Definition) && Definition->ActionTag == ActionTag) {
            return Definition;
        }
    }
    return nullptr;
}

bool AMythicNPCCharacter::IsContextActionAvailable(
    AController *RequestingController,
    const UMythicContextActionDefinition *Definition) const {
    const AMythicPlayerController *PlayerController =
        Cast<AMythicPlayerController>(RequestingController);
    if (!HasAuthority() || !PlayerController || !PlayerController->GetPawn()
        || !IsValid(Definition) || !Definition->ActionTag.IsValid()
        || (LifeComponent
            && (LifeComponent->IsDead() || LifeComponent->IsDowned()))
        || IsValid(EngagedTarget)) {
        return false;
    }

    if (Definition == TalkContextActionDefinition) {
        return CognitiveBrain != nullptr;
    }
    if (Definition == ServiceContextActionDefinition) {
        return IsMerchant();
    }

    const UObjectiveTracker *Tracker =
        PlayerController->GetObjectiveTracker();
    if (!Tracker) {
        return false;
    }
    if (Definition == QuestOfferContextActionDefinition) {
        FObjectiveProgress Progress;
        return QuestOffer
            && Tracker->EvaluateObjectiveOffer(QuestOffer, Progress)
                   == EObjectiveOfferResult::Assigned;
    }
    if (Definition == QuestTurnInContextActionDefinition) {
        return Tracker->CanAdvanceNpcInteraction(
            QuestNpcTag, PlayerController->GetInventoryComponent());
    }
    return false;
}

uint32 AMythicNPCCharacter::BuildContextActionRevision(
    const UMythicContextActionDefinition *Definition) const {
    uint32 Revision = Definition
        ? GetTypeHash(Definition->ActionTag) : 0;
    if (EntityPresentationComponent) {
        Revision = HashCombineFast(
            Revision,
            GetTypeHash(EntityPresentationComponent->GetPresentationInstance()));
    }
    return Revision == 0 ? 1 : Revision;
}

bool AMythicNPCCharacter::ValidateContextAction(
    AController *RequestingController, AActor *Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) const {
    OutFailureReason = FGameplayTag();
    const UMythicContextActionDefinition *Definition =
        ResolveContextActionDefinition(ActionTag);
    if (!HasAuthority() || Subject != this || !Definition
        || !RequestingController
        || RequestingController->GetWorld() != GetWorld()) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }
    if (ObservedOfferRevision < 0
        || ObservedOfferRevision > static_cast<int64>(MAX_uint32)
        || static_cast<uint32>(ObservedOfferRevision)
               != BuildContextActionRevision(Definition)) {
        OutFailureReason = CONTEXT_ACTION_REASON_STALE;
        return false;
    }
    if (!IsContextActionAvailable(RequestingController, Definition)) {
        OutFailureReason = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    return true;
}

void AMythicNPCCharacter::GatherContextActions_Implementation(
    AController *RequestingController, AActor *Subject,
    TArray<FMythicContextActionOffer> &OutOffers) const {
    if (!HasAuthority() || Subject != this || !RequestingController) {
        return;
    }

    const UMythicContextActionDefinition *Definitions[] = {
        QuestTurnInContextActionDefinition,
        QuestOfferContextActionDefinition,
        ServiceContextActionDefinition,
        TalkContextActionDefinition,
    };
    TArray<FGameplayTag, TInlineAllocator<4>> AddedActions;
    for (const UMythicContextActionDefinition *Definition : Definitions) {
        if (!IsContextActionAvailable(RequestingController, Definition)
            || AddedActions.Contains(Definition->ActionTag)) {
            continue;
        }
        FMythicContextActionOffer Offer;
        Offer.Definition = const_cast<UMythicContextActionDefinition *>(
            Definition);
        Offer.Availability = EMythicContextActionAvailability::Available;
        Offer.SourceRevision = static_cast<int64>(
            BuildContextActionRevision(Definition));
        OutOffers.Add(MoveTemp(Offer));
        AddedActions.Add(Definition->ActionTag);
    }
}

bool AMythicNPCCharacter::CanExecuteContextAction_Implementation(
    AController *RequestingController, AActor *Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) const {
    return ValidateContextAction(RequestingController, Subject, ActionTag,
                                 ObservedOfferRevision, OutFailureReason);
}

bool AMythicNPCCharacter::ExecuteContextAction_Implementation(
    AController *RequestingController, AActor *Subject,
    const FGameplayTag ActionTag, const int64 ObservedOfferRevision,
    FGameplayTag &OutFailureReason) {
    if (!ValidateContextAction(RequestingController, Subject, ActionTag,
                               ObservedOfferRevision, OutFailureReason)) {
        return false;
    }

    AMythicPlayerController *PlayerController =
        Cast<AMythicPlayerController>(RequestingController);
    const UMythicContextActionDefinition *Definition =
        ResolveContextActionDefinition(ActionTag);
    if (!PlayerController || !Definition) {
        OutFailureReason = CONTEXT_ACTION_REASON_INVALID_TARGET;
        return false;
    }

    if (Definition == ServiceContextActionDefinition) {
        PlayerController->ClientOpenNpcTrade(this);
    } else {
        PlayerController->ServerRequestNpcDialogue(this);
    }
    OutFailureReason = FGameplayTag();
    return true;
}


FMythicSocialReactionResult AMythicNPCCharacter::ResolveSocialVerb(EMythicSocialVerb Verb, APlayerController *Interactor) const {
    FMythicSocialReactionResult Result;

    if (!HasAuthority() || !CognitiveBrain) {
        return Result;
    }

    float Standing = 0.0f;
    float HostileThreshold = -50.0f;
    float FriendlyThreshold = 50.0f;
    const FMythicFactionId MyFaction = CognitiveBrain->GetFaction();
    if (Interactor) {
        if (const AMythicPlayerState *PS = Interactor->GetPlayerState<AMythicPlayerState>()) {
            if (const UMythicFactionStandingComponent *Standings = PS->GetFactionStanding()) {
                HostileThreshold = Standings->GetHostileThreshold();
                FriendlyThreshold = Standings->GetFriendlyThreshold();
                if (MyFaction.IsValid()) {
                    Standing = Standings->GetStanding(MyFaction);
                }
            }
        }
    }

    Result = UMythicSocialVerbLibrary::ResolveReaction(Verb, CognitiveBrain->GetPersonality(), Standing,
                                                       HostileThreshold, FriendlyThreshold);
    return Result;
}

void AMythicNPCCharacter::ApplySocialReaction(const FMythicSocialReactionResult &Result, EMythicSocialVerb Verb, APlayerController *Interactor) {
    if (!HasAuthority()) {
        return;
    }

    LastSocialVerb = Verb;
    LastSocialReaction = Result.Reaction;
    LastSocialReactionTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    bHasSocialReaction = true;

    if (Result.StandingDelta != 0.0f && Interactor && CognitiveBrain) {
        const FMythicFactionId MyFaction = CognitiveBrain->GetFaction();
        if (MyFaction.IsValid()) {
            if (AMythicPlayerState *PS = Interactor->GetPlayerState<AMythicPlayerState>()) {
                if (UMythicFactionStandingComponent *Standings = PS->GetFactionStanding()) {
                    Standings->ServerAdjustStanding(MyFaction, Result.StandingDelta);
                }
            }
        }
    }

    APawn *InteractorPawn = Interactor ? Interactor->GetPawn() : nullptr;

    if (Result.bSetHostile && InteractorPawn) {
        if (AMythicAIController *AI = Cast<AMythicAIController>(GetController())) {
            AI->ForceEngageTarget(InteractorPawn);
        }
    }

    if (Result.bAlertGuards && InteractorPawn) {
        const auto Responders = UMythicCrimeConsequenceSubsystem::FindGuardResponders(*GetWorld(), GetActorLocation(),
            GuardAlertRadius, GuardAlertMaxResponders, [this, InteractorPawn](const AMythicNPCCharacter& NPC) {
                const auto* AI = Cast<AMythicAIController>(NPC.GetController());
                return &NPC != this && AI && AI->GetTeamAttitudeTowards(*InteractorPawn) == ETeamAttitude::Hostile;
            });
        for (AMythicNPCCharacter* Responder : Responders) {
            if (!IsValid(Responder)) continue;
            AMythicAIController *RespAI = Cast<AMythicAIController>(Responder->GetController());
            if (!RespAI) {
                continue;
            }
            if (Responder->CognitiveBrain) {
                Responder->CognitiveBrain->OnSignificantEvent(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK,
                                                              Responder->CognitiveBrain->GetHomeCell());
            }
            RespAI->ForceEngageTarget(InteractorPawn);
        }
    }
}

void AMythicNPCCharacter::FireReaction(EMythicSocialVerb Verb, EMythicSocialReaction Reaction, const FText &Line, APlayerController *Interactor) {
    OnNpcReaction(Verb, Reaction, Line, Interactor);
}


void AMythicNPCCharacter::ServerSetActivity(FGameplayTag ActivityTag) {
    if (!HasAuthority()) {
        return;
    }
    if (CurrentActivityTag == ActivityTag) {
        return;
    }
    CurrentActivityTag = ActivityTag;
    if (EntityPresentationComponent) {
        if (ActivityTag.IsValid()) {
            EntityPresentationComponent->SetObservableFact(
                MythicEntityPresentationTags::ObservableSlotActivity,
                ActivityTag, FMythicPresentationHandle());
            MythicMassRowEvents::RecordForActor(
                *this, EMythicMassRowEventKind::ActivityStart, static_cast<uint8>(GetTypeHash(ActivityTag.GetTagName()) & 0xFFu));
        }
        else {
            EntityPresentationComponent->ClearObservableFact(
                MythicEntityPresentationTags::ObservableSlotActivity);
        }
    }
    Multicast_PerformActivity(ActivityTag);
}

void AMythicNPCCharacter::Multicast_PerformActivity_Implementation(FGameplayTag ActivityTag) {
    OnPerformActivity(ActivityTag);
}

void AMythicNPCCharacter::OnSecondaryInteract_Implementation(AActor *Interactor) {
    if (!IsMerchant()) {
        return;
    }
    AController *C = Cast<AController>(Interactor);
    if (!C) {
        if (const APawn *P = Cast<APawn>(Interactor)) {
            C = P->GetController();
        }
    }
    APlayerController *PC = Cast<APlayerController>(C);
    if (PC && PC->IsLocalController()) {
        OnTradeOpened(PC);
    }
}

bool AMythicNPCCharacter::IsActorInTradeRange(const AActor *Actor) const {
    if (TradeRangeSq <= 0.0f) {
        return true;
    }
    if (!Actor) {
        return false;
    }
    return FVector::DistSquared(Actor->GetActorLocation(), GetActorLocation()) <= TradeRangeSq;
}

USceneComponent *AMythicNPCCharacter::GetWidgetAttachmentComponent_Implementation() const {
    return GetCapsuleComponent();
}

bool AMythicNPCCharacter::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    if (!CognitiveBrain) {
        return false;
    }
    OutInteractionData.PrimaryAction = InteractionAction;
    return true;
}

void AMythicNPCCharacter::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicNPCCharacter::OnUnfocused_Implementation(AActor *Interactor) {
}

UAbilitySystemComponent *AMythicNPCCharacter::GetAbilitySystemComponent() const {
    return AbilitySystemComponent;
}

void AMythicNPCCharacter::InitializeASC() {
    AbilitySystemComponent->InitAbilityActorInfo(this, this);
    CapturePristineAttributeBases();

    if (LifeComponent && !LifeComponent->IsInitialized()
        && PresentationLifecycle != EPresentationLifecycle::Pooled) {
        LifeComponent->InitializeWithAbilitySystem(AbilitySystemComponent);
    }

    if (HasAuthority() && LifeComponent
        && PresentationLifecycle != EPresentationLifecycle::Pooled) {
        // Authoritative teardown uses native delegates. Blueprint lifecycle
        // events remain presentation hooks, but cannot strand a live actor if
        // their serialized invocation list is reset or reinstanced.
        LifeComponent->OnDeathNative.RemoveAll(this);
        LifeComponent->OnDownedNative.RemoveAll(this);
        LifeComponent->OnRevivedNative.RemoveAll(this);
        LifeComponent->OnDeathNative.AddUObject(
            this, &AMythicNPCCharacter::HandleNPCDeath);
        LifeComponent->OnDownedNative.AddUObject(
            this, &AMythicNPCCharacter::HandleNPCDowned);
        LifeComponent->OnRevivedNative.AddUObject(
            this, &AMythicNPCCharacter::HandleNPCRevived);
    }
}

void AMythicNPCCharacter::HandleNPCDowned(AActor *DownedActor) {
    if (!HasAuthority() || DownedActor != this || !EntityPresentationComponent) {
        return;
    }
    EntityPresentationComponent->SetObservableFact(
        MythicEntityPresentationTags::ObservableSlotLifeState,
        MythicEntityPresentationTags::ObservableLifeDowned,
        FMythicPresentationHandle());
}

void AMythicNPCCharacter::HandleNPCRevived(AActor *RevivedActor) {
    if (!HasAuthority() || RevivedActor != this || !EntityPresentationComponent) {
        return;
    }
    EntityPresentationComponent->ClearObservableFact(
        MythicEntityPresentationTags::ObservableSlotLifeState);
}

void AMythicNPCCharacter::HandleNPCDeath(AActor *DeadActor) {
    if (!HasAuthority()) {
        return;
    }

    if (CognitiveBrain) {
        CognitiveBrain->StopThinking();
    }

    if (UMythicPartySubsystem *Party = GetWorld()->GetSubsystem<UMythicPartySubsystem>()) {
        Party->RemoveCompanionFromAnyParty(this, false);
    }

    // A corpse is not the live combatant's nameplate with a skull appended. Retire the live presentation now; any
    // loot, revive, harvest, or inspect affordance must project from its own actionable corpse context.
    if (EntityPresentationComponent) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
    }

    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimer(CorpseTimerHandle,
                                          FTimerDelegate::CreateWeakLambda(this, [this]() {
                                              // The manager reclaims its own; anything else (Mass embodiment)
                                              // owns its lifecycle and tears down as before.
                                              if (const UWorld *W = GetWorld()) {
                                                  if (UMythicNPCManager *Mgr = UWorld::GetSubsystem<UMythicNPCManager>(W)) {
                                                      if (Mgr->ReclaimNPC(this)) {
                                                          return;
                                                      }
                                                  }
                                              }
                                              Destroy();
                                          }),
                                          CorpseLifetime, false);
    }
}

void AMythicNPCCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (AbilitySystemComponent && AttackEnded.IsValid()) {
        AbilitySystemComponent->OnAbilityEnded.Remove(AttackEnded);
        AttackEnded.Reset();
    }
    if (HasAuthority()) {
        // A streamed level can remove the actor before its spawner receives EndPlay.
        if (!ReleaseLinkedBody(false)) ReleaseLinkedBody(true);
        if (bMassEmbodimentSpawn && EndPlayReason == EEndPlayReason::Destroyed) {
            if (AController *Retained = PooledController.Get()) {
                PooledController.Reset();
                Retained->Destroy();
            }
        }
        ReleaseResidentInventory(EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld);
        if (UWorld *World = GetWorld()) {
            if (UMythicPartySubsystem *Party = World->GetSubsystem<UMythicPartySubsystem>()) {
                Party->RemoveCompanionFromAnyParty(this, false);
            }
        }
    }
    Super::EndPlay(EndPlayReason);
}

void AMythicNPCCharacter::GetLifetimeReplicatedProps(TArray<class FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(AMythicNPCCharacter, AbilitySystemComponent);
    DOREPLIFETIME(AMythicNPCCharacter, Appearance);
    DOREPLIFETIME(AMythicNPCCharacter, bUsesPreparedAmbientBody);
    DOREPLIFETIME(AMythicNPCCharacter, bUnarmedCivilian);
}

void AMythicNPCCharacter::PossessedBy(AController *NewController) {
    Super::PossessedBy(NewController);
    InitializeASC();
    ApplyNetRate();
}

void AMythicNPCCharacter::UnPossessed() {
    Super::UnPossessed();
    ApplyNetRate();
}

void AMythicNPCCharacter::BeginPlay() {
    Super::BeginPlay();

    AmbientAppearanceRenderer->OnPreparedAmbientBodyChanged.AddUObject(this, &ThisClass::RefreshLocalBodyVisibility);
    EntityPresentationComponent->OnPresentationRevision.AddUObject(this, &ThisClass::RefreshLocalBodyCollision);
    RefreshLocalBodyVisibility();

    const auto &Population = UMythicPopulationSettings::Get();
    const FMythicAgentRotationConfig &Rotation = Population.NPCRotation;
    bUseControllerRotationYaw = !Rotation.bRotateInMovementComponent;
    if (UCharacterMovementComponent *CMC = GetCharacterMovement()) {
        CMC->bUseControllerDesiredRotation = Rotation.bRotateInMovementComponent;
        CMC->RotationRate = Rotation.RotationRate();
        CMC->bAlwaysCheckFloor = Population.NPCFloor.bAlwaysCheckFloor;
    }

    InitializeASC();
    ConfigureEntityPresentationAnchor();
    ApplyNetRate();

    // Manager, Mass, and designer spawners stamp their canonical identity synchronously after spawning. Defer the
    // fallback one tick so those richer paths always win; only a genuinely direct actor reaches the typed fallback.
    if (HasAuthority() && (!EntityPresentationComponent
        || !EntityPresentationComponent->GetPublicIdentitySnapshot().IsActive())) {
        SetActorHiddenInGame(true);
        SetActorEnableCollision(false);
        SetActorTickEnabled(false);
        ParkMovementForPool();
        if (PresentationLifecycle == EPresentationLifecycle::Pooled) {
            // A body pooled before BeginPlay gets its component ticks and timers re-armed here.
            SetMeshParked(true);
            if (CognitiveBrain) {
                CognitiveBrain->StopThinking();
            }
        }
        if (PresentationLifecycle == EPresentationLifecycle::AwaitingDirectFallback) {
            GetWorldTimerManager().SetTimerForNextTick(
                this, &ThisClass::TryActivateDirectEntityPresentation);
        }
    }
}

void AMythicNPCCharacter::ConfigureEntityPresentationAnchor() {
    if (!EntityPresentationComponent) {
        return;
    }

    UCapsuleComponent *Capsule = GetCapsuleComponent();
    const float HeadClearance = Capsule
        ? Capsule->GetUnscaledCapsuleHalfHeight() + 28.0f : 120.0f;
    EntityPresentationComponent->SetPresentationAnchor(
        Capsule ? Cast<USceneComponent>(Capsule) : GetRootComponent(),
        FVector(0.0f, 0.0f, HeadClearance));
}

void AMythicNPCCharacter::Landed(const FHitResult& Hit) {
    if (HasAuthority()) LastLandedTime = GetWorld()->GetTimeSeconds();
    Super::Landed(Hit);
}

bool AMythicNPCCharacter::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const {
    if (!Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation)) return false;
    const auto* Viewer = Cast<AMythicPlayerController>(RealViewer);
    const auto* MassView = Viewer ? Viewer->GetMassHumanoidView() : nullptr;
    return !MassView || !MassView->ShouldSuppress(*this, ViewTarget, SrcLocation);
}

void AMythicNPCCharacter::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params) {
    Super::OnReplicationStartedForIris(Params);
    SyncIrisPoolExclusion();
}

void AMythicNPCCharacter::SyncIrisPoolExclusion() const {
    if (HasAuthority()) {
        MythicIris::SetActorReplicationExcluded(*this, IsParkedInPool() || (bMassEmbodimentSpawn && IsHidden()));
    }
}

void AMythicNPCCharacter::BuildDirectPublicIdentity(
    FMythicPublicIdentitySnapshot &OutIdentity) const {
    OutIdentity.Reset();
    OutIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindHumanoid;
    OutIdentity.PublicIdentityDefinitionId =
        UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(
            NPCData.PublicIdentityDefinition);
}

void AMythicNPCCharacter::TryActivateDirectEntityPresentation() {
    if (!HasAuthority() || PresentationLifecycle != EPresentationLifecycle::AwaitingDirectFallback
        || !EntityPresentationComponent
        || EntityPresentationComponent->GetAuthorityEntityId().IsValid()
        || EntityPresentationComponent->GetPublicIdentitySnapshot().IsActive()) {
        return;
    }

    const bool bAuthoredWorldActor = AuthoredWorldIdentityGuid.IsValid();
    const FGuid IdentityGuid = bAuthoredWorldActor
        ? AuthoredWorldIdentityGuid : FGuid::NewGuid();
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const bool bLivingWorldActive = LivingWorld && LivingWorld->CanBindIdentity(GetWorld());
    UMythicPersistentNPCRegistry *Registry = bLivingWorldActive
        ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
    if (bLivingWorldActive && !Registry) {
        return;
    }
    if (Registry && !bAuthoredWorldActor) {
        USkeletalMeshComponent *BodyMesh = GetMesh();
        const bool bBodyReady = IsA<AMythicCreatureCharacter>()
            ? GetPreparedBodyStatus() == EMythicNPCBodyStatus::Ready
            : BodyMesh && BodyMesh->GetSkeletalMeshAsset() && BodyMesh->GetAnimClass()
                && BodyMesh->IsVisible() && !BodyMesh->bHiddenInGame;
        if (!bBodyReady) {
            UE_LOG(Myth, Warning, TEXT("Runtime NPC %s has no valid authored body."), *GetNameSafe(this));
            return;
        }
        FMythicPlacementParams Placement;
        MythicPlacement::SetCapsuleDimensions(GetClass(), Placement);
        if (MythicPlacement::CheckSpawn(GetWorld(), Placement, GetActorLocation(), this)
            != EMythicSpawnPlacementResult::Ready) {
            FTimerHandle Retry;
            GetWorldTimerManager().SetTimer(Retry, this, &ThisClass::TryActivateDirectEntityPresentation, 0.5f, false);
            return;
        }
    }
    FMythicEntityId EntityId;
    if (Registry) {
        EntityId = bAuthoredWorldActor
            ? Registry->GetOrCreateAuthoredIdentity(IdentityGuid)
            : Registry->AllocateEntityIdentity(GetTypeHash(IdentityGuid), EMythicEntityIdentityProvenance::Runtime);
        if (Registry->IsPermaDead(EntityId)) {
            return;
        }
    } else {
        EntityId = FMythicEntityId::FromAuthorityGuid(
            bAuthoredWorldActor ? EMythicEntityDomain::AuthoredWorld : EMythicEntityDomain::Runtime, IdentityGuid);
    }
    if (!EntityId.IsValid()) {
        return;
    }
    if (const auto *PresentationRegistry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        FMythicEntityPresentationInstance Existing;
        if (PresentationRegistry->FindAuthorityInstance(EntityId, Existing)) {
            UE_LOG(Myth, Warning, TEXT("Direct NPC %s already has a body for %s."), *GetNameSafe(this), *EntityId.ToDebugString());
            return;
        }
    }
    NPCData.EntityId = EntityId;

    FMythicPublicIdentitySnapshot SafeIdentity;
    BuildDirectPublicIdentity(SafeIdentity);
    if (!EntityPresentationComponent->AuthorityPrepareEmbodiment(
            EntityId, SafeIdentity, GetKindTag())) {
        UE_LOG(Myth, Warning,
               TEXT("Direct entity presentation could not prepare %s."),
               *GetNameSafe(this));
        return;
    }

    if (!ActivatePreparedEmbodiment()) {
        EntityPresentationComponent->AuthorityDeactivateEmbodiment();
        UE_LOG(Myth, Warning,
               TEXT("Direct entity presentation could not activate %s."),
               *GetNameSafe(this));
        return;
    }
    bDirectAuthoredBodyActive = Registry && bAuthoredWorldActor;
    SyncIrisPoolExclusion();
}

void AMythicNPCCharacter::RefreshDirectAuthoredLivingWorldBody() {
    if (!HasAuthority() || !bDirectAuthoredBodyActive || !AuthoredWorldIdentityGuid.IsValid()
        || IsHidden() || !EntityPresentationComponent
        || EntityPresentationComponent->GetPublicIdentitySnapshot().IsActive()) {
        return;
    }
    bDirectAuthoredBodyActive = false;
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    ParkMovementForPool();
    if (CognitiveBrain) {
        CognitiveBrain->StopThinking();
    }
    // The placed actor survives a world swap. Its effects and pending Clock handles belong to the previous world.
    if (LifeComponent) LifeComponent->UninitializeFromAbilitySystem();
    if (DefenseAttributes) DefenseAttributes->ClearBuildupDeadlines();
    ResetCombatRuntimeStateToPristine();
    InitializeASC();
    PresentationLifecycle = EPresentationLifecycle::AwaitingDirectFallback;
    TryActivateDirectEntityPresentation();
}

#if WITH_EDITOR
void AMythicNPCCharacter::RefreshAuthoredWorldIdentityFromActorGuid() {
    if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)
        || IsRunningCommandlet()) {
        return;
    }
    const UWorld *World = GetWorld();
    if (!GIsEditor || !World || World->IsGameWorld()
        || !GetActorGuid().IsValid()
        || AuthoredWorldIdentityGuid == GetActorGuid()) {
        return;
    }

    AuthoredWorldIdentityGuid = GetActorGuid();
    MarkPackageDirty();
}

void AMythicNPCCharacter::PostLoad() {
    Super::PostLoad();
    RefreshAuthoredWorldIdentityFromActorGuid();
}

void AMythicNPCCharacter::PostActorCreated() {
    Super::PostActorCreated();
    RefreshAuthoredWorldIdentityFromActorGuid();
}

void AMythicNPCCharacter::PostEditImport() {
    Super::PostEditImport();
    // The editor assigns a fresh ActorGuid to copies; mirror it so duplicate world actors can never alias identity.
    AuthoredWorldIdentityGuid.Invalidate();
    RefreshAuthoredWorldIdentityFromActorGuid();
}
#endif

FMythicEmbodimentRole::FMythicEmbodimentRole(UMythicLivingWorldSubsystem &Living, const FMassEntityView &Entity,
                                           const FMythicIdentityFragment &Identity)
    : LivingWorld(Living) {
    const auto *Registry = Living.GetPersistentNPCRegistry();
    const auto *Record = Registry ? Registry->FindIdentityRecord(Identity.EntityId) : nullptr;
    const auto Provenance = Record ? Record->Provenance : EMythicEntityIdentityProvenance::Invalid;
    bDebugHumanoid = Provenance == EMythicEntityIdentityProvenance::Runtime && Entity.HasTag<FMythicDebugPedTag>();
    bAmbient = Provenance != EMythicEntityIdentityProvenance::Encounter
        && Provenance != EMythicEntityIdentityProvenance::AuthoredNPC;
    bGeneratedPerson = bDebugHumanoid || Provenance == EMythicEntityIdentityProvenance::SettlementPopulation
        || Provenance == EMythicEntityIdentityProvenance::TerritoryPatrol
        || Provenance == EMythicEntityIdentityProvenance::TerritoryTraveler
        || Provenance == EMythicEntityIdentityProvenance::RouteTraveler
        || Provenance == EMythicEntityIdentityProvenance::DynamicGroup
        || Provenance == EMythicEntityIdentityProvenance::Encounter;

    const auto *Resident = bGeneratedPerson && Registry ? Registry->FindNpcInventory(Identity.EntityId) : nullptr;
    const FGameplayTag ResidentRole = Resident ? Resident->RoleTag : Identity.RoleTag;
    const auto *Definition = bGeneratedPerson ? Living.GetRoleCatalog().Find(ResidentRole) : nullptr;
    bEquipResident = Definition && Definition->Anchor == EMythicSpawnPointPurpose::Guard;
    bUnarmedCivilian = bGeneratedPerson && ResidentRole.IsValid() && !bEquipResident
        && !(Definition && Definition->Anchor == EMythicSpawnPointPurpose::Enemy);
}

void AMythicNPCCharacter::InitializeFromMassEntity(const FMassEntityHandle &InEntityHandle, const FMythicEmbodimentRole &InRole) {
    if (!HasAuthority()) {
        return;
    }
    PresentationLifecycle = EPresentationLifecycle::Managed;

    UMassEntitySubsystem *EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld());
    if (!EntitySubsystem || !EntitySubsystem->GetEntityManager().IsEntityValid(InEntityHandle)) {
        return;
    }

    const FMassEntityManager &EntityManager = EntitySubsystem->GetEntityManager();

    const FMythicIdentityFragment *IdentityFrag = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(InEntityHandle);
    const FMythicPersonalityFragment *PersonalityFrag = EntityManager.GetFragmentDataPtr<FMythicPersonalityFragment>(InEntityHandle);
    const FMythicScheduleFragment *ScheduleFrag = EntityManager.GetFragmentDataPtr<FMythicScheduleFragment>(InEntityHandle);

    if (CognitiveBrain && IdentityFrag && (InRole.bConditionOnly || !PersonalityFrag || !ScheduleFrag)) {
        CognitiveBrain->BindSourceEntity(InEntityHandle);
    } else if (CognitiveBrain && IdentityFrag && PersonalityFrag && ScheduleFrag) {
        CognitiveBrain->InitializeBrain(
            IdentityFrag->Faction,
            ScheduleFrag->HomeCell,
            *PersonalityFrag,
            InEntityHandle,
            IdentityFrag->TrueFaction,
            IdentityFrag->RoleTag
            );
    }

    // Mass embodiment never passes through the NPC manager, so its level comes from the local danger.
    StampCombatLevel(MythicCombat::ResolveCombatLevelAt(GetWorld(), GetActorLocation()));

    if (IdentityFrag) {
        NPCData.EntityId = IdentityFrag->EntityId;
        bAmbientMassController = bMassEmbodimentSpawn && !IsA<AMythicCreatureCharacter>() && InRole.bAmbient;
        bUnarmedCivilian = InRole.bUnarmedCivilian;
        if (InRole.bDebugHumanoid) {
            InRole.LivingWorld.ResolveTemporaryPedInventory(IdentityFrag->EntityId, IdentityFrag->RoleTag);
        }
        if (InRole.bEquipResident) {
            const auto *Registry = InRole.LivingWorld.GetPersistentNPCRegistry();
            const auto *Resident = Registry ? Registry->FindNpcInventory(NPCData.EntityId) : nullptr;
            if (Resident && !Resident->bPossessionsClaimed
                && (!Resident->Possessions.IsEmpty() || !Resident->InventorySnapshot.IsEmpty())
                && CommitCombatInitializationForEmbodiment()) {
                // GAS callbacks can reallocate the registry.
                if (const auto *Current = Registry->FindNpcInventory(NPCData.EntityId); Current && !Current->bPossessionsClaimed) {
                    PrepareResidentInventory(*Current);
                }
            }
        }
        if (!InRole.bConditionOnly && InRole.bGeneratedPerson && UsesAmbientAppearance()) {
            PrepareAmbientAppearance(*IdentityFrag, InRole.bEquipResident);
        } else if (!InRole.bConditionOnly) {
            ApplyAppearanceFromIdentity(*IdentityFrag);
            USkeletalMeshComponent *BodyMesh = GetMesh();
            bAmbientBodyRecipeInvalid = InRole.bGeneratedPerson
                && (!BodyMesh || !BodyMesh->GetSkeletalMeshAsset() || !BodyMesh->GetAnimClass()
                    || !BodyMesh->IsVisible() || BodyMesh->bHiddenInGame);
        }

        if (EntityPresentationComponent) {
            FMythicPublicIdentitySnapshot SafeIdentity;
            BuildMassPublicIdentity(*IdentityFrag, SafeIdentity);
            EntityPresentationComponent->AuthorityPrepareEmbodiment(
                IdentityFrag->EntityId, SafeIdentity, IdentityFrag->KindTag);
        }
    }
}

TConstArrayView<UMythicInventoryComponent *> AMythicNPCCharacter::GetInventoryView() const {
    return {&ObjectPtrDecay(ResidentInventory), ResidentInventory ? 1 : 0};
}

UAbilitySystemComponent *AMythicNPCCharacter::GetSchematicsASC() const {
    return AbilitySystemComponent;
}

const UAttackFragment *AMythicNPCCharacter::GetResidentWeapon() const {
    if (!ResidentInventory) {
        return nullptr;
    }
    for (const FMythicInventorySlotEntry &Slot : ResidentInventory->GetAllSlots()) {
        const UMythicItemInstance *Item = Slot.SlottedItemInstance;
        if (!Slot.IsGearSlot() || !Slot.SlotDefinition || Slot.SlotDefinition->SlotType != EInventorySlotType::MainHand || !Item) {
            continue;
        }
        const UDurabilityFragment *Durability = Item->GetFragment<UDurabilityFragment>();
        if (!Durability || !Durability->IsBroken()) {
            return Item->GetFragment<UAttackFragment>();
        }
    }
    return nullptr;
}

void AMythicNPCCharacter::PrepareResidentInventory(const FMythicResidentRecord &Resident) {
    if (ResidentInventory || Resident.Possessions.Num() > ResidentCarriedSlots) {
        return;
    }
    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    AGameStateBase *ItemOuter = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    UInventoryProfile *Profile = CreateResidentInventoryProfile(this);
    if (!Factory || !ItemOuter || !Profile) {
        return;
    }

    if (!FindComponentByClass<UMythicAffixApplicationComponent>()) {
        UMythicAffixApplicationComponent *Affixes = NewObject<UMythicAffixApplicationComponent>(this);
        Affixes->SetIsReplicated(false);
        Affixes->RegisterComponent();
    }
    ResidentInventory = NewObject<UMythicInventoryComponent>(this);
    ResidentInventoryEntityId = NPCData.EntityId;
    ResidentInventory->SetIsReplicated(false);
    ResidentInventory->InventoryProfile = Profile;
    ResidentInventory->RegisterComponent();
    if (ResidentInventory->GetAllSlots().IsEmpty()) {
        ResidentInventory->InitializeSlots();
    }

    bool bReady = false;
    if (!Resident.InventorySnapshot.IsEmpty()) {
        FSerializedInventoryData Data;
        bReady = Data.ReadResident(Resident.InventorySnapshot, ResidentInventoryEntityId) && FSerializedInventoryData::Deserialize(
            ResidentInventory, Data, FMythicInventoryRestoreContext::Resident(ResidentInventoryEntityId), ItemOuter);
    } else {
        bReady = true;
        for (int32 Index = 0; Index < Resident.Possessions.Num(); ++Index) {
            const FMythicResidentPossession &Possession = Resident.Possessions[Index];
            auto *Item = Possession.Materialize(*Factory, *ItemOuter, ResidentInventoryEntityId, Index);
            if (!Item) {
                bReady = false;
                break;
            }
            const TArray<FMythicInventorySlotEntry> &Slots = ResidentInventory->GetAllSlots();
            bool bPlaced = false;
            for (int32 Slot = 0; Slot < Slots.Num(); ++Slot) {
                if (Slots[Slot].IsGearSlot() && !Slots[Slot].SlottedItemInstance && ResidentInventory->CanSlotAcceptItem(Slot, Item)
                    && ResidentInventory->SetItemInSlot(Slot, Item)) {
                    bPlaced = true;
                    break;
                }
            }
            UMythicItemInstance *Items[] = {Item};
            if (!bPlaced && !ResidentInventory->TryInsertItemsIntoEmptyCarriedSlots(Items)) {
                Item->Destroy();
                bReady = false;
                break;
            }
        }
        bReady = bReady && ArchiveResidentInventory();
    }

    if (!bReady) {
        UE_LOG(Myth, Warning, TEXT("Could not prepare resident inventory for %s"), *NPCData.EntityId.ToDebugString());
        ReleaseResidentInventory(false);
    }
}

bool AMythicNPCCharacter::ArchiveResidentInventory() const {
    if (!ResidentInventory) {
        return true;
    }
    UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    UMythicPersistentNPCRegistry *Registry = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
    if (!Registry) return false;
    if (Registry->IsPermaDead(ResidentInventoryEntityId)) {
        return LivingWorld->ReleaseNpcPossessions(ResidentInventoryEntityId, *ResidentInventory);
    }
    FSerializedInventoryData Data;
    if (!FSerializedInventoryData::Serialize(ResidentInventory, Data, FMythicInventoryRestoreContext::Resident(ResidentInventoryEntityId))) {
        return false;
    }
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes, true);
    FObjectAndNameAsStringProxyArchive Ar(Writer, false);
    FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);
    return !Ar.IsError() && Registry->StoreResidentInventory(ResidentInventoryEntityId, MoveTemp(Bytes));
}

bool AMythicNPCCharacter::ReleaseResidentInventory(bool bArchive) {
    if (!ResidentInventory) {
        return true;
    }
    if (bArchive && !ArchiveResidentInventory()) {
        UE_LOG(Myth, Error, TEXT("Could not archive resident inventory for %s"), *ResidentInventoryEntityId.ToDebugString());
        if (!IsActorBeingDestroyed()) {
            return false;
        }
    }
    // A pooled body keeps its ASC. Retire its equipment before the next resident can borrow it.
    if (!IsActorBeingDestroyed() && GetWorld() && !GetWorld()->bIsTearingDown && !ResidentInventory->TryResetSlots()) {
        UE_LOG(Myth, Error, TEXT("Cannot release the active inventory of %s"), *ResidentInventoryEntityId.ToDebugString());
        return false;
    }
    ResidentInventory->DestroyComponent();
    ResidentInventory = nullptr;
    ResidentInventoryEntityId = FMythicEntityId();
    return true;
}

void AMythicNPCCharacter::PrepareAmbientAppearance(const FMythicIdentityFragment &Identity, bool bUniformed) {
    bUsesPreparedAmbientBody = true;
    const UMythicAppearanceCatalog *Catalog = UMythicAppearanceCatalog::Get();
    FMythicAppearancePublicState State;
    TArray<FMythicAppearanceEquippedItem> Equipment;
    if (Catalog && ResidentInventory) {
        for (const FMythicInventorySlotEntry &Slot : ResidentInventory->GetAllSlots()) {
            if (const UMythicItemInstance *Item = Slot.SlottedItemInstance;
                Item && Slot.IsGearSlot() && Catalog->FindGear(Item->GetItemDefinition())) {
                Equipment.Add({Item->GetItemDefinition(), Slot.SlotDefinition->SlotType,
                    Item->GetAppearanceData(), Item->GetItemInstanceGuid()});
            }
        }
    }
    const bool bFemale = (Identity.DemographicFlags & (1u << 4)) != 0;
    bAmbientBodyRecipeInvalid = !Catalog || !GetMesh() || !GetMesh()->GetSkeletalMeshAsset()
        || !Catalog->ResolveAmbientOutfit(Identity.NameSeed, bFemale, bUniformed && !ResidentInventory, State, Equipment);
    if (bAmbientBodyRecipeInvalid) {
        UE_LOG(Myth, Warning, TEXT("Cannot prepare a fitted appearance for %s (role %s, seed %u)."),
               *GetNameSafe(this), *Identity.RoleTag.ToString(), Identity.NameSeed);
        return;
    }
    State.Incarnation = FGuid::NewGuid();
    State.Revision = 1;
    State.AmbientAnimationPhase = static_cast<uint8>(Identity.NameSeed ^ (Identity.NameSeed >> 16));
    AmbientAppearanceRenderer->Publish(State);
}

void AMythicNPCCharacter::ClearAmbientAppearance() {
    bAmbientBodyRecipeInvalid = false;
    bUnarmedCivilian = false;
    if (bUsesPreparedAmbientBody) {
        bUsesPreparedAmbientBody = false;
        AmbientAppearanceRenderer->ClearPreparedAmbientBody();
    }
}

EMythicNPCBodyStatus AMythicNPCCharacter::GetPreparedBodyStatus() const {
    if (bAmbientBodyRecipeInvalid) {
        return EMythicNPCBodyStatus::Invalid;
    }
    if (!bUsesPreparedAmbientBody && AmbientAppearanceRenderer->GetPublicState().Parts.IsEmpty()) {
        return EMythicNPCBodyStatus::Ready;
    }
    if (AmbientAppearanceRenderer->HasPreparedAmbientBodyFailed()) {
        return EMythicNPCBodyStatus::Invalid;
    }
    return AmbientAppearanceRenderer->IsPreparedAmbientBodyReady()
        ? EMythicNPCBodyStatus::Ready : EMythicNPCBodyStatus::Pending;
}

bool AMythicNPCCharacter::IsBodyReadyForLocalPresentation() const {
    return GetPreparedBodyStatus() == EMythicNPCBodyStatus::Ready;
}

void AMythicNPCCharacter::GetBodyMeshes(TArray<USkeletalMeshComponent *> &Out) const {
    if (bUsesPreparedAmbientBody) {
        AmbientAppearanceRenderer->GetWorldParts(Out);
        return;
    }
    if (USkeletalMeshComponent *BodyMesh = GetMesh();
        BodyMesh && BodyMesh->GetSkeletalMeshAsset() && BodyMesh->IsVisible() && !BodyMesh->bHiddenInGame) {
        Out.AddUnique(BodyMesh);
    }
}

void AMythicNPCCharacter::OnRep_UsesPreparedAmbientBody() {
    RefreshLocalBodyVisibility();
}

void AMythicNPCCharacter::RefreshLocalBodyVisibility() {
    if (HasAuthority()) {
        return;
    }
    RefreshLocalBodyCollision(0);
    if (EntityPresentationComponent) {
        EntityPresentationComponent->RefreshLocalBodyRegistration();
    }
}

void AMythicNPCCharacter::RefreshLocalBodyCollision(uint64) {
    if (HasAuthority() || !EntityPresentationComponent) {
        return;
    }
    const FMythicPublicIdentitySnapshot &Identity = EntityPresentationComponent->GetPublicIdentitySnapshot();
    const bool bDead = EntityPresentationComponent->GetObservableFactsView().ContainsByPredicate(
        [&Identity](const FMythicObservableFactItem &Fact) {
            return Fact.Subject == Identity.Instance.Handle
                && Fact.EmbodimentGeneration == Identity.Instance.EmbodimentGeneration
                && Fact.FactSlotTag == MythicEntityPresentationTags::ObservableSlotLifeState
                && Fact.ValueTag == MythicEntityPresentationTags::ObservableLifeDead;
        });
    const bool bAllowCollision = Identity.IsActive() && IsBodyReadyForLocalPresentation() && !bDead;
    if (GetActorEnableCollision() != bAllowCollision) {
        SetActorEnableCollision(bAllowCollision);
    }
}

void AMythicNPCCharacter::BuildMassPublicIdentity(
    const FMythicIdentityFragment & /*Identity*/,
    FMythicPublicIdentitySnapshot &OutIdentity) const {
    OutIdentity.Reset();
    OutIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindHumanoid;
    // Mass role/faction are private simulation truth. A future cover fragment may explicitly opt safe values in;
    // absent that authoring, recognition grants are the only path to learned role and faction.
}

void AMythicNPCCharacter::StampCombatLevel(const int32 Level) {
    if (!HasAuthority()) {
        return;
    }
    NPCData.CombatLevel = FMath::Max(1, Level);
    if (bCombatInitialized) {
        ApplyCombatScaling(true);
    }
}

void AMythicNPCCharacter::OnRep_Appearance() {
    OnApplyAppearance(Appearance);
}

void AMythicNPCCharacter::ApplyAppearanceFromIdentity(const FMythicIdentityFragment &Id) {
    if (!HasAuthority()) {
        return;
    }

    FColor PrimaryColor = FColor::White;
    const uint8 FactionIndex = Id.Faction.Index;

    UMythicLivingWorldSubsystem *LWS = nullptr;
    if (const UWorld *World = GetWorld()) {
        LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    }

    if (LWS) {
        if (const UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase()) {
            FMythicFactionData FactionData;
            if (Id.Faction.IsValid() && FactionDB->GetFaction(Id.Faction, FactionData)) {
                PrimaryColor = MythicFactionColor::GetFactionColor(FactionData, FactionIndex);
            } else if (Id.Faction.IsValid()) {
                PrimaryColor = MythicFactionColor::DeterministicColorForId(FactionIndex);
            }
        }
    }

    const FColor SecondaryColor = (FLinearColor(PrimaryColor) * 0.6f).ToFColor(true);

    TConstArrayView<FMythicOutfitSet> OutfitSets = MythicAppearanceDefaults::GetCodeDefaultOutfitSets();
    TConstArrayView<FColor> SkinPalette = MythicAppearanceDefaults::GetCodeDefaultSkinTonePalette();
    TConstArrayView<FColor> HairPalette = MythicAppearanceDefaults::GetCodeDefaultHairTonePalette();

    if (LWS) {
        if (const UMythicLivingWorldSettings *Settings = LWS->GetSettings()) {
            if (!Settings->AppearanceLibrary.IsNull()) {
                if (const UMythicAppearanceLibrary *Library = Settings->AppearanceLibrary.LoadSynchronous()) {
                    if (Library->OutfitSets.Num() > 0) {
                        OutfitSets = Library->OutfitSets;
                    }
                }
            }
            if (Settings->DefaultSkinTonePalette.Num() > 0) {
                SkinPalette = Settings->DefaultSkinTonePalette;
            }
            if (Settings->DefaultHairTonePalette.Num() > 0) {
                HairPalette = Settings->DefaultHairTonePalette;
            }
        }
    }

    const uint8 WealthTier = FMythicAppearanceResolver::WealthTierFromHash(Id.NameSeed);
    const FMythicAppearance Resolved = FMythicAppearanceResolver::Resolve(
        Id.NameSeed,
        Id.DemographicFlags,
        Id.RoleTag,
        FactionIndex,
        WealthTier,
        PrimaryColor,
        SecondaryColor,
        OutfitSets,
        SkinPalette,
        HairPalette);

    Appearance = Resolved;

    OnApplyAppearance(Appearance);
}
