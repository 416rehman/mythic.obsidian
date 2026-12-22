
#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectExecutionCalculation.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "MythicDamageApplication.generated.h"

struct FMythicDamageOriginRules;
struct FMythicGameplayEffectContext;
namespace MythicMassCombat { struct FAttack; struct FReceipt; }
struct FGameplayAttribute;

/** Total includes shield absorption. Only health actually lost contributes to wound threat. */
struct FMythicDamagePayment {
    float Total = 0.f;
    float Shield = 0.f;
    float Health() const { return Total - Shield; }
};

/** A synchronous view of a hit. Mass and engine effects supply the same facts to health and death. */
struct FMythicDamageInput {
    FGameplayEffectContextHandle Context;
    const FGameplayTagContainer &SourceTags;
    const FGameplayTagContainer &TargetTags;
    const UGameplayEffect *Definition;
    float Period = 0.f;

    static FMythicDamageInput From(const FGameplayEffectSpec &Spec) {
        return {Spec.GetContext(), *Spec.CapturedSourceTags.GetAggregatedTags(), *Spec.CapturedTargetTags.GetAggregatedTags(),
            Spec.Def.Get(), Spec.GetPeriod()};
    }
};

struct FMythicStrikeStats {
    const FGameplayTagContainer &Tags;
    TFunctionRef<float(const FGameplayAttribute &)> Read;
};

struct FMythicWeaponStrike {
    const MythicMassCombat::FAttack &Source;
    const FMythicStrikeStats &Target;
    const MythicCombat::FHitRollKey &Rolls;
    const FHitResult &Trace;
    const FMythicEntityId &TargetId;
    const FTransform &Recipient;
    float Shield;
    float Control;
};

struct FMythicStrikeResult {
    FMythicDamagePayment Payment;
    float Attempted = 0.f;
    float Force = 0.f;
    bool bCritical = false;
    bool bDodged = false;
    FGameplayTagContainer Intents;
    TArray<FMythicBuildup, TInlineAllocator<FMythicStatusMeters::Count>> Buildups;
};

struct MYTHIC_API FMythicTargetDamageRules {
    const FMythicDamageOriginRules &Origin;

    bool Blocks(bool bInvincible) const;
    float Scale(float Base, float Incoming, float Control) const;
    FMythicDamagePayment Settle(float Amount, float ArmorMitigation, float Chip, float Shield) const;
    bool SpendHealth(float Cost, float &Health) const;
    FMythicDamagePayment ProjectPulse(TConstArrayView<FMythicStatusSpill> Statuses, const FMythicStatusSpill &Group,
        const class UMythicCombatSettings &Settings, float Shield, double Start, double &Limit) const;
};

/** Stop before a live pulse or a lethal one so the authority can settle the hit and award credit. */
struct MYTHIC_API FMythicStatusProjection {
    FMythicStatusProjection(const FMythicCondition &Saved, double Until);
    FMythicStatusProjection(const FMythicConditionValues &Saved, TConstArrayView<FMythicStatusSpill> Statuses,
                            const FMythicRecovery &Recovery, double Until, bool bNextPulse = false);
    TArray<double, TInlineAllocator<FMythicStatusMeters::Count>> Next;
    double Elapsed = 0.;
    float Health = 0.f;
    float Shield = 0.f;
    int32 LethalGroup = INDEX_NONE;
    int32 DueGroup = INDEX_NONE;
    FMythicDamagePayment Payment;
};

UCLASS()
class MYTHIC_API UMythicDamageApplication : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()
public:
    UMythicDamageApplication();
    void CaptureActionAttributes(const UAbilitySystemComponent* ASC,struct FMythicAbilityActionSource& Out) const;
    bool IsSourceAttribute(const FGameplayAttribute& Attribute) const;

    static bool ValidateWeapon(const UObject *Source, const FGameplayTagContainer &Tags, bool &bSecondary);
    static bool ResolveMassStrike(const UWorld &World, const FMythicWeaponStrike &Strike, FMythicStrikeResult &Result);
    static bool ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Attack, const FHitResult &Hit,
        const MythicMassCombat::FReceipt &Attacker, MythicMassCombat::FReceipt &Out);
    static void ApplyLanding(class AMythicCharacter &Body, float Speed);
    static void ApplyWorldBoundary(AActor &Body, float Health);
    static bool CaptureStatusDefense(const FGameplayEffectSpec &Spec, const UAbilitySystemComponent &Target,
                                     FMythicStatusSpill &Group);
    static bool ExecuteTargetDamage(const FGameplayEffectSpec &Spec, UAbilitySystemComponent *Target,
        FGameplayTag Magnitude, FGameplayEffectCustomExecutionOutput *Output);
    static float ApplySkillDamageBonus(float Damage, bool bIsSkillHit, float BonusSkillDamage);

    // Buildup one landed proc contributes. Never negative: a hit must never drain the meter it is filling.
    static float ComputeBuildupPerProc(float BasePerProc, float SourceMultiplier);

    // Armour must not reduce a hit below the chip floor, but a hit already nullified stays nullified —
    // otherwise immunity through IncomingDamageMultiplier cannot be expressed.
    static float ApplyChipFloor(float Damage, float MinChipDamage);

    /** Suppresses Gameplay Cues owned by an application effect when damage is rejected before landing. */
    static void MarkDamageExecutionAborted(
        FGameplayEffectCustomExecutionOutput &OutExecutionOutput);

    /**
     * Applies the native Damage.Hit cue policy to a fully composed pre-mitigation damage value. Zero, negative, or
     * non-finite damage suppresses the application GE's automatic hit cue; positive damage leaves it enabled.
     * Returns true when the resolved hit carries no damage. Status buildup may still be processed by the caller.
     */
    static bool HandleResolvedDamageCuePolicy(
        float ResolvedDamage,
        FGameplayEffectCustomExecutionOutput &OutExecutionOutput);

protected:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const override;

private:
    static bool DeliverDamage(UAbilitySystemComponent &Target, const FMythicDamageInput &Input, float Shield,
        const FMythicDamagePayment &Payment, TFunctionRef<bool()> StillAllowed);
    static bool ExecuteMassStrike(UAbilitySystemComponent &Target, const FMythicDamageInput &Input,
        FMythicGameplayEffectContext &Context, const FGameplayEffectCustomExecutionParameters *Params,
        FGameplayEffectCustomExecutionOutput *Output);
    TArray<FGameplayEffectAttributeCaptureDefinition> IncreasedComposeCaptures;
    TArray<FGameplayEffectAttributeCaptureDefinition> MoreComposeCaptures;
};

/** An instant, authored amount needs only the target captures. */
UCLASS()
class MYTHIC_API UMythicFixedDamage : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()
public:
    UMythicFixedDamage();

protected:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};

/** The Clock supplies the status aggregate and its original source. */
UCLASS()
class MYTHIC_API UMythicStatusDamage : public UMythicFixedDamage {
    GENERATED_BODY()

protected:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                        FGameplayEffectCustomExecutionOutput &Output) const override;
};
