#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicTags_Input.h"

#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/Abilities/MythicHarvestAttackTargetData.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mythic.h"
#include "Resources/MythicResourceISM.h"
#include "Settings/MythicCombatSettings.h"
#include "TimerManager.h"
#include "World/Harvesting/MythicHarvestFocusComponent.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/Harvesting/MythicHarvestableDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWeaponAttackAbility)

namespace {
struct FWeaponAttackMontageInstanceKey {
    TWeakObjectPtr<const USkeletalMeshComponent> MeshComponent;
    int32 MontageInstanceId = INDEX_NONE;

    friend bool operator==(const FWeaponAttackMontageInstanceKey &Left,
                           const FWeaponAttackMontageInstanceKey &Right) {
        return Left.MeshComponent == Right.MeshComponent
            && Left.MontageInstanceId == Right.MontageInstanceId;
    }

    friend uint32 GetTypeHash(const FWeaponAttackMontageInstanceKey &Key) {
        return HashCombine(GetTypeHash(Key.MeshComponent),
                           GetTypeHash(Key.MontageInstanceId));
    }
};

TMap<FWeaponAttackMontageInstanceKey,
     TWeakObjectPtr<UMythicWeaponAttackAbility>> &
WeaponAttackMontageRegistry() {
    static TMap<FWeaponAttackMontageInstanceKey,
                TWeakObjectPtr<UMythicWeaponAttackAbility>> Registry;
    return Registry;
}

void SetConfigurationError(FText *OutError, const TCHAR *Message) {
    if (OutError) {
        *OutError = FText::FromString(Message);
    }
}

IInventoryProviderInterface *ResolveInventoryProvider(
    const FGameplayAbilityActorInfo *ActorInfo) {
    if (!ActorInfo) {
        return nullptr;
    }
    AActor *Candidates[] = {ActorInfo->OwnerActor.Get(),
                            ActorInfo->AvatarActor.Get()};
    for (AActor *Candidate : Candidates) {
        if (IInventoryProviderInterface *Provider =
                Cast<IInventoryProviderInterface>(Candidate)) {
            return Provider;
        }
        if (const APawn *Pawn = Cast<APawn>(Candidate)) {
            if (IInventoryProviderInterface *Provider =
                    Cast<IInventoryProviderInterface>(Pawn->GetController())) {
                return Provider;
            }
        }
        if (const APlayerState *PlayerState = Cast<APlayerState>(Candidate)) {
            if (IInventoryProviderInterface *Provider =
                    Cast<IInventoryProviderInterface>(
                        PlayerState->GetPlayerController())) {
                return Provider;
            }
        }
    }
    return nullptr;
}

// The swing is authorized by gear-slot membership alone: the exact physical item must still occupy a gear slot of
// an inventory this ability's owner actually controls, so a client cannot attack with an item it has not equipped.
bool IsSourceItemEquipped(const FGameplayAbilityActorInfo *ActorInfo,
                          const UMythicItemInstance *SourceItem) {
    UMythicInventoryComponent *Inventory = IsValid(SourceItem)
        ? SourceItem->GetInventoryComponent()
        : nullptr;
    if (!Inventory) {
        return false;
    }
    const TArray<FMythicInventorySlotEntry> &Slots = Inventory->GetAllSlots();
    const int32 SlotIndex = SourceItem->GetSlot();
    if (!Slots.IsValidIndex(SlotIndex) || !Slots[SlotIndex].AppliesEquipmentEffects()
        || Slots[SlotIndex].SlottedItemInstance.Get() != SourceItem) {
        return false;
    }
    const IInventoryProviderInterface *Provider =
        ResolveInventoryProvider(ActorInfo);
    return Provider
        && Provider->GetInventoryView().Contains(Inventory);
}

AController *ResolveOwningController(const FGameplayAbilityActorInfo *ActorInfo) {
    if (!ActorInfo) {
        return nullptr;
    }
    AActor *Candidates[] = {ActorInfo->OwnerActor.Get(),
                            ActorInfo->AvatarActor.Get()};
    for (AActor *Candidate : Candidates) {
        if (AController *Controller = Cast<AController>(Candidate)) {
            return Controller;
        }
        if (const APawn *Pawn = Cast<APawn>(Candidate)) {
            if (AController *Controller = Pawn->GetController()) {
                return Controller;
            }
        }
        if (const APlayerState *PlayerState = Cast<APlayerState>(Candidate)) {
            if (AController *Controller = PlayerState->GetPlayerController()) {
                return Controller;
            }
        }
    }
    return nullptr;
}

FMythicHarvestNodeId ResolveReadyHarvestTarget(
    const FGameplayAbilityActorInfo *ActorInfo, FGuid &OutToolItemGuid) {
    const AController *Controller = ResolveOwningController(ActorInfo);
    const UMythicHarvestFocusComponent *Focus = Controller
        ? Controller->FindComponentByClass<UMythicHarvestFocusComponent>()
        : nullptr;
    const UMythicControlsComponent *Controls = Controller ? Controller->FindComponentByClass<UMythicControlsComponent>() : nullptr;
    const FMythicHarvestNodeId Node = Focus
        ? Focus->GetReadyHarvestTarget(OutToolItemGuid, Controls && Controls->HasExplicitPrimaryHarvestAim())
        : FMythicHarvestNodeId();
    if (Controls && Controls->GetPrimaryHarvestNode().IsValid() && Controls->GetPrimaryHarvestNode() != Node) {
        OutToolItemGuid.Invalidate();
        return {};
    }
    return Node;
}

bool GatherMontageSectionNames(const UAnimMontage *Montage,
                               TArray<FName> &OutSectionNames) {
    OutSectionNames.Reset();
    const int32 SectionCount = Montage ? Montage->GetNumSections() : 0;
    for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex) {
        const FName SectionName = Montage->GetSectionName(SectionIndex);
        if (SectionName.IsNone()) {
            OutSectionNames.Reset();
            return false;
        }
        OutSectionNames.Add(SectionName);
    }
    return !OutSectionNames.IsEmpty();
}

