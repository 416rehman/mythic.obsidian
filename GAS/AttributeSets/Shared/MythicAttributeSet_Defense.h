
#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"

#include "MythicAttributeSet_Defense.generated.h"
UCLASS()
class MYTHIC_API UMythicAttributeSet_Defense : public UMythicAttributeSet {
    GENERATED_BODY()
    friend class UMythicStatusRegistry;
    friend struct FMythicCondition;
public:
    virtual void PostAttributeChange(const FGameplayAttribute& Attribute,float OldValue,float NewValue) override;
    bool TryAdmitHardCrowdControl(FGameplayTag Status,AActor* Instigator,AActor* Causer);

protected:
    // Reduces incoming damage from same level or lower enemies - Increased by leveling up (i.e level 1 = 1, level 2 = 2, etc.)
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_Armor)
    FGameplayAttributeData Armor;

    /**
     * Primary stat. Rises with character level and derives MaxHealth and Armor, each through its own authored
     * mapping in the primary stat config - the two scale independently off the same stat by design.
     *
     * It lives in the Defense set because both things it derives are survivability, and Defense is already on
     * every combatant. Which set an attribute sits in is plumbing; what makes it read as PRIMARY in the UI is
     * its stat rule category, not its home.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_Strength)
    FGameplayAttributeData Strength;
    // Chance to dodge incoming attack - cancels the attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_DodgeChance)
    FGameplayAttributeData DodgeChance;
    // Reduces chance to be burnt - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_BurnResistance)
    FGameplayAttributeData BurnResistance;
    // Reduces chance to bleed - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_BleedResistance)
    FGameplayAttributeData BleedResistance;
    // Reduces chance to be poisoned - Health reduced over time
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_PoisonResistance)
    FGameplayAttributeData PoisonResistance;
    // Reduces chance to be slowed - Movement speed reduced
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_SlowResistance)
    FGameplayAttributeData SlowResistance;
    // Reduces chance to be frozen - Cannot move or attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_FreezeResistance)
    FGameplayAttributeData FreezeResistance;
    // Reduces chance to be stunned - Cannot move or attack
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_StunResistance)
    FGameplayAttributeData StunResistance;
    // Reduces chance to be weakened - Deals less damage
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_WeakenResistance)
    FGameplayAttributeData WeakenResistance;
    // Reduces chance to be terrified - Takes more damage
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_TerrifyResistance)
    FGameplayAttributeData TerrifyResistance;

    /** Base stance in points before equipment and condition adjust a blow. */
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_Poise)
    FGameplayAttributeData Poise;

    // Tracks current buildup towards Burn
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_BurnBuildup)
    FGameplayAttributeData BurnBuildup;

    // Tracks current buildup towards Bleed
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_BleedBuildup)
    FGameplayAttributeData BleedBuildup;

    // Tracks current buildup towards Poison
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_PoisonBuildup)
    FGameplayAttributeData PoisonBuildup;

    // Tracks current buildup towards Slow
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_SlowBuildup)
    FGameplayAttributeData SlowBuildup;

    // Tracks current buildup towards Freeze
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_FreezeBuildup)
    FGameplayAttributeData FreezeBuildup;

    // Tracks current buildup towards Stun
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_StunBuildup)
    FGameplayAttributeData StunBuildup;

    // Tracks current buildup towards Weaken
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_WeakenBuildup)
    FGameplayAttributeData WeakenBuildup;

    // Tracks current buildup towards Terrify
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_TerrifyBuildup)
    FGameplayAttributeData TerrifyBuildup;

    /** Force points carried between blows until the stance breaks or recovers. */
    UPROPERTY(BlueprintReadOnly, Category = "Buildup", ReplicatedUsing = OnRep_StaggerBuildup)
    FGameplayAttributeData StaggerBuildup;

    // Reduces incoming damage from enemies under status effects
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_DecreasedDamageFromEnemiesUnderStatusEffects)
    FGameplayAttributeData DecreasedDamageFromEnemiesUnderStatusEffects;

    // Health Regen Rate is the rate at which life.health regenerates per second.
    // Life is its own AttributeSet due to its common use.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_HealthRegenRate)
    FGameplayAttributeData HealthRegenRate;

    // Max Shield is the maximum amount of shield a player can have. Shield is a secondary health bar that absorbs damage before health is affected.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_MaxShield)
    FGameplayAttributeData MaxShield;

    // Shield is a secondary health bar that absorbs damage before health is affected.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_Shield)
    FGameplayAttributeData Shield;

    friend class UMythicAbilitySystemComponent;
    UPROPERTY(ReplicatedUsing=OnRep_VitalRate)
    FMythicVitalRate VitalRate;

    // Shield Regen Rate is the rate at which shield regenerates per second.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_ShieldRegenRate)
    FGameplayAttributeData ShieldRegenRate;

    // LifePerHit is the amount of life that is restored when dealing damage.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_LifePerHit)
    FGameplayAttributeData LifePerHit;

    // LifePerKill is the amount of life that is restored when killing an enemy.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_LifePerKill)
    FGameplayAttributeData LifePerKill;

    // incoming damage multiplier
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_IncomingDamageMultiplier)
    FGameplayAttributeData IncomingDamageMultiplier;

    // Multiplies a landing's fall damage before it is applied: 1 is plain, 0 is immune.
    UPROPERTY(BlueprintReadOnly, Category = "Attributes", ReplicatedUsing = OnRep_FallDamageTaken)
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
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, BurnBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, BleedBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, PoisonBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, SlowBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, FreezeBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, StunBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, WeakenBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, TerrifyBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, StaggerBuildup);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, DecreasedDamageFromEnemiesUnderStatusEffects);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, HealthRegenRate);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, MaxShield);
    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Defense, Shield)
    float GetShield() const { return VitalRate.Read(*this, Shield.GetCurrentValue(), GetMaxShield()); }
    const FMythicVitalRate &GetVitalRate() const { return VitalRate; }
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, ShieldRegenRate);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, LifePerHit);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, LifePerKill);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, IncomingDamageMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Defense, FallDamageTaken);

    static TConstArrayView<FGameplayAttribute> GetBuildupAttributes();
    static float ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds);

    /** Current buildup in points, projected from the last GAS write on the authoritative clock. */
    UFUNCTION(BlueprintPure, Category = "Buildup")
    float ReadBuildup(const FGameplayAttribute &Attribute) const;
    float ReadBuildupAt(int32 Index, double Now) const;

    /**
     * Buildup needed before a status lands, from the authored base less whatever the ATTACKER has specialised
     * into removing. The defender's resistance is deliberately absent: it already gates every proc through
     * 1 - Resist, so bending the threshold with it as well would pay one stat twice.
     */
    static float ComputeBuildupThreshold(float ThresholdReduction);

    static bool BuildupCrossesThreshold(float NewBuildup, float ThresholdReduction);

    void ClearBuildupDeadlines();
    void ResetCcAndBuildupState();

    UFUNCTION()
    virtual void OnRep_Armor(const FGameplayAttributeData &OldArmor);
    UFUNCTION()
    virtual void OnRep_Strength(const FGameplayAttributeData &OldStrength);
    UFUNCTION()
    virtual void OnRep_DodgeChance(const FGameplayAttributeData &OldDodgeChance);
    UFUNCTION()
    virtual void OnRep_BurnResistance(const FGameplayAttributeData &OldBurnResistance);
    UFUNCTION()
    virtual void OnRep_BleedResistance(const FGameplayAttributeData &OldBleedResistance);
    UFUNCTION()
    virtual void OnRep_PoisonResistance(const FGameplayAttributeData &OldPoisonResistance);
    UFUNCTION()
    virtual void OnRep_SlowResistance(const FGameplayAttributeData &OldSlowResistance);
    UFUNCTION()
    virtual void OnRep_FreezeResistance(const FGameplayAttributeData &OldFreezeResistance);
    UFUNCTION()
    virtual void OnRep_StunResistance(const FGameplayAttributeData &OldStunResistance);
    UFUNCTION()
    virtual void OnRep_WeakenResistance(const FGameplayAttributeData &OldWeakenResistance);
    UFUNCTION()
    virtual void OnRep_TerrifyResistance(const FGameplayAttributeData &OldTerrifyResistance);
    UFUNCTION()
    virtual void OnRep_Poise(const FGameplayAttributeData &OldPoise);
    UFUNCTION()
    virtual void OnRep_BurnBuildup(const FGameplayAttributeData &OldBurnBuildup);
    UFUNCTION()
    virtual void OnRep_BleedBuildup(const FGameplayAttributeData &OldBleedBuildup);
    UFUNCTION()
    virtual void OnRep_PoisonBuildup(const FGameplayAttributeData &OldPoisonBuildup);
    UFUNCTION()
    virtual void OnRep_SlowBuildup(const FGameplayAttributeData &OldSlowBuildup);
    UFUNCTION()
    virtual void OnRep_FreezeBuildup(const FGameplayAttributeData &OldFreezeBuildup);
    UFUNCTION()
    virtual void OnRep_StunBuildup(const FGameplayAttributeData &OldStunBuildup);
    UFUNCTION()
    virtual void OnRep_WeakenBuildup(const FGameplayAttributeData &OldWeakenBuildup);
    UFUNCTION()
    virtual void OnRep_TerrifyBuildup(const FGameplayAttributeData &OldTerrifyBuildup);
    UFUNCTION()
    virtual void OnRep_StaggerBuildup(const FGameplayAttributeData &OldStaggerBuildup);
    UFUNCTION()
    virtual void OnRep_DecreasedDamageFromEnemiesUnderStatusEffects(const FGameplayAttributeData &OldDecreasedDamageFromEnemiesUnderStatusEffects);
    UFUNCTION()
    virtual void OnRep_HealthRegenRate(const FGameplayAttributeData &OldHealthRegenRate);
    UFUNCTION()
    virtual void OnRep_MaxShield(const FGameplayAttributeData &OldMaxShield);
    UFUNCTION()
    virtual void OnRep_Shield(const FGameplayAttributeData &OldShield);
    UFUNCTION()
    virtual void OnRep_ShieldRegenRate(const FGameplayAttributeData &OldShieldRegenRate);
    UFUNCTION()
    virtual void OnRep_LifePerHit(const FGameplayAttributeData &OldLifePerHit);
    UFUNCTION()
    virtual void OnRep_LifePerKill(const FGameplayAttributeData &OldLifePerKill);
    UFUNCTION()
    virtual void OnRep_IncomingDamageMultiplier(const FGameplayAttributeData &OldIncomingDamageMultiplier);
    UFUNCTION()
    virtual void OnRep_FallDamageTaken(const FGameplayAttributeData &OldFallDamageTaken);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    virtual void PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) override;

    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const override;

    virtual bool PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) override;
    virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) override;

protected:
    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const override;

    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override { return GetBuildupAttributes(); }

private:
    friend class UMythicBuildupExpiry;
    void TrackBuildup(int32 Index, float Current);
    bool bBreakingPoise = false;
    void ArmBuildupDeadline(double Due);
    void CommitExpiredBuildups();

    UPROPERTY(Replicated)
    double BuildupEndsAt[static_cast<int32>(FMythicCondition::EBuildup::Count)] = {};
    double BuildupDeadline = 0.;
    uint64 BuildupHandle = 0;

    float ShieldBeforeChange = 0.0f;

    void ClearControl(UAbilitySystemComponent &ASC);
    void CaptureControl(FMythicRecovery &Recovery, double Now) const;
    bool RestoreControl(const FMythicRecovery &Recovery, double Now);
    bool GrantControlImmunity(UAbilitySystemComponent &ASC, float Seconds, FGameplayEffectContextHandle Context);

    TMap<FGameplayTag, FMythicCcTrackState> CcHardTrackStates;
    FActiveGameplayEffectHandle ControlImmunity;
};
