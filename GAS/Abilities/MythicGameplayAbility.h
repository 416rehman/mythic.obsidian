
#pragma once

#include "CoreMinimal.h"
#include "MythicAbilityCost.h"
#include "MythicDamageContainer.h"
#include "Abilities/GameplayAbility.h"
#include "Engine/TimerHandle.h"
#include "GAS/MythicAbilitySourceInterface.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "MythicGameplayAbility.generated.h"

class UMythicAbilitySystemComponent;
class UMythicAbilityTagRelationshipMapping;
class AMythicPlayerController;
class UAttackFragment;
class FMythicHarmScope;
struct FGameplayEffectAttributeCaptureSpecContainer;
struct FMythicMassContact;
struct FMythicStrikeTarget;
struct FMythicEntityId;
struct FMassEntityManager;
namespace MythicMassCombat { class FCombat; }
namespace MythicCombat { struct FHitRollKey; }
struct FMythicGameplayEffectContext;

UENUM(BlueprintType)
enum class EMythicAbilityActivationPolicy : uint8 {
    OnInputTriggered,

    WhileInputActive,

    OnSpawn
};

UENUM(BlueprintType)
enum class EMythicAbilityActivationGroup : uint8 {
    Independent,

    Exclusive_Replaceable,

    Exclusive_Blocking,

    MAX UMETA(Hidden)
};

UCLASS()
class MYTHIC_API UMythicGameplayAbility : public UGameplayAbility {
    GENERATED_BODY()

    friend class FMythicHarmScope;
    mutable float StaminaPaid = 0.f;
    mutable FMythicHarmScope *ActiveHarmScope = nullptr;
    mutable TOptional<bool> bHasGrantHooks;
    mutable uint64 HarmSequence = 0;
    mutable FGameplayTagContainer CachedContextTags;
    mutable FGameplayAbilitySpecHandle CachedContextSpecHandle;
    mutable FObjectKey CachedContextSourceObject;
    mutable bool bCachedContextTagsValid = false;

    void SendEvent(AActor *PrimaryTarget, const FGameplayAbilityTargetDataHandle &TargetData, FGameplayEffectContextHandle EffectContextHandle,
                   FGameplayTag EventTag, const FGameplayTagContainer *PrebuiltContextTags = nullptr,
                   const FMythicStrikeTarget *MassTarget = nullptr);
    const FGameplayTagContainer &GetCachedAbilityContextTags(FGameplayTagContainer &FallbackScratch) const;

public:
    /** A caller may supply an amount on the ability grant. Use Fallback when the tag is absent. */
    UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Mythic|Ability")
    float ResolveRolledValue(const FGameplayTag &Parameter, float Fallback) const;

    UMythicGameplayAbility(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());
    bool CanRemainGrantedWhilePooled() const;
    void TryActivateAbilityOnSpawn(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) const;

    virtual void OnAvatarSet(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) override;


    /** Builds an unapplied damage spec with this active ability's exact source-object and effect-causer provenance. */
    UFUNCTION(BlueprintCallable, Category = "MythicAbility",
              meta = (ToolTip = "Build an unapplied damage spec using this active ability's exact source object, ability source, effect causer, and level."))
    FMythicDamageContainerSpec MakeDamageContainerSpec(const FMythicDamageContainer &Container, int32 OverrideGameplayLevel = -1);

    /** Applies a previously built damage spec to its canonical living and destructible target sets. */
    UFUNCTION(BlueprintCallable, Category = "MythicAbility",
              meta = (ToolTip = "Apply a previously built damage spec to its canonical living and destructible target sets."))
    virtual TArray<FActiveGameplayEffectHandle> ApplyDamageContainerSpec(const FMythicDamageContainerSpec &ContainerSpec);