// Mirrors the fragment-cached variant selection so a substituted montage stays prediction-stable: client and server
// derive the same section index from the shared activation prediction key.
FName SelectMontageSectionForPredictionKey(const FPredictionKey &PredictionKey,
                                           const TArray<FName> &SectionNames) {
    if (SectionNames.IsEmpty()) {
        return NAME_None;
    }
    const int32 SectionIndex = PredictionKey.IsValidKey()
        ? FRandomStream(static_cast<int32>(GetTypeHash(PredictionKey)))
              .RandRange(0, SectionNames.Num() - 1)
        : FMath::RandHelper(SectionNames.Num());
    return SectionNames.IsValidIndex(SectionIndex)
        ? SectionNames[SectionIndex]
        : NAME_None;
}

bool HasLivingAbilitySystem(const AActor *HitActor) {
    const UAbilitySystemComponent *AbilitySystem = IsValid(HitActor)
        ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(HitActor)
        : nullptr;
    return IsValid(AbilitySystem)
        && !AbilitySystem->HasMatchingGameplayTag(GAS_STATE_DEAD);
}

int32 NextHitSample(TConstArrayView<const UMythicAnimNotify_SphereOverlap*> Samples,
                    const UMythicAnimNotify_SphereOverlap* Sample, int32 Last) {
    // A looping slot can reference one notify at several authored times.
    for (int32 Index = Last + 1; Index < Samples.Num(); ++Index) {
        if (Samples[Index] == Sample) return Index;
    }
    return INDEX_NONE;
}
}

FMythicSwingTarget FMythicSwingTarget::FromHit(const FHitResult& Hit) {
    const AActor* Actor = Hit.GetActor();
    if (!::IsValid(Actor)) return {};
    const bool bResource = Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr;
    if (!bResource && HasLivingAbilitySystem(Actor)) {
        const auto Id = UMythicCombatRelationshipLibrary::ResolveEntityId(Actor);
        if (Id.IsValid()) return {Id};
    } else {
        const auto Target = FMythicDestructibleTargetIdentity::Resolve(Hit);
        if (Target.IsValid()) return {{}, FObjectKey(Target.TargetObject), Target.bPerInstance ? Target.InstanceIndex : INDEX_NONE};
        if (bResource) return {};
    }
    return {{}, FObjectKey(Actor)};
}

bool FMythicSwingContacts::Contains(const FMythicEntityId& Entity) const {
    return Entity.IsValid() && Targets.Contains(FMythicSwingTarget{Entity});
}

bool FMythicSwingContacts::Accept(const FMythicSwingTarget &Key, int32 MaxTargets, bool bResource) {
    if (!Key.IsValid() || (MaxTargets > 0 && Count(bResource) >= MaxTargets)) return false;
    bool bAlreadyHit;
    Targets.Add(Key, &bAlreadyHit);
    if (!bAlreadyHit && bResource) ++Resources;
    return !bAlreadyHit;
}

void FMythicSwingContacts::TakeNew(TArray<FHitResult>& Hits, int32 MaxTargets) {
    Hits.RemoveAll([&](const FHitResult &Hit) {
        return !Accept(FMythicSwingTarget::FromHit(Hit), MaxTargets, Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr);
    });
}

UMythicWeaponAttackAbility::UMythicWeaponAttackAbility(
    const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    // The client predicts a swing. Only the server can finish it and allow another.
    ReplicationPolicy = EGameplayAbilityReplicationPolicy::ReplicateNo;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
    NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnlyTermination;
    bServerRespectsRemoteAbilityCancellation = false;
    bRetriggerInstancedAbility = false;
    bReplicateInputDirectly = false;
    ActivationPolicy = EMythicAbilityActivationPolicy::WhileInputActive;
    // Replacing the swing on contact would skip the recovery used by the damage estimate.
    ActivationGroup = EMythicAbilityActivationGroup::Exclusive_Blocking;
    AbilityTriggers.Reset();
    CostGameplayEffectClass = nullptr;
    CooldownGameplayEffectClass = nullptr;
    AdditionalCosts.Reset();
    MaxCharges = 1;
    RechargeSeconds = 0.0f;
    CooldownCategoryTag = FGameplayTag();
}

bool UMythicWeaponAttackAbility::CommitAbility(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    FGameplayTagContainer *OptionalRelevantTags) {
    if (!CommitCheck(Handle, ActorInfo, ActivationInfo,
                     OptionalRelevantTags)) {
        return false;
    }

    // UGameplayAbility::CommitAbility unconditionally dispatches K2_CommitExecute after its native commit. This
    // final override retains GAS's commit notification while deliberately omitting that Blueprint event.
    CommitExecute(Handle, ActorInfo, ActivationInfo);
    ActorInfo->AbilitySystemComponent->NotifyAbilityCommit(this);
    return true;
}

bool UMythicWeaponAttackAbility::CommitAbilityCooldown(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const bool /*bForceCooldown*/,
    FGameplayTagContainer *OptionalRelevantTags) {
    return CommitCheck(Handle, ActorInfo, ActivationInfo,
                       OptionalRelevantTags);
}

bool UMythicWeaponAttackAbility::CommitAbilityCost(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    FGameplayTagContainer *OptionalRelevantTags) {
    return CommitCheck(Handle, ActorInfo, ActivationInfo,
                       OptionalRelevantTags);
}

bool UMythicWeaponAttackAbility::CommitCheck(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    FGameplayTagContainer *OptionalRelevantTags) {
    return UGameplayAbility::CommitCheck(
        Handle, ActorInfo, ActivationInfo, OptionalRelevantTags);
}

void UMythicWeaponAttackAbility::CommitExecute(
    const FGameplayAbilitySpecHandle /*Handle*/,
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    const FGameplayAbilityActivationInfo /*ActivationInfo*/) {
}

UGameplayEffect *
UMythicWeaponAttackAbility::GetCooldownGameplayEffect() const {
    return nullptr;
}

UGameplayEffect *UMythicWeaponAttackAbility::GetCostGameplayEffect() const {
    return nullptr;
}

bool UMythicWeaponAttackAbility::CheckCooldown(
    const FGameplayAbilitySpecHandle /*Handle*/,
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    FGameplayTagContainer * /*OptionalRelevantTags*/) const {
    return true;
}

bool UMythicWeaponAttackAbility::CheckCost(
    const FGameplayAbilitySpecHandle /*Handle*/,
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    FGameplayTagContainer * /*OptionalRelevantTags*/) const {
    return true;
}

void UMythicWeaponAttackAbility::ApplyCooldown(
    const FGameplayAbilitySpecHandle /*Handle*/,
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    const FGameplayAbilityActivationInfo /*ActivationInfo*/) const {
}

