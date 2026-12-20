#pragma once

#include "CoreMinimal.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GameplayTagContainer.h"
#include "UObject/ObjectKey.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Harvesting/MythicHarvestTypes.h"
#include "MythicWeaponAttackAbility.generated.h"

class UAbilitySystemComponent;
class UAbilityTask_PlayMontageAndWait;
class UAbilityTask_WaitGameplayEvent;
class UAnimMontage;
class UAttackFragment;
class UMythicItemInstance;
class UGameplayEffect;
class UMythicAnimNotify_SphereOverlap;
class UMythicHarvestToolTypeDefinition;
class USkeletalMeshComponent;
struct FGameplayEventData;

/** Native target domain resolved from the exact item that granted an attack ability. A weapon owns combat and reaches
 *  every target class; a harvesting tool sitting in its own gear slot reaches nothing but a harvest node. */
enum class EMythicAttackSourceDomain : uint8 {
    Invalid,
    Weapon,
    HarvestTool
};

/** One living identity can change bodies mid-swing. A single resource component can own many nodes. */
struct MYTHIC_API FMythicSwingTarget {
    FMythicEntityId Entity;
    FObjectKey Object;
    int32 Instance = INDEX_NONE;

    static FMythicSwingTarget FromHit(const FHitResult& Hit);
    bool IsValid() const { return Entity.IsValid() || Object != FObjectKey{}; }
    bool operator==(const FMythicSwingTarget&) const = default;
    friend uint32 GetTypeHash(const FMythicSwingTarget& Target) {
        return Target.Entity.IsValid() ? GetTypeHash(Target.Entity) : HashCombine(GetTypeHash(Target.Object), GetTypeHash(Target.Instance));
    }
};

struct MYTHIC_API FMythicSwingContacts {
    bool Contains(const FMythicEntityId& Entity) const;
    bool Contains(const FMythicSwingTarget& Target) const { return Targets.Contains(Target); }
    int32 Count(bool bResources) const { return bResources ? Resources : Targets.Num() - Resources; }
    bool Accept(const FMythicSwingTarget &Key, int32 MaxTargets, bool bResource);
    void TakeNew(TArray<FHitResult>& Hits, int32 MaxTargets);

private:
    TSet<FMythicSwingTarget> Targets;
    int32 Resources = 0;
};

/**
 * Canonical execution path for an item-granted weapon attack.
 *
 * The native class owns source validation, commit, prediction-stable variant selection, attack-speed cadence,
 * swept contacts, damage dispatch, and every terminal montage path. Blueprint children are presentation
 * and target-selection assets only; they cannot replace the activation graph or author a second damage cadence.
 */
UCLASS(
    Abstract, Blueprintable, HideCategories = (Advanced, Triggers),
    meta = (KismetHideOverrides =
                "K2_ShouldAbilityRespondToEvent,K2_CanActivateAbility,K2_ActivateAbility,K2_ActivateAbilityFromEvent,K2_CommitExecute,K2_OnEndAbility,BP_EditSpecValues,K2_OnAbilityAdded,K2_OnAbilityRemoved,K2_OnAvatarSet"))