    /** Builds and applies a damage spec to the supplied hit results and actor targets. */
    UFUNCTION(BlueprintCallable, Category = "MythicAbility",
              meta = (AutoCreateRefTerm = "HitResults,TargetActors",
                      ToolTip = "Build and apply a damage spec to the supplied hit results and actor targets using this active ability's provenance."))
    virtual TArray<FActiveGameplayEffectHandle> ApplyDamageContainer(const FMythicDamageContainer &Container, const TArray<FHitResult> &HitResults,
                                                                     const TArray<AActor *> &TargetActors, int32 OverrideGameplayLevel = -1);
    /** Adds hit results and actor targets to an existing damage spec without applying it. */
    UFUNCTION(BlueprintCallable, Category = "MythicAbility",
              meta = (AutoCreateRefTerm = "HitResults,TargetActors",
                      ToolTip = "Add hit results and actor targets to an existing damage spec without applying it."))
    virtual void AddTargetsToDamageContainerSpec(UPARAM(ref) FMythicDamageContainerSpec &ContainerSpec, const TArray<FHitResult> &HitResults,
                                                 const TArray<AActor *> &TargetActors);

protected:
    enum class EDamageDispatch : uint8 { Stored, Immediate, MassOnly };
    virtual FMythicDamageContainerSpec PrepareDamage(const FMythicDamageContainer &Container, int32 Level, EDamageDispatch Dispatch);
    static int32 DispatchCombatEvent(UAbilitySystemComponent &Source, FGameplayEventData &Event, const FMythicStrikeTarget *Target);
    bool ResolveHitEquipment(FMythicGameplayEffectContext &Context, UAbilitySystemComponent *Source) const;
    static MythicCombat::FHitRollKey ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Reserved,
        UAbilitySystemComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
        const FGameplayEffectAttributeCaptureSpecContainer *Captures = nullptr);
    static void ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
        const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const MythicCombat::FHitRollKey &Key,
        UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration,
        TOptional<float> Gain = {});
    TArray<FActiveGameplayEffectHandle> ApplyConfirmedDamage(const FMythicDamageContainerSpec &ContainerSpec,
        TConstArrayView<FMythicMassContact> MassContacts);

    /**
     * Native combat dispatch seam used when a higher-level transaction owns source-item wear for the attack cycle.
     * Blueprint never receives the bypass flag; ordinary damage calls retain their canonical one-wear behavior.
     */
    TArray<FActiveGameplayEffectHandle> ApplyDamageContainerNative(
        const FMythicDamageContainer &Container,
        const TArray<FHitResult> &HitResults,
        const TArray<AActor *> &TargetActors,
        int32 OverrideGameplayLevel,
        bool bApplySourceWear,
        TConstArrayView<FMythicMassContact> MassContacts = {});

    /** Applies authoritative wear to the exact live item fragment that granted this ability. */
    bool TryApplySourceDurabilityWear(int32 Amount);

    /** Lets a subclass skip the application effect for one target; the pre-damage event has already been sent. */
    virtual bool CanApplyDamageContainerTarget(const FGameplayAbilityTargetData &) const { return true; }

public:


    EMythicAbilityActivationPolicy GetActivationPolicy() const { return ActivationPolicy; }
    bool ShouldCancelOnInputInterrupted() const { return bCancelOnInputInterrupted; }
    EMythicAbilityActivationGroup GetActivationGroup() const { return ActivationGroup; }

    /** Returns whether this active ability may transition to the requested local activation group. */
    UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mythic|Ability",
              meta = (ExpandBoolAsExecs = "ReturnValue",
                      ToolTip = "Return whether this active ability may transition to the requested local activation group."))
    bool CanChangeActivationGroup(EMythicAbilityActivationGroup NewGroup) const;

    /** Transitions this active ability to a different local activation group when the group contract allows it. */
    UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mythic|Ability",
              meta = (ExpandBoolAsExecs = "ReturnValue",
                      ToolTip = "Transition this active ability to another local activation group when the group contract allows it."))
    bool ChangeActivationGroup(EMythicAbilityActivationGroup NewGroup);

    virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                    const FGameplayTagContainer *SourceTags, const FGameplayTagContainer *TargetTags,
                                    FGameplayTagContainer *OptionalRelevantTags) const override;
    virtual void SetCanBeCanceled(bool bCanBeCanceled) override;
    virtual void PreActivate(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                             const FGameplayAbilityActivationInfo ActivationInfo,
                             FOnGameplayAbilityEnded::FDelegate *OnGameplayAbilityEndedDelegate,
                             const FGameplayEventData *TriggerEventData = nullptr) override;
    virtual void OnGiveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) override;
    virtual void OnRemoveAbility(const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilitySpec &Spec) override;
    virtual bool CheckCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                           OUT FGameplayTagContainer *OptionalRelevantTags = nullptr) const override;
    double SecondsUntilCostChanges(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo) const;
    virtual void ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                           const FGameplayAbilityActivationInfo ActivationInfo) const override;
    virtual void ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                               const FGameplayAbilityActivationInfo ActivationInfo) const override;
    virtual FGameplayEffectContextHandle MakeEffectContext(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo) const override;
    virtual void GetAbilitySource(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo, float &OutSourceLevel,
                                  const IMythicAbilitySourceInterface *&OutAbilitySource, AActor *&OutEffectCauser) const;
    virtual void ApplyAbilityTagsToGameplayEffectSpec(FGameplayEffectSpec &Spec, FGameplayAbilitySpec *AbilitySpec) const override;


protected:
    bool TryPayCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                     FGameplayAbilityActivationInfo ActivationInfo) const;
    float GetStaminaPaid() const { return StaminaPaid; }
    FGameplayTagContainer BuildAbilityContextTags() const;
    void InvalidateCachedContextTags() const { bCachedContextTagsValid = false; }