void UMythicWeaponAttackAbility::ApplyCost(
    const FGameplayAbilitySpecHandle /*Handle*/,
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    const FGameplayAbilityActivationInfo /*ActivationInfo*/) const {
}

bool UMythicWeaponAttackAbility::ShouldAbilityRespondToEvent(
    const FGameplayAbilityActorInfo * /*ActorInfo*/,
    const FGameplayEventData * /*Payload*/) const {
    return false;
}

void UMythicWeaponAttackAbility::OnGiveAbility(
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    // The engine implementation establishes CurrentActorInfo and routes an existing avatar through this class's
    // final OnAvatarSet. Calling the Mythic override would add Blueprint grant behavior and an OnSpawn policy that
    // are deliberately outside the weapon-attack contract.
    UGameplayAbility::OnGiveAbility(ActorInfo, Spec);
}

void UMythicWeaponAttackAbility::OnRemoveAbility(
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilitySpec &Spec) {
    InvalidateCachedContextTags();
    // Charges and shared cooldown categories are sealed off, so the Mythic override has no native cleanup to retain.
    UGameplayAbility::OnRemoveAbility(ActorInfo, Spec);
}

void UMythicWeaponAttackAbility::OnAvatarSet(
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilitySpec &Spec) {
    UGameplayAbility::OnAvatarSet(ActorInfo, Spec);
}

const UAttackFragment *UMythicWeaponAttackAbility::ResolveAttackFragment(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo) const {
    const UAbilitySystemComponent *ASC =
        ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
    const FGameplayAbilitySpec *Spec = ASC ? ASC->FindAbilitySpecFromHandle(Handle) : nullptr;
    const auto* Fragment=Cast<UAttackFragment>(Spec ? Spec->SourceObject.Get() : nullptr);
    return MythicWeaponAction::MatchesDefinition(Fragment) ? Fragment : nullptr;
}

const UAttackFragment *UMythicWeaponAttackAbility::ResolveSwing(FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo, EMythicAttackSourceDomain &Domain) const {
    const auto *Attack = ResolveAttackFragment(Handle, ActorInfo);
    Domain = ResolveAttackSourceDomain(Attack);
    if (!Attack || Domain == EMythicAttackSourceDomain::Invalid) {
        UE_LOG(Myth, Error, TEXT("Attack %s requires one matching weapon or tool fragment"), *GetPathName());
        return nullptr;
    }
    FText Error;
    if (Attack->ResolveRuntimeAttackContract(&Error)) return Attack;
    UE_LOG(Myth, Error, TEXT("Attack %s rejected %s. %s"), *GetPathName(), *GetNameSafe(Attack), *Error.ToString());
    return nullptr;
}

EMythicAttackSourceDomain UMythicWeaponAttackAbility::ResolveAttackSourceDomain(
    const UMythicItemInstance &Item) {
    const bool bWeapon = Item.HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    const bool bTool = Item.HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_TOOL);
    // An item claiming both domains is contradictory content and can never name one target policy.
    if (bWeapon == bTool) {
        return EMythicAttackSourceDomain::Invalid;
    }
    return bWeapon ? EMythicAttackSourceDomain::Weapon
                   : EMythicAttackSourceDomain::HarvestTool;
}

const UMythicHarvestToolTypeDefinition *
UMythicWeaponAttackAbility::ResolveHarvestToolFamily(
    const UAttackFragment *AttackFragment) {
    UMythicItemInstance *ItemInstance = AttackFragment
        ? AttackFragment->GetOwningItemInstance()
        : nullptr;
    const UHarvestToolFragment *HarvestTool =
        UHarvestToolFragment::FindOnItem(ItemInstance);
    return HarvestTool ? HarvestTool->ToolType.Get() : nullptr;
}

EMythicAttackSourceDomain UMythicWeaponAttackAbility::ResolveAttackSourceDomain(
    const UAttackFragment *AttackFragment) {
    const UMythicItemInstance *ItemInstance = AttackFragment
        ? AttackFragment->GetOwningItemInstance()
        : nullptr;
    if (!IsValid(ItemInstance)) {
        return EMythicAttackSourceDomain::Invalid;
    }
    const auto Domain = ResolveAttackSourceDomain(*ItemInstance);
    return AttackFragment->IsSecondaryAttack() && Domain!=EMythicAttackSourceDomain::Weapon
        ? EMythicAttackSourceDomain::Invalid : Domain;
}

bool UMythicWeaponAttackAbility::IsTargetAllowedForSourceDomain(
    const EMythicAttackSourceDomain SourceDomain,
    const bool bHasLivingAbilitySystem,
    const bool bIsDestructible,
    const bool bIsHarvestableResource) {
    // A tool is worn, not wielded: its swing exists only to work a node, so it can never reach a living target or a
    // plain destructible no matter what the contact geometry returns.
    if (SourceDomain == EMythicAttackSourceDomain::HarvestTool) {
        return bIsHarvestableResource;
    }
    if (SourceDomain != EMythicAttackSourceDomain::Weapon) {
        return false;
    }
    // The weapon owns combat, so it reaches every target class: living targets, plain destructibles, and harvestable
    // nodes, where the harvest service decides whether the required tool is slotted.
    return bIsHarvestableResource || bIsDestructible || bHasLivingAbilitySystem;
}

bool UMythicWeaponAttackAbility::IsHitAllowed(const FHitResult& Hit, EMythicAttackSourceDomain SourceDomain,
                                             const AActor* AvatarActor) {
    const AActor* Actor = Hit.GetActor();
    if (!IsValid(Actor) || Actor == AvatarActor) return false;
    const bool bResource = Cast<UMythicResourceISM>(Hit.GetComponent()) != nullptr;
    return IsTargetAllowedForSourceDomain(SourceDomain, !bResource && HasLivingAbilitySystem(Actor),
        !bResource && FMythicDestructibleTargetIdentity::Resolve(Hit).IsValid(), bResource);
}

void UMythicWeaponAttackAbility::FilterTargetHitsForSourceDomain(
    TArray<FHitResult> &InOutHits,
    const EMythicAttackSourceDomain SourceDomain,
    const AActor *AvatarActor) {
    InOutHits.RemoveAll([=](const FHitResult& Hit) { return !IsHitAllowed(Hit, SourceDomain, AvatarActor); });
}

