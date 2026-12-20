
#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Life.generated.h"

class UMythicStatusEffectDefinition;
struct FMythicTerminalKill;
struct FMythicMassContact;
struct FMythicStrikeTarget;
struct FMythicStatusSpill;
namespace MythicMassCombat { struct FReceipt; }

UENUM(BlueprintType)
enum class EMythicLethalOutcome : uint8 {
    Survive,
    EnterDownState,
    Die
};

UCLASS(NotBlueprintable)
class UMythicGE_EncounterStrain final : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicGE_EncounterStrain();
    static void Apply(UAbilitySystemComponent &ASC, float Value);
};

UCLASS()
class MYTHIC_API UMythicAttributeSet_Life : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /** Maximum health replicated to clients and available to Blueprint UI bindings. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_MaxHealth)
    FGameplayAttributeData MaxHealth;

    /** Current health replicated to clients and available to Blueprint UI bindings. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_Health)
    FGameplayAttributeData Health;

    friend class UMythicAbilitySystemComponent;
    UPROPERTY(ReplicatedUsing=OnRep_VitalRate)
    FMythicVitalRate VitalRate;

    /** Non-replicated damage meta attribute converted into a negative Health delta after combat resolution. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData Damage;

    /** Non-replicated healing meta attribute converted into a positive Health delta after resolution. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData Healing;

    /** Authority-only shock of dealing or receiving a direct hit. The Clock projects recovery between writes. */
    UPROPERTY(Transient)
    FGameplayAttributeData EncounterStrain;
    double StrainWrittenAt = 0.;

    struct FHealthEffectWrite {
        float PreviousHealth = 0.f;
        TOptional<float> AppliedHealth;
    };
    TArray<FHealthEffectWrite, TInlineAllocator<2>> HealthEffectWrites;

    bool bOutOfHealth = false;

    bool bInDeathPreHook = false;
    bool bInHealthLossPreHook = false;

    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const override;

    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override;

public:
    UMythicAttributeSet_Life();

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Life, MaxHealth);
    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Life, Health)
    float GetHealth() const { return VitalRate.Read(*this, Health.GetCurrentValue(), GetMaxHealth()); }
    const FMythicVitalRate &GetVitalRate() const { return VitalRate; }
    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Life, Damage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Life, Healing);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Life, EncounterStrain);

    float ReadEncounterStrain(double Now) const;
    static void AddEncounterStrain(UAbilitySystemComponent &ASC, float Amount, double Now);

    UFUNCTION()
    virtual void OnRep_MaxHealth(const FGameplayAttributeData &OldMaxHealth);
    UFUNCTION()
    virtual void OnRep_Health(const FGameplayAttributeData &OldHealth);

    mutable FMythicAttributeEvent OnHealthChanged;
    mutable FMythicAttributeEvent OnMaxHealthChanged;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    virtual bool PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) override;
    virtual void PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) override;
    // Tags describing the hit itself, beyond the source's own. Read from the Mythic effect context, which is
    // where the damage execution records what the hit turned out to be.
    static void AppendHitTags(const FGameplayEffectContextHandle &Context, FGameplayTagContainer &OutTags);

    static void ReportMassPulse(AActor &Source, const FMythicStrikeTarget &Target,
        const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill &Pulse);
    static void ReportMassHit(UAbilitySystemComponent &Source, const FGameplayEffectSpec *Spec,
        const FMythicMassContact &Contact, const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill *Pulse = nullptr);

    void SendEventToInstigator(const FGameplayEffectModCallbackData &Data, AActor *Instigator, UAbilitySystemComponent *InstigatorASC,
                               UAbilitySystemComponent *OwnerASC,
                               FGameplayTag EventTag, float Magnitude, const FMythicTerminalKill *TerminalKill = nullptr);
    void SendEventToOwner(const FGameplayEffectModCallbackData &Data, UAbilitySystemComponent *OwnerASC, AActor *Instigator, FGameplayTag EventTag,
                          float Magnitude);
    virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) override;

private:
    static void DispatchHit(UAbilitySystemComponent &Source, FGameplayEventData &Event, const FMythicTerminalKill *Kill);

public:
    static bool ComputeOutOfHealthLatch(float NewHealth);

    /** Returns the finite, positive health amount actually removed after clamping. */
    static float ResolveAppliedHealthDamage(float OldHealth, float NewHealth);

    /** Returns the finite, positive shield amount actually absorbed without rounding it for transport. */
    static float ResolveAppliedShieldDamage(float RawShieldAbsorbed);

    /** True only when an authoritative resolution represents a finite, positive renderable magnitude. */
    static bool ShouldEmitResolvedCombatText(float ResolvedMagnitude, bool bAuthoritative);

    /** Routes an outgoing copy only when the source has a distinct owning viewer. */
    static bool ShouldRouteResolvedCombatTextToSource(bool bHasSourceViewer, bool bSourceIsTargetViewer);

    /** Routes an incoming copy whenever the damaged target has an owning viewer. */
    static bool ShouldRouteResolvedCombatTextToTarget(bool bHasTargetViewer);

    /**
     * Resolves the exact canonical status Data Asset carried by a periodic effect context. Returns null for direct
     * damage, arbitrary periodic effects, and contexts that do not carry a typed status definition.
     */
    static const UMythicStatusEffectDefinition *ResolvePeriodicStatusDefinition(
        float Period, const FGameplayEffectContextHandle &Context);

    static EMythicLethalOutcome ResolveLethalOutcome(bool bWouldBeLethal, bool bCoopDownStateEnabled, bool bAlreadyDowned, bool bRevivablePawn);

    /** Returns true once Health has reached zero and the server-authoritative death latch is set. */
    UFUNCTION(BlueprintPure, Category = "Attributes")
    bool IsDead() const { return bOutOfHealth; }

    void ResetForRespawn();

    /** Whether an evaluated modifier can only lower a pool sitting at Current. Override and multiply ops hide harm behind a positive magnitude. */
    static bool ModifierLowersPool(const FGameplayModifierEvaluatedData &Mod, float Current);

    /**
     * Re-derives the out-of-health latch from current health. Anything that restores health with
     * SetNumericAttributeBase must call this: that path skips PostGameplayEffectExecute, so the latch set on
     * death stays set and every later hit is zeroed.
     */
    void RefreshOutOfHealthLatch();

    /**
     * SERVER: honours GAS.Pipeline.Death.Handled after a PreDeath send. When a listener claimed the death this
     * leaves Health at >= 1, re-derives the latch and clears the tag, returning true. The tag is consumed here so
     * a claim can never carry over and silently skip the next death.
     */
    bool ConsumeDeathHandled();
};