class MYTHIC_API UMythicWeaponAttackAbility : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicWeaponAttackAbility(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    /** Returns true only when this class has the sealed network, activation-group, and cadence policy. */
    bool IsCanonicalWeaponAttackConfiguration(FText *OutError = nullptr) const;

    /** Returns true when a Blueprint class serializes any hook outside the target-filter presentation seam. */
    static bool HasForbiddenBlueprintHookOverride(
        const UClass *AbilityClass, FName *OutFunctionName = nullptr);

    /** Returns true when AbilityClass inherits the native default FilterWeaponAttackTargets without overrides. */
    static bool UsesDefaultWeaponAttackTargetFilter(const UClass *AbilityClass);

    /** Clears cached Blueprint-hook / target-filter reflection results (or all entries when AbilityClass is null). */
    static void InvalidateClassValidationCache(const UClass *AbilityClass = nullptr);

    /** Only the next occurrence of an authorized sample on this activation can advance the sweep. */
    static bool TryConsumeExpectedHitEvent(
        TConstArrayView<const UMythicAnimNotify_SphereOverlap *> AuthorizedSamples,
        const UObject *ExpectedActivationToken,
        const FGameplayEventData &HitEvent, int32 &LastSample);

    /** Resolves exactly one weapon/tool domain from an item's current canonical type probe; ambiguous probes fail. */
    static EMythicAttackSourceDomain ResolveAttackSourceDomain(
        const UMythicItemInstance &Item);

    /** Resolves the attack domain from the exact live item instance that owns the granting fragment. */
    static EMythicAttackSourceDomain ResolveAttackSourceDomain(
        const UAttackFragment *AttackFragment);

    /** Returns the exact tool family carried by the item that granted this attack, or null for a weapon. */
    static const UMythicHarvestToolTypeDefinition *ResolveHarvestToolFamily(
        const UAttackFragment *AttackFragment);

    static FGameplayAbilitySpecHandle FindHarvestAttackSpec(
        const UAbilitySystemComponent &ASC, const FGuid &ToolItemGuid);

    /** Pure source/target-domain policy seam shared by runtime filtering and focused automation coverage. */
    static bool IsTargetAllowedForSourceDomain(
        EMythicAttackSourceDomain SourceDomain,
        bool bHasLivingAbilitySystem,
        bool bIsDestructible,
        bool bIsHarvestableResource = false);

    static bool IsHitAllowed(const FHitResult& Hit, EMythicAttackSourceDomain SourceDomain, const AActor* AvatarActor);

    /** Removes invalid, self, dead, or cross-domain hits without changing canonical hit geometry. */
    static void FilterTargetHitsForSourceDomain(
        TArray<FHitResult> &InOutHits,
        EMythicAttackSourceDomain SourceDomain,
        const AActor *AvatarActor);

    /**
     * Keep the first hit per living identity or destructible. Instanced components use their exact instance index.
     */
    static void NormalizeUniqueTargetHits(
        TArray<FHitResult> &InOutHits,
        const AActor *AvatarActor);

    /**
     * Intersects a Blueprint-filtered target list with the native query results, preserving only original hit data
     * and preventing a filter from expanding radius, cap, or target policy.
     */
    static void IntersectWithCanonicalTargetHits(
        const TArray<FHitResult> &CanonicalHits,
        const TArray<FHitResult> &RequestedHits,
        TArray<FHitResult> &OutHits,
        const AActor *AvatarActor);

    /**
     * Builds the Harvest.Struck payload for one harvest contact: Instigator the striker, Target the resource actor,
     * EventMagnitude the work units the node took, Harvest.Felled among InstigatorTags when the strike emptied it.
     * False for a rejected contact, which raises nothing.
     */
    static bool MakeHarvestStruckEvent(
        const FMythicHarvestResult &Result, AActor *Striker, AActor *ResourceActor,
        FGameplayEventData &OutEvent);

    /** Raises Harvest.Struck on the striker's ability system for one accepted contact; false when nothing was raised. */
    static bool RaiseHarvestStruck(
        UAbilitySystemComponent *StrikerAbilitySystem, AActor *Striker, AActor *ResourceActor,
        const FMythicHarvestResult &Result);

    /** Resolves the active ability token registered for an exact skeletal-mesh montage instance. */
    static UObject *ResolveMontageActivationToken(
        const USkeletalMeshComponent *MeshComponent, int32 MontageInstanceId);

    /** Reject stray notifies before querying or borrowing an ability system. */
    const FMythicSwingContacts& GetContacts() const { return Contacts; }
    bool ResolveContact(const UMythicAnimNotify_SphereOverlap &Sample, const UMythicAnimNotify_SphereOverlap *&Previous) const;

    /** Returns the exact source domain captured before this activation committed. */
    EMythicAttackSourceDomain GetActiveSourceDomain() const {
        return ActiveSourceDomain;
    }

    /** One per-hit context factor, composed before canonical Dmg.Pre; all damage and wear remain canonical. */
    virtual FMythicDamageContainerSpec MakeDamageContainerSpec(const FMythicDamageContainer& Container,int32 OverrideGameplayLevel=-1) override final;

    /** Native commit path: validates the active spec and broadcasts commit without dispatching Blueprint hooks. */
    virtual bool CommitAbility(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) override final;

    /** Weapon attacks have no secondary cooldown contract beyond their authored montage cycle. */
    virtual bool CommitAbilityCooldown(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        bool bForceCooldown,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) override final;

    /** Weapon attacks have no activation cost contract outside hit-driven durability wear. */
    virtual bool CommitAbilityCost(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) override final;

    virtual bool CommitCheck(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) override final;
    virtual void CommitExecute(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo) override final;
    virtual UGameplayEffect *GetCooldownGameplayEffect() const override final;
    virtual UGameplayEffect *GetCostGameplayEffect() const override final;
    virtual bool CheckCooldown(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) const override final;
    virtual bool CheckCost(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        FGameplayTagContainer *OptionalRelevantTags = nullptr) const override final;
    virtual void ApplyCooldown(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo) const override final;
    virtual void ApplyCost(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo) const override final;

    /** Item attacks are input-only and never opt into gameplay-event activation routing. */
    virtual bool ShouldAbilityRespondToEvent(
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayEventData *Payload) const override final;

    /** Preserves native GAS grant bookkeeping without dispatching Blueprint grant or avatar hooks. */
    virtual void OnGiveAbility(
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilitySpec &Spec) override final;

    /** Removes a weapon ability without dispatching Blueprint removal hooks. */
    virtual void OnRemoveAbility(
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilitySpec &Spec) override final;

    /** Weapon avatar changes require no Blueprint lifecycle behavior. */
    virtual void OnAvatarSet(
        const FGameplayAbilityActorInfo *ActorInfo,
        const FGameplayAbilitySpec &Spec) override final;

    virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle,
                                    const FGameplayAbilityActorInfo *ActorInfo,
                                    const FGameplayTagContainer *SourceTags,
                                    const FGameplayTagContainer *TargetTags,
                                    FGameplayTagContainer *OptionalRelevantTags) const override final;

    virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle,
                                 const FGameplayAbilityActorInfo *ActorInfo,
                                 const FGameplayAbilityActivationInfo ActivationInfo,
                                 const FGameplayEventData *TriggerEventData) override final;

    virtual void EndAbility(const FGameplayAbilitySpecHandle Handle,
                            const FGameplayAbilityActorInfo *ActorInfo,
                            const FGameplayAbilityActivationInfo ActivationInfo,
                            bool bReplicateEndAbility,
                            bool bWasCancelled) override final;

    virtual void PostLoad() override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
    virtual bool CanEditChange(const FProperty *InProperty) const override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent &PropertyChangedEvent) override;