FGameplayAbilitySpecHandle UMythicWeaponAttackAbility::FindHarvestAttackSpec(
    const UAbilitySystemComponent &ASC, const FGuid &ToolItemGuid) {
    if (!ToolItemGuid.IsValid()) {
        return {};
    }
    FGameplayAbilitySpecHandle Found;
    for (const FGameplayAbilitySpec &Spec : ASC.GetActivatableAbilities()) {
        const UAttackFragment *ToolAttack = Cast<UAttackFragment>(Spec.SourceObject.Get());
        if (!Spec.PendingRemove && Spec.GetDynamicSpecSourceTags().HasTagExact(INPUT_ACTION_ATTACK)
            && Cast<UMythicWeaponAttackAbility>(Spec.Ability) && ToolAttack && !ToolAttack->IsSecondaryAttack()
            && ResolveAttackSourceDomain(ToolAttack) == EMythicAttackSourceDomain::HarvestTool
            && ToolAttack->GetOwningItemInstance()->GetItemInstanceGuid() == ToolItemGuid) {
            if (Found.IsValid()) {
                return {};
            }
            Found = Spec.Handle;
        }
    }
    return Found;
}

UAnimMontage *UMythicWeaponAttackAbility::ResolveHarvestFamilyMontage(
    const UAttackFragment *AttackFragment) {
    const UMythicHarvestToolTypeDefinition *Family =
        ResolveHarvestToolFamily(AttackFragment);
    if (!Family || Family->HarvestMontage.IsNull()) {
        return nullptr;
    }
    // The rejection is cached alongside the acceptance so a content defect is reported once, not once per swing.
    if (CachedHarvestFamily.Get() == Family) {
        return CachedHarvestFamilyMontage;
    }

    CachedHarvestFamily = Family;
    CachedHarvestFamilyMontage = nullptr;
    UAnimMontage *FamilyMontage = Family->HarvestMontage.LoadSynchronous();
    FText ContractError;
    // The hit pipeline only accepts samples authorized from the montage it is playing. A family swing without an
    // authored hit sample would therefore swing forever and never land, so it is refused rather than played.
    if (!FamilyMontage
        || !UAttackFragment::IsAttackMontageContractValid(FamilyMontage,
                                                          &ContractError)) {
        UE_LOG(Myth, Error,
               TEXT("Harvest tool family %s authors a Harvest Montage that cannot carry a landing swing (%s); the granting item's own montage is used instead"),
               *GetNameSafe(Family),
               ContractError.IsEmpty() ? TEXT("montage failed to load")
                                       : *ContractError.ToString());
        return nullptr;
    }
    CachedHarvestFamilyMontage = FamilyMontage;
    return FamilyMontage;
}

bool UMythicWeaponAttackAbility::CanActivateAbility(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayTagContainer *SourceTags,
    const FGameplayTagContainer *TargetTags,
    FGameplayTagContainer *OptionalRelevantTags) const {
    if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags,
                                   OptionalRelevantTags)) {
        return false;
    }

    EMythicAttackSourceDomain SourceDomain;
    const auto *AttackFragment = ResolveSwing(Handle, ActorInfo, SourceDomain);
    if (!AttackFragment) return false;
    UMythicItemInstance *SourceItem = AttackFragment->GetOwningItemInstance();
    const UDurabilityFragment *Durability = SourceItem
        ? SourceItem->GetFragment<UDurabilityFragment>()
        : nullptr;
    // Refusing the player's primary action must never be silent: name the exact condition, because "nothing happens
    // on left click" is otherwise indistinguishable from the input never arriving.
    if (!IsSourceItemEquipped(ActorInfo, SourceItem)) {
        const UMythicInventoryComponent *SourceInventory = IsValid(SourceItem)
            ? SourceItem->GetInventoryComponent()
            : nullptr;
        const TArray<FMythicInventorySlotEntry> *Slots =
            SourceInventory ? &SourceInventory->GetAllSlots() : nullptr;
        const int32 SlotIndex = IsValid(SourceItem) ? SourceItem->GetSlot() : INDEX_NONE;
        const bool bSlotValid = Slots && Slots->IsValidIndex(SlotIndex);
        UE_LOG(Myth, Warning,
               TEXT("Weapon attack %s rejected its source: item=%s inventory=%s slot=%d slotValid=%s gearSlot=%s occupantMatches=%s providerOwnsInventory=%s"),
               *GetPathName(), *GetNameSafe(SourceItem), *GetNameSafe(SourceInventory), SlotIndex,
               bSlotValid ? TEXT("yes") : TEXT("no"),
               bSlotValid && (*Slots)[SlotIndex].AppliesEquipmentEffects() ? TEXT("yes") : TEXT("no"),
               bSlotValid && (*Slots)[SlotIndex].SlottedItemInstance.Get() == SourceItem ? TEXT("yes") : TEXT("no"),
               ResolveInventoryProvider(ActorInfo)
                   && SourceInventory
                   && ResolveInventoryProvider(ActorInfo)->GetInventoryView().Contains(
                          const_cast<UMythicInventoryComponent *>(SourceInventory))
                   ? TEXT("yes") : TEXT("no"));
        return false;
    }
    if (Durability && Durability->IsBroken()) {
        UE_LOG(Myth, Warning, TEXT("Weapon attack %s rejected a broken physical source %s"),
               *GetPathName(), *GetNameSafe(SourceItem));
        return false;
    }
    if (SourceDomain == EMythicAttackSourceDomain::HarvestTool && ActorInfo->IsLocallyControlled()) {
        FGuid ToolItemGuid;
        return ResolveReadyHarvestTarget(ActorInfo, ToolItemGuid).IsValid()
            && ToolItemGuid == SourceItem->GetItemInstanceGuid();
    }
    return true;
}

