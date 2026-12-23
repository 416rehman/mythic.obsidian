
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

/** A synchronous view of a hit. Every hit and status pulse supplies the same facts to health and death. */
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
    bool bResisted = false;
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
    void CaptureActionAttributes(const UMythicCombatComponent* ASC,struct FMythicAbilityActionSource& Out) const;
    bool IsSourceAttribute(const FGameplayAttribute& Attribute) const;

    static bool ValidateWeapon(const UObject *Source, const FGameplayTagContainer &Tags, bool &bSecondary);
    static bool ResolveMassStrike(const UWorld &World, const FMythicWeaponStrike &Strike, FMythicStrikeResult &Result);
    static bool ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Attack, const FHitResult &Hit,
        const MythicMassCombat::FReceipt &Attacker, MythicMassCombat::FReceipt &Out);
    /** Handle carries this contact's own context. Returns false when the target refused the hit. */
    static bool Strike(UMythicCombatComponent &Target, const MythicMassCombat::FAttack &Attack,
        const FGameplayEffectContextHandle &Handle, const UGameplayEffect &Effect);
    static void ApplyLanding(class AMythicCharacter &Body, float Speed);
    static void ApplyWorldBoundary(AActor &Body, float Health);
    static bool CaptureStatusDefense(const FGameplayEffectSpec &Spec, UMythicCombatComponent &Target,
                                     FMythicStatusSpill &Group);
    static bool ExecuteTargetDamage(const FGameplayEffectSpec &Spec, UMythicCombatComponent *Target, FGameplayTag Magnitude);
    static float ApplySkillDamageBonus(float Damage, bool bIsSkillHit, float BonusSkillDamage);

    // Buildup one landed proc contributes. Never negative: a hit must never drain the meter it is filling.
    static float ComputeBuildupPerProc(float BasePerProc, float SourceMultiplier);

    // Armour must not reduce a hit below the chip floor, but a hit already nullified stays nullified —
    // otherwise immunity through IncomingDamageMultiplier cannot be expressed.
    static float ApplyChipFloor(float Damage, float MinChipDamage);

private:
    static bool DeliverDamage(UMythicCombatComponent &Target, const FMythicDamageInput &Input, float Shield,
        const FMythicDamagePayment &Payment, TFunctionRef<bool()> StillAllowed);
    TArray<FGameplayEffectAttributeCaptureDefinition> IncreasedComposeCaptures;
    TArray<FGameplayEffectAttributeCaptureDefinition> MoreComposeCaptures;
};

/** An instant, authored amount needs only the target captures. */
UCLASS()
class MYTHIC_API UMythicFixedDamage : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()
public:
    UMythicFixedDamage();
};

/** The Clock supplies the status aggregate and its original source. */
UCLASS()
class MYTHIC_API UMythicStatusDamage : public UMythicFixedDamage {
    GENERATED_BODY()
};
