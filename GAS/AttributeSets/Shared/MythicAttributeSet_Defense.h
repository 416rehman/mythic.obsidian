
#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MassAbilityResourceSample.h"
#include "MassAbilities/Timeline.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"

#include "MythicAttributeSet_Defense.generated.h"

class UMythicLifeComponent;

UCLASS()
class MYTHIC_API UMythicAttributeSet_Defense : public UMythicAttributeSet {
    GENERATED_BODY()
    friend class UMythicStatusRegistry;
    friend class UMythicDamageApplication;
    friend struct FMythicCondition;
public:
    virtual void PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) override;
    virtual void PostAttributeChange(const FGameplayAttribute& Attribute,float OldValue,float NewValue) override;
    bool TryAdmitHardCrowdControl(FGameplayTag Status);

protected:
    // Reduces incoming damage from same level or lower enemies - Increased by leveling up (i.e level 1 = 1, level 2 = 2, etc.)
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData Armor;

    /**
     * Primary stat. Rises with character level and derives MaxHealth and Armor, each through its own authored
     * mapping in the primary stat config - the two scale independently off the same stat by design.
     *
     * It lives in the Defense set because both things it derives are survivability, and Defense is already on
     * every combatant. Which set an attribute sits in is plumbing; what makes it read as PRIMARY in the UI is
     * its stat rule category, not its home.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData Strength;
    // Chance to dodge incoming attack - cancels the attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData DodgeChance;
    // Reduces chance to be burnt - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData BurnResistance;
    // Reduces chance to bleed - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData BleedResistance;
    // Reduces chance to be poisoned - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData PoisonResistance;
    // Reduces chance to be slowed - Movement speed reduced
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData SlowResistance;
    // Reduces chance to be frozen - Cannot move or attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData FreezeResistance;
    // Reduces chance to be stunned - Cannot move or attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData StunResistance;
    // Reduces chance to be weakened - Deals less damage
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData WeakenResistance;
    // Reduces chance to be terrified - Takes more damage
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData TerrifyResistance;

    /** Base stance in points before equipment and condition adjust a blow. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData Poise;

    /** Armor multiplier for bleed points added by a new hit. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData BleedBuildup;

    /** Armor multiplier for poison points added by a new hit. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData PoisonBuildup;

    // Reduces incoming damage from enemies under status effects
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData DecreasedDamageFromEnemiesUnderStatusEffects;

    /** Health restored each second, in points: 2 restores 120 a minute. 0 restores none. Recovery on the character page counts it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData HealthRegenRate;

    // Max Shield is the maximum amount of shield a player can have. Shield is a secondary health bar that absorbs damage before health is affected.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData MaxShield;

    /** Instant adjustments use shield points. Temporary protection keeps its own source and expiry. */
    UPROPERTY(Transient)
    FGameplayAttributeData ShieldChange;

    friend class UMythicAbilitySystemComponent;
    friend class UMythicLifeComponent;
    TWeakObjectPtr<UMythicLifeComponent> BoundLife;
    static bool ProjectShieldCapacity(UAbilitySystemComponent &System, float Extra, float &Out);
    bool SetShield(float Value, const FGameplayEffectContextHandle &Context = {});
    bool ApplyShieldChange(float Before, float After, const FGameplayEffectContextHandle &Context);
#if WITH_DEV_AUTOMATION_TESTS
    float UnboundTestShield = 0.f;
    FMythicStatusMeters UnboundTestMeters;
#endif

    // Shield Regen Rate is the rate at which shield regenerates per second.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData ShieldRegenRate;

    // LifePerHit is the amount of life that is restored when dealing damage.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData LifePerHit;

    // LifePerKill is the amount of life that is restored when killing an enemy.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData LifePerKill;

    // incoming damage multiplier
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData IncomingDamageMultiplier;

    // Multiplies a landing's fall damage before it is applied: 1 is plain, 0 is immune.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes")
    FGameplayAttributeData FallDamageTaken;

public:
    UMythicAttributeSet_Defense();

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, Armor);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, Strength);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, DodgeChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, BurnResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, BleedResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, PoisonResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, SlowResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, FreezeResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, StunResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, WeakenResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, TerrifyResistance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, Poise);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, BleedBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, PoisonBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, DecreasedDamageFromEnemiesUnderStatusEffects);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, HealthRegenRate);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, MaxShield);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, ShieldChange);
    FMassAbilityResourceSample GetShieldSample() const;
    float GetShield() const;
#if WITH_DEV_AUTOMATION_TESTS
    static void SeedShield(UAbilitySystemComponent &System, float Value, const FGameplayEffectContextHandle &Context = {});
#endif
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, ShieldRegenRate);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, LifePerHit);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, LifePerKill);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, IncomingDamageMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, FallDamageTaken);

    static float ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds);

    /** Project the points remaining at the current game time. */
    UFUNCTION(BlueprintPure, Category = "Buildup")
    float ReadBuildup(EMythicStatusMeter Meter) const;
    void ReceiveBuildup(EMythicStatusMeter Meter, float Amount, const FGameplayEffectContextHandle &Handle);
    static void ReceiveBuildups(UAbilitySystemComponent &Target, TConstArrayView<FMythicBuildup> Gains,
                                const FGameplayEffectContextHandle &Handle);
    mutable FSimpleMulticastDelegate OnBuildupChanged;

    /**
     * Buildup needed before a status lands, from the authored base less whatever the ATTACKER has specialised
     * into removing. The defender's resistance is deliberately absent: it already gates every proc through
     * 1 - Resist, so bending the threshold with it as well would pay one stat twice.
     */
    static float ComputeBuildupThreshold(float ThresholdReduction);

    const FMythicStatusMeters *GetMeters() const;
    void ClearBuildups();
    void ResetCcAndBuildupState();

    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const override;

    virtual bool PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) override;
    virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) override;

protected:
    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override;

private:
    bool bBreakingPoise = false;
    void PublishMeters(const FMythicStatusMeters &Meters);

    void CaptureControl(FMythicRecovery &Recovery, double Now) const;
    bool RestoreControl(const FMythicRecovery &Recovery, double Now);
    void GrantControlImmunity(double Seconds);

    TMap<FGameplayTag, FMythicCcTrackState> CcHardTrackStates;
    UE::MassAbilities::FEffectHandle ControlImmunity;
};