void UMythicWeaponAttackAbility::ActivateAbility(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const FGameplayEventData *TriggerEventData) {
    // Deliberately do not call UGameplayAbility::ActivateAbility: its only behavior here would be dispatching the
    // Blueprint ActivateAbility graph, which would let a child replace this canonical sequence.
    LastHitSample = INDEX_NONE;
    Contacts = {};
    bWearPaid = false;
    bEndingNativeLifecycle = false;
    HitEventTask = nullptr;
    MontageTask = nullptr;
    AuthorizedHitSamples.Reset();
    ActiveSourceDomain = EMythicAttackSourceDomain::Invalid;
    ActiveDamageMultiplier=1.0f; ActiveAttackRateMultiplier=1.0f;
    ActiveHarvestCycleToken = FMythicHarvestAttackCycleToken();
    ActiveHarvestNodeId = FMythicHarvestNodeId();
    ActiveHarvestGeneration = 0;
    UnregisterActiveMontageInstance();

    const UAttackFragment *AttackFragment = ResolveAttackFragment(Handle, ActorInfo);
    if (ResolveAttackSourceDomain(AttackFragment) != EMythicAttackSourceDomain::HarvestTool) {
        StartSwing();
        return;
    }

    UAbilitySystemComponent *ASC = ActorInfo->AbilitySystemComponent.Get();
    const FPredictionKey PredictionKey = ActivationInfo.GetActivationPredictionKey();
    if (!ActorInfo->IsLocallyControlled()) {
        HarvestTargetDataListener = ASC->AbilityTargetDataSetDelegate(Handle, PredictionKey)
            .AddUObject(this, &ThisClass::ReceiveHarvestTarget);
        GetWorld()->GetTimerManager().SetTimer(
            HarvestTargetTimeout, FTimerDelegate::CreateUObject(this, &ThisClass::FinishAttack, true),
            2.0f, false);
        ASC->CallReplicatedTargetDataDelegatesIfSet(Handle, PredictionKey);
        return;
    }

    FGuid ToolItemGuid;
    ActiveHarvestNodeId = ResolveReadyHarvestTarget(ActorInfo, ToolItemGuid);
    if (!ActiveHarvestNodeId.IsValid()
        || AttackFragment->GetOwningItemInstance()->GetItemInstanceGuid() != ToolItemGuid) {
        FinishAttack(true);
        return;
    }
    if (ActorInfo->IsNetAuthority()) {
        if (!ValidateHarvestTarget(*AttackFragment)) {
            FinishAttack(true);
            return;
        }
    }
    else {
        FScopedPredictionWindow Prediction(ASC, true);
        FGameplayAbilityTargetDataHandle Data;
        auto *Target = new FMythicHarvestAttackTargetData();
        Target->NodeGuid = ActiveHarvestNodeId.GetGuid();
        Data.Add(Target);
        ASC->CallServerSetReplicatedTargetData(
            Handle, PredictionKey, Data, FGameplayTag(), ASC->ScopedPredictionKey);
    }
    StartSwing();
}

void UMythicWeaponAttackAbility::ReceiveHarvestTarget(
    const FGameplayAbilityTargetDataHandle &Data, FGameplayTag) {
    if (!IsActive() || !HarvestTargetDataListener.IsValid()) {
        return;
    }
    StopWaitingForHarvestTarget();
    const FGameplayAbilityTargetData *Entry = Data.Num() == 1 ? Data.Get(0) : nullptr;
    if (Entry && Entry->GetScriptStruct() == FMythicHarvestAttackTargetData::StaticStruct()) {
        ActiveHarvestNodeId = FMythicHarvestNodeId(
            static_cast<const FMythicHarvestAttackTargetData *>(Entry)->NodeGuid);
    }
    GetAbilitySystemComponentFromActorInfo()->ConsumeClientReplicatedTargetData(
        CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey());
    const UAttackFragment *AttackFragment = ResolveAttackFragment(CurrentSpecHandle, CurrentActorInfo);
    if (!AttackFragment || !ValidateHarvestTarget(*AttackFragment)) {
        FinishAttack(true);
        return;
    }
    StartSwing();
}

void UMythicWeaponAttackAbility::StopWaitingForHarvestTarget() {
    if (HarvestTargetDataListener.IsValid()) {
        if (UAbilitySystemComponent *ASC = GetAbilitySystemComponentFromActorInfo()) {
            ASC->AbilityTargetDataSetDelegate(CurrentSpecHandle, CurrentActivationInfo.GetActivationPredictionKey())
                .Remove(HarvestTargetDataListener);
        }
        HarvestTargetDataListener.Reset();
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(HarvestTargetTimeout);
    }
}

bool UMythicWeaponAttackAbility::ValidateHarvestTarget(const UAttackFragment &AttackFragment) {
    UMythicItemInstance *Item = AttackFragment.GetOwningItemInstance();
    const UHarvestToolFragment *Tool = UHarvestToolFragment::FindOnItem(Item);
    const UDurabilityFragment *Durability = Item ? Item->GetFragment<UDurabilityFragment>() : nullptr;
    const APawn *Pawn = Cast<APawn>(GetAvatarActorFromActorInfo());
    UWorld *World = GetWorld();
    const UMythicHarvestWorldSubsystem *Harvest = World
        ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
    FHitResult Contact;
    if (!Tool || !Durability || Durability->IsBroken() || !IsSourceItemEquipped(CurrentActorInfo, Item)
        || !Pawn || !Harvest || !ActiveHarvestNodeId.IsValid()
        || !Harvest->ResolveFocusedHarvestHit(*Pawn, ActiveHarvestNodeId, Contact, ActiveHarvestGeneration)
        || !UMythicResourceISM::IsInHarvestFacing(*Pawn, Contact.ImpactPoint)) {
        return false;
    }
    const UMythicResourceISM *Resource = CastChecked<UMythicResourceISM>(Contact.GetComponent());
    const UMythicHarvestableDefinition *Definition = Resource->HarvestableDefinition.Get();
    return Definition && Definition->RequiredToolType == Tool->ToolType
        && Tool->ToolTier >= Definition->MinimumToolTier;
}