#endif

protected:
    /**
     * Filters native query results for weapon-specific target rules. Returned actors are intersected with the
     * original results, so Blueprint can reject targets but cannot fabricate range, cap, geometry, or authority.
     */
    UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Mythic|Ability|Weapon Attack",
              meta = (BlueprintProtected = "true", DisplayName = "Filter Weapon Attack Targets",
                      ToolTip = "Filter the native weapon-hit results. Added or altered targets are discarded by native validation."))
    TArray<FHitResult> FilterWeaponAttackTargets(
        const TArray<FHitResult> &CanonicalHits) const;
    virtual TArray<FHitResult> FilterWeaponAttackTargets_Implementation(
        const TArray<FHitResult> &CanonicalHits) const;

private:
    static void ComputeClassValidationUncached(
        const UClass *AbilityClass,
        bool &OutHasForbiddenHook,
        FName &OutForbiddenHookName,
        bool &OutUsesDefaultTargetFilter);
    void ApplyCanonicalExecutionPolicy();
    const UAttackFragment *ResolveAttackFragment(
        const FGameplayAbilitySpecHandle Handle,
        const FGameplayAbilityActorInfo *ActorInfo) const;

    /** Returns the tool family's shared swing when it satisfies the attack-montage contract, else null. */
    UAnimMontage *ResolveHarvestFamilyMontage(
        const UAttackFragment *AttackFragment);

    void StartSwing();
    void ReceiveHarvestTarget(const FGameplayAbilityTargetDataHandle &Data, FGameplayTag);
    void StopWaitingForHarvestTarget();
    bool ValidateHarvestTarget(const UAttackFragment &AttackFragment);

    static void ResolveCanonicalEventHits(const FGameplayEventData &HitEvent,
                                          TArray<FHitResult> &OutHits);
    bool RegisterActiveMontageInstance(const UAnimMontage *AttackMontage);
    void UnregisterActiveMontageInstance();
    void FinishAttack(bool bWasCancelled);

    UFUNCTION()
    void HandleHitEvent(FGameplayEventData HitEvent);

    UFUNCTION()
    void HandleMontageCompleted();

    UFUNCTION()
    void HandleMontageInterrupted();

    UFUNCTION()
    void HandleMontageCancelled();

    UPROPERTY(Transient)
    TObjectPtr<UAbilityTask_WaitGameplayEvent> HitEventTask = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<UAbilityTask_PlayMontageAndWait> MontageTask = nullptr;

    TArray<const UMythicAnimNotify_SphereOverlap *> AuthorizedHitSamples;

    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> RegisteredMontageMesh = nullptr;

    /** Keeps the soft-loaded family swing resident for this spec's lifetime; a per-swing sync load would hitch. */
    UPROPERTY(Transient)
    TObjectPtr<UAnimMontage> CachedHarvestFamilyMontage = nullptr;

    TWeakObjectPtr<const UMythicHarvestToolTypeDefinition> CachedHarvestFamily;

    int32 RegisteredMontageInstanceId = INDEX_NONE;

    EMythicAttackSourceDomain ActiveSourceDomain =
        EMythicAttackSourceDomain::Invalid;
    FMythicHarvestAttackCycleToken ActiveHarvestCycleToken;
    FMythicHarvestNodeId ActiveHarvestNodeId;
    uint32 ActiveHarvestGeneration = 0;
    FDelegateHandle HarvestTargetDataListener;
    FTimerHandle HarvestTargetTimeout;
    /** Frozen from the exact immutable secondary before commit; each spec/instance owns its own action. */
    float ActiveDamageMultiplier=1.0f;
    float ActiveAttackRateMultiplier=1.0f;
    friend class UMythicAnimNotify_SphereOverlap;
    struct FSampleContacts {
        const UMythicAnimNotify_SphereOverlap *Sample;
        TArray<FMythicMassContact> &Hits;
    };
    FSampleContacts *PendingContacts = nullptr;
    FMythicSwingContacts Contacts;
    int32 LastHitSample = INDEX_NONE;
    bool bWearPaid = false;
    bool bEndingNativeLifecycle = false;
};