public:
    void ResolveActivationTags(const UMythicAbilityTagRelationshipMapping *Mapping,
                               FGameplayTagContainer &Required, FGameplayTagContainer &Blocked) const;
    virtual bool DoesAbilitySatisfyTagRequirements(const UAbilitySystemComponent &AbilitySystemComponent, const FGameplayTagContainer *SourceTags = nullptr,
                                                   const FGameplayTagContainer *TargetTags = nullptr,
                                                   OUT FGameplayTagContainer *OptionalRelevantTags = nullptr) const override;

    /** Called when this ability is granted to the ability system component. */
    UFUNCTION(BlueprintImplementableEvent, Category = Ability, DisplayName = "OnAbilityAdded")
    void K2_OnAbilityAdded();

    /** Called when this ability is removed from the ability system component. */
    UFUNCTION(BlueprintImplementableEvent, Category = Ability, DisplayName = "OnAbilityRemoved")
    void K2_OnAbilityRemoved();

    /** Called when the ability system is initialized with a pawn avatar. */
    UFUNCTION(BlueprintImplementableEvent, Category = Ability, DisplayName = "OnPawnAvatarSet")
    void K2_OnAvatarSet();

    /** Returns the Mythic ASC from the current ability actor info, or null when this ability has no valid owner. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Ability")
    UMythicAbilitySystemComponent *GetMythicAbilitySystemComponentFromActorInfo() const;

    /** Change the owner's stamina in points. A positive amount restores it. A penalty can use the remaining balance. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Mythic|Ability")
    bool AdjustOwnerStamina(float Delta);

    /** Returns the live AttackSpeed montage play rate after applying the GameState's combat-safe clamps. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Ability")
    float GetClampedAttackSpeedPlayRate() const;

    /**
     * Selects one standalone attack-variant section from the fragment's live montage. Local prediction and server
     * execution derive the same transient section index from the shared activation prediction key; no section name
     * or numeric-string identifier is stored in item data.
     */
    UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mythic|Ability|Attack")
    FName SelectAttackMontageSection(const UAttackFragment *AttackFragment) const;

    /** Returns the Mythic player controller from the current ability actor info, or null for a non-player owner. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Ability")
    AMythicPlayerController *GetMythicPlayerControllerFromActorInfo() const;

    /** Returns the controller from the current ability actor info, or null when the ability has no controller. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Ability")
    AController *GetControllerFromActorInfo() const;

    // Defines how this ability is meant to activate.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability Activation")
    EMythicAbilityActivationPolicy ActivationPolicy;

    /** Holds/previews stop on focus loss or menu capture. Independent deployed work can persist. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability Activation")
    bool bCancelOnInputInterrupted = false;

    // Defines the relationship between this ability activating and other abilities activating.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability Activation")
    EMythicAbilityActivationGroup ActivationGroup;

    /** Combine all prices for each resource. Every resource must cover its total before the ability can start. */
    UPROPERTY(EditDefaultsOnly, Instanced, Category = Costs)
    TArray<TObjectPtr<UMythicAbilityCost>> AdditionalCosts;

    // Map of failure tags to anim montages that should be played with them
    UPROPERTY(EditDefaultsOnly, Category = "Advanced")
    TMap<FGameplayTag, TObjectPtr<UAnimMontage>> FailureTagToAnimMontage;

    // Number of stored uses before the ability is gated. <=1 => legacy single-use behavior (charge system disabled).
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability|Charges", meta = (ClampMin = "1"))
    int32 MaxCharges = 1;

    // Seconds to regenerate one charge. <=0 with MaxCharges>1 => charges never regenerate on their own.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability|Charges", meta = (ClampMin = "0.0"))
    float RechargeSeconds = 0.0f;

    // Optional shared-block tag. When this ability exhausts its charges it adds this loose tag to the owner ASC (and
    // removes it once a charge is available again); other abilities can list it in their ActivationBlockedTags to share
    // a group cooldown via the existing tag machinery — no owner-side wiring required.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Ability|Charges")
    FGameplayTag CooldownCategoryTag;

    bool AreChargesEnabled() const { return MaxCharges > 1; }

    // Current stored charges (server-authoritative runtime state).
    UFUNCTION(BlueprintPure, Category = "Mythic|Ability|Charges")
    int32 GetCurrentCharges() const { return CurrentCharges; }

private:
    UPROPERTY(Transient)
    int32 CurrentCharges = 1;

    FTimerHandle ChargeRechargeTimer;

    bool QuoteCosts(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo &Info, FMythicAbilityPayment &Price,
                    bool bIncludeHitCosts, FGameplayTagContainer *Failure = nullptr) const;
    void InitializeCharges();
    void ConsumeChargeOnActivation();
    void EnsureRechargeTimer();
    void HandleChargeRecharge();
    void SetCategoryBlock(bool bBlocked);
};