void UMythicWeaponAttackAbility::StartSwing() {
    const FGameplayAbilitySpecHandle Handle = CurrentSpecHandle;
    const FGameplayAbilityActorInfo *ActorInfo = CurrentActorInfo;
    const FGameplayAbilityActivationInfo ActivationInfo = CurrentActivationInfo;
    FText ConfigurationError;
    EMythicAttackSourceDomain SourceDomain;
    const auto *AttackFragment = ResolveSwing(Handle, ActorInfo, SourceDomain);
    if (!AttackFragment) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }
    UAnimMontage *AttackMontage = AttackFragment->AttackConfig.AttackMontage;
    ActiveSourceDomain = SourceDomain;
    if (const auto* Heavy=Cast<UWeaponSecondaryAttackFragment>(AttackFragment)) {
        ActiveDamageMultiplier=Heavy->DamageMultiplier;
        ActiveAttackRateMultiplier=Heavy->AttackRateMultiplier;
    }

    // The tool is worn, never wielded; only its animation is substituted. An unauthored or contract-breaking family
    // swing falls back to the granting item's validated montage, because no swing at all is the worse failure.
    if (SourceDomain == EMythicAttackSourceDomain::HarvestTool) {
        if (UAnimMontage *FamilyMontage =
                ResolveHarvestFamilyMontage(AttackFragment)) {
            AttackMontage = FamilyMontage;
        }
    }

    FName SelectedSection = NAME_None;
    TArray<const UMythicAnimNotify_SphereOverlap *> ResolvedHitSamples;
    bool bResolvedSamples = false;
    if (AttackMontage == AttackFragment->AttackConfig.AttackMontage) {
        SelectedSection = SelectAttackMontageSection(AttackFragment);
        bResolvedSamples = AttackFragment->GetRuntimeAuthorizedHitSamples(
            SelectedSection, ResolvedHitSamples, &ConfigurationError);
    }
    else {
        TArray<FName> SectionNames;
        if (GatherMontageSectionNames(AttackMontage, SectionNames)) {
            SelectedSection = SelectMontageSectionForPredictionKey(
                GetCurrentActivationInfo().GetActivationPredictionKey(),
                SectionNames);
            bResolvedSamples = UAttackFragment::FindCanonicalHitNotifiesForSection(
                AttackMontage, SelectedSection, ResolvedHitSamples,
                &ConfigurationError);
        }
        else {
            SetConfigurationError(
                &ConfigurationError,
                TEXT("substituted tool montage exposes no named attack-variant section"));
        }
    }
    const float PlayRate = GetClampedAttackSpeedPlayRate()*ActiveAttackRateMultiplier;
    for (const UMythicAnimNotify_SphereOverlap *Sample : ResolvedHitSamples) {
        AuthorizedHitSamples.Add(Sample);
    }
    const bool bHasCanonicalMontageRateScale =
        UAttackFragment::HasCanonicalMontageRateScale(AttackMontage);
    if (!bHasCanonicalMontageRateScale && ConfigurationError.IsEmpty()) {
        SetConfigurationError(
            &ConfigurationError,
            TEXT("Set montage Rate Scale to 1 so Attack Speed controls the timing."));
    }
    if (SelectedSection.IsNone() || !FMath::IsFinite(PlayRate)
        || PlayRate <= KINDA_SMALL_NUMBER || !bHasCanonicalMontageRateScale
        || !bResolvedSamples
        || AuthorizedHitSamples.IsEmpty()) {
        UE_LOG(Myth, Error,
               TEXT("Weapon attack %s could not resolve a valid section, play rate, or hit samples: %s"),
               *GetPathName(), *ConfigurationError.ToString());
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    if (!CommitAbility(Handle, ActorInfo, ActivationInfo)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    if (HasAuthority(&ActivationInfo)) {
        UWorld *World = GetWorld();
        UMythicHarvestWorldSubsystem *HarvestSubsystem = World
            ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
        if (!HarvestSubsystem
            || !HarvestSubsystem->BeginAttackCycle(
                *this, *AttackFragment, *AttackMontage, Handle,
                ActiveHarvestCycleToken)) {
            UE_LOG(Myth, Warning,
                   TEXT("Attack %s committed without harvest-cycle provenance; every resource contact this swing makes will fail closed."),
                   *GetPathName());
        }
    }

    HitEventTask = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(
        this, GAS_EVENT_HITBOX, nullptr, false, true);
    MontageTask = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
        this, TEXT("CanonicalWeaponAttack"), AttackMontage, PlayRate,
        SelectedSection, true);
    if (!HitEventTask || !MontageTask) {
        UE_LOG(Myth, Error, TEXT("Weapon attack %s could not create canonical tasks"),
               *GetPathName());
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    HitEventTask->EventReceived.AddDynamic(
        this, &UMythicWeaponAttackAbility::HandleHitEvent);
    MontageTask->OnCompleted.AddDynamic(
        this, &UMythicWeaponAttackAbility::HandleMontageCompleted);
    MontageTask->OnInterrupted.AddDynamic(
        this, &UMythicWeaponAttackAbility::HandleMontageInterrupted);
    MontageTask->OnCancelled.AddDynamic(
        this, &UMythicWeaponAttackAbility::HandleMontageCancelled);

    // The task stays subscribed for the whole section. Foreign events cannot advance it.
    HitEventTask->ReadyForActivation();
    if (IsActive()) {
        MontageTask->ReadyForActivation();
        if (IsActive() && !RegisterActiveMontageInstance(AttackMontage)) {
            UE_LOG(Myth, Error,
                   TEXT("Weapon attack %s could not register its montage-instance identity"),
                   *GetPathName());
            EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        }
    }
}

FMythicDamageContainerSpec UMythicWeaponAttackAbility::MakeDamageContainerSpec(const FMythicDamageContainer& Container,int32 OverrideGameplayLevel) {
    if (!IsActive() || ActiveSourceDomain==EMythicAttackSourceDomain::Invalid) return {};
    auto Spec=Super::MakeDamageContainerSpec(Container,OverrideGameplayLevel);
    if (auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(Spec.EffectContextHandle)) {
        // Calculation/application share this context. Only application consumes its bonus, after Dmg.Pre reactions.
        Context->SetBonusDamageMultiplier(Context->GetBonusDamageMultiplier()*ActiveDamageMultiplier);
    }
    return Spec;
}

bool UMythicWeaponAttackAbility::ResolveContact(const UMythicAnimNotify_SphereOverlap &Sample,
                                               const UMythicAnimNotify_SphereOverlap *&Previous) const {
    const int32 Index = NextHitSample(AuthorizedHitSamples, &Sample, LastHitSample);
    if (Index == INDEX_NONE || (ActiveSourceDomain == EMythicAttackSourceDomain::HarvestTool && LastHitSample != INDEX_NONE)) return false;
    Previous = Index > 0 ? AuthorizedHitSamples[Index - 1] : nullptr;
    return true;
}

bool UMythicWeaponAttackAbility::TryConsumeExpectedHitEvent(
    const TConstArrayView<const UMythicAnimNotify_SphereOverlap *> AuthorizedSamples,
    const UObject *ExpectedActivationToken,
    const FGameplayEventData &HitEvent, int32 &LastSample) {
    const auto* Sample = Cast<UMythicAnimNotify_SphereOverlap>(HitEvent.OptionalObject.Get());
    if (!ExpectedActivationToken || HitEvent.OptionalObject2.Get() != ExpectedActivationToken
        || HitEvent.EventTag != GAS_EVENT_HITBOX || !Sample || Sample->GetClass() != UMythicAnimNotify_SphereOverlap::StaticClass()) {
        return false;
    }
    const int32 Next = NextHitSample(AuthorizedSamples, Sample, LastSample);
    if (Next == INDEX_NONE) return false;
    LastSample = Next;
    return true;
}

UObject *UMythicWeaponAttackAbility::ResolveMontageActivationToken(
    const USkeletalMeshComponent *MeshComponent, const int32 MontageInstanceId) {
    if (!MeshComponent || MontageInstanceId == INDEX_NONE) {
        return nullptr;
    }
    FWeaponAttackMontageInstanceKey Key{MeshComponent, MontageInstanceId};
    TWeakObjectPtr<UMythicWeaponAttackAbility> *Entry =
        WeaponAttackMontageRegistry().Find(Key);
    UMythicWeaponAttackAbility *Ability = Entry ? Entry->Get() : nullptr;
    if (!Ability || !Ability->IsActive()) {
        WeaponAttackMontageRegistry().Remove(Key);
        return nullptr;
    }
    return Ability;
}

bool UMythicWeaponAttackAbility::RegisterActiveMontageInstance(
    const UAnimMontage *AttackMontage) {
    UnregisterActiveMontageInstance();
    USkeletalMeshComponent *MeshComponent = CurrentActorInfo
        ? CurrentActorInfo->SkeletalMeshComponent.Get()
        : nullptr;
    UAnimInstance *AnimInstance = MeshComponent
        ? MeshComponent->GetAnimInstance()
        : nullptr;
    FAnimMontageInstance *MontageInstance = AnimInstance
        ? AnimInstance->GetActiveInstanceForMontage(AttackMontage)
        : nullptr;
    if (!MeshComponent || !MontageInstance) {
        return false;
    }

    RegisteredMontageMesh = MeshComponent;
    RegisteredMontageInstanceId = MontageInstance->GetInstanceID();
    FWeaponAttackMontageInstanceKey Key{MeshComponent,
                                       RegisteredMontageInstanceId};
    WeaponAttackMontageRegistry().Add(Key, this);
    return true;
}

void UMythicWeaponAttackAbility::UnregisterActiveMontageInstance() {
    if (RegisteredMontageMesh && RegisteredMontageInstanceId != INDEX_NONE) {
        const FWeaponAttackMontageInstanceKey Key{
            RegisteredMontageMesh.Get(), RegisteredMontageInstanceId};
        const TWeakObjectPtr<UMythicWeaponAttackAbility> *Entry =
            WeaponAttackMontageRegistry().Find(Key);
        if (Entry && Entry->Get() == this) {
            WeaponAttackMontageRegistry().Remove(Key);
        }
    }
    RegisteredMontageMesh = nullptr;
    RegisteredMontageInstanceId = INDEX_NONE;
}

void UMythicWeaponAttackAbility::ResolveCanonicalEventHits(
    const FGameplayEventData &HitEvent, TArray<FHitResult> &OutHits) {
    OutHits.Reset();
    for (int32 Index = 0; Index < HitEvent.TargetData.Num(); ++Index) {
        const FGameplayAbilityTargetData *TargetData = HitEvent.TargetData.Get(Index);
        if (!TargetData) {
            continue;
        }
        if (const FHitResult *HitResult = TargetData->GetHitResult()) {
            OutHits.Add(*HitResult);
            continue;
        }
        for (const TWeakObjectPtr<AActor> &WeakActor : TargetData->GetActors()) {
            if (AActor *Actor = WeakActor.Get()) {
                OutHits.Emplace(Actor, nullptr, Actor->GetActorLocation(),
                                FVector::ZeroVector);
            }
        }
    }
    if (OutHits.IsEmpty()) {
        if (AActor *PayloadTarget = const_cast<AActor *>(HitEvent.Target.Get())) {
            OutHits.Emplace(PayloadTarget, nullptr,
                            PayloadTarget->GetActorLocation(),
                            FVector::ZeroVector);
        }
    }
}

bool UMythicWeaponAttackAbility::MakeHarvestStruckEvent(
    const FMythicHarvestResult &Result, AActor *Striker, AActor *ResourceActor,
    FGameplayEventData &OutEvent) {
    if (!Result.WasAccepted()) {
        return false;
    }
    OutEvent = FGameplayEventData();
    OutEvent.EventTag = GAS_EVENT_HARVEST_STRUCK;
    OutEvent.Instigator = Striker;
    OutEvent.Target = ResourceActor;
    OutEvent.EventMagnitude =
        static_cast<float>(Result.AppliedWork.ToWorkUnits());
    if (Result.Outcome == EMythicHarvestOutcome::Completed) {
        OutEvent.InstigatorTags.AddTag(HARVEST_FELLED);
    }
    return true;
}

bool UMythicWeaponAttackAbility::RaiseHarvestStruck(
    UAbilitySystemComponent *StrikerAbilitySystem, AActor *Striker,
    AActor *ResourceActor, const FMythicHarvestResult &Result) {
    FGameplayEventData Event;
    if (!StrikerAbilitySystem
        || !MakeHarvestStruckEvent(Result, Striker, ResourceActor, Event)) {
        return false;
    }
    StrikerAbilitySystem->HandleGameplayEvent(GAS_EVENT_HARVEST_STRUCK, &Event);
    return true;
}

void UMythicWeaponAttackAbility::HandleHitEvent(FGameplayEventData HitEvent) {
    if (!IsActive()
        || !TryConsumeExpectedHitEvent(AuthorizedHitSamples, this, HitEvent,
                                       LastHitSample)) {
        return;
    }

    if (!HasAuthority(&CurrentActivationInfo)) {
        return;
    }

    UWorld *World = GetWorld();
    UMythicHarvestWorldSubsystem *HarvestSubsystem = World
        ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
    APawn *Avatar = Cast<APawn>(GetAvatarActorFromActorInfo());
    TArray<FHitResult> Hits;
    if (ActiveSourceDomain == EMythicAttackSourceDomain::HarvestTool) {
        FHitResult Contact;
        uint32 Generation = 0;
        if (!HarvestSubsystem || !Avatar
            || !HarvestSubsystem->ResolveFocusedHarvestHit(*Avatar, ActiveHarvestNodeId, Contact, Generation)
            || Generation != ActiveHarvestGeneration) {
            return;
        }
        Hits.Add(Contact);
    }
    else {
        ResolveCanonicalEventHits(HitEvent, Hits);
        const auto* Source = GetAvatarActorFromActorInfo();
        FilterTargetHitsForSourceDomain(Hits, ActiveSourceDomain, Source);
    }
    const auto *Sample = AuthorizedHitSamples[LastHitSample];
    Contacts.TakeNew(Hits, Sample->MaxTargets);
    TConstArrayView<FMythicMassContact> MassHits;
    if (PendingContacts && PendingContacts->Sample == Sample && ActiveSourceDomain == EMythicAttackSourceDomain::Weapon) {
        auto &Confirmed = PendingContacts->Hits;
        Confirmed.RemoveAll([&](const FMythicMassContact &Contact) {
            return !Contacts.Accept({Contact.Target.Id}, Sample->MaxTargets, false);
        });
        MassHits = Confirmed;
    }
    if (Hits.IsEmpty() && MassHits.IsEmpty()) return;

    TArray<TPair<AActor *, FMythicHarvestResult>, TInlineAllocator<4>> AcceptedHarvests;
    const UAttackFragment *AttackFragment = ResolveAttackFragment(
        CurrentSpecHandle, CurrentActorInfo);
    AController *Controller = Avatar ? Avatar->GetController() : nullptr;

    Hits.RemoveAll([&](const FHitResult& Hit) {
        auto* Resource = Cast<UMythicResourceISM>(Hit.GetComponent());
        if (!Resource) return false;
        FPrimitiveInstanceId RuntimeInstanceId;
        FMythicHarvestNodeId NodeId;
        uint32 ExpectedGeneration = 0;
        if (!HarvestSubsystem || !AttackFragment || Hit.Item == INDEX_NONE
            || !HarvestSubsystem->ResolveHarvestTarget(
                *Resource, Hit.Item, RuntimeInstanceId, NodeId,
                ExpectedGeneration)) {
            return true;
        }

        FMythicHarvestRequest Request;
        Request.AuthorityAvatar = Avatar;
        Request.AuthorityController = Controller;
        Request.SourceAttackFragment =
            const_cast<UAttackFragment *>(AttackFragment);
        Request.ActiveAttackAbility = this;
        Request.AttackCycleToken = ActiveHarvestCycleToken;
        Request.TargetResource = Resource;
        Request.RuntimeInstanceId = RuntimeInstanceId;
        Request.ExpectedGeneration = ExpectedGeneration;
        Request.AuthoritativeHit = Hit;
        const FMythicHarvestResult HarvestResult =
            HarvestSubsystem->TryApplyHarvest(Request);
        if (!HarvestResult.WasAccepted()) {
            return true;
        }
        bWearPaid = true;
        AcceptedHarvests.Emplace(Resource->GetOwner(), HarvestResult);
        return true;
    });

    if ((!Hits.IsEmpty() || !MassHits.IsEmpty()) && IsActive()) {
        // An accepted harvest already settled its tool cost. Combat pays at most once across all samples.
        if (!bWearPaid && !TryApplySourceDurabilityWear(GetDefault<UMythicCombatSettings>()->WeaponWearPerHit)) {
            FinishAttack(true);
            return;
        }
        bWearPaid = true;
        ApplyDamageContainerNative(MythicWeaponDamage::MakeDamageContainer(), Hits, {}, -1, false, MassHits);
    }

    // After the swing's wear and damage have settled, so a rune answering a bite never runs inside the harvest
    // transaction or ahead of the combat dispatch.
    for (const TPair<AActor *, FMythicHarvestResult> &Accepted : AcceptedHarvests) {
        RaiseHarvestStruck(GetAbilitySystemComponentFromActorInfo(),
                           GetAvatarActorFromActorInfo(), Accepted.Key,
                           Accepted.Value);
    }
}

void UMythicWeaponAttackAbility::HandleMontageCompleted() {
    FinishAttack(false);
}

void UMythicWeaponAttackAbility::HandleMontageInterrupted() {
    FinishAttack(true);
}

void UMythicWeaponAttackAbility::HandleMontageCancelled() {
    FinishAttack(true);
}

void UMythicWeaponAttackAbility::FinishAttack(const bool bWasCancelled) {
    if (bEndingNativeLifecycle || !IsActive()) {
        return;
    }
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true,
               bWasCancelled);
}

void UMythicWeaponAttackAbility::EndAbility(
    const FGameplayAbilitySpecHandle Handle,
    const FGameplayAbilityActorInfo *ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo,
    const bool bReplicateEndAbility,
    const bool bWasCancelled) {
    if (bEndingNativeLifecycle || !IsEndAbilityValid(Handle, ActorInfo)) {
        return;
    }

    bEndingNativeLifecycle = true;
    StopWaitingForHarvestTarget();
    if (ActiveHarvestCycleToken.IsValid()) {
        if (UWorld *World = GetWorld()) {
            if (UMythicHarvestWorldSubsystem *HarvestSubsystem =
                    World->GetSubsystem<UMythicHarvestWorldSubsystem>()) {
                HarvestSubsystem->EndAttackCycle(ActiveHarvestCycleToken, this);
            }
        }
    }
    ActiveHarvestCycleToken = FMythicHarvestAttackCycleToken();
    UnregisterActiveMontageInstance();
    HitEventTask = nullptr;
    MontageTask = nullptr;
    AuthorizedHitSamples.Reset();
    ActiveSourceDomain = EMythicAttackSourceDomain::Invalid;
    ActiveDamageMultiplier=1.0f; ActiveAttackRateMultiplier=1.0f;
    Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility,
                      bWasCancelled);
    LastHitSample = INDEX_NONE;
    Contacts = {};
    bWearPaid = false;
    bEndingNativeLifecycle = false;
}
