#pragma once

#include "CoreMinimal.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/Executions/MythicStatRead.h"
#include "GAS/Life/MythicCondition.h"

struct FMythicDamageOriginRules;
struct FMythicAbilityActionSource;
struct FMythicEffectContext;
namespace MythicMassCombat { struct FAttack; struct FReceipt; }

/** Total includes shield absorption. Only health actually lost contributes to wound threat. */
struct FMythicDamagePayment {
    float Total = 0.f;
    float Shield = 0.f;
    float Health() const { return Total - Shield; }
};

/** A synchronous view of a hit. Every hit and status pulse supplies the same facts to health and death. */
struct FMythicDamageInput {
    FMythicEffectContextHandle Context;
    const FGameplayTagContainer &SourceTags;
    const FGameplayTagContainer &TargetTags;
    /** The effect that dealt it. Null for a weapon, skill or rune strike. */
    const UMythicEffect *Definition = nullptr;
};

struct FMythicStrikeStats {
    const FGameplayTagContainer &Tags;
    TFunctionRef<float(const FMythicStat &)> Read;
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
    float ElementalMultiplier(float Reduction) const;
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

/** Every hit, status pulse and fall is worked out and paid here. */
class MYTHIC_API FMythicDamageApplication {
public:
    /** Every stat a hit reads from either character. */
    static const TArray<FMythicStatRead> &GetStatReads();
    static bool ReadsFromSource(const FMythicStat &Stat);
    static void CaptureActionAttributes(const UMythicCombatComponent *System, FMythicAbilityActionSource &Out);
#if WITH_EDITOR
    /** Read the status library and the settings again before the next hit. */
    static void ForgetStatReads();
#endif

    static bool ValidateWeapon(const UObject *Source, const FGameplayTagContainer &Tags, bool &bSecondary);
    static bool ResolveMassStrike(const UWorld &World, const FMythicWeaponStrike &Strike, FMythicStrikeResult &Result);
    static bool ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Attack, const FHitResult &Hit,
        const MythicMassCombat::FReceipt &Attacker, MythicMassCombat::FReceipt &Out);
    /** Handle carries this contact's own context. Returns false when the target refused the hit. */
    static bool Strike(UMythicCombatComponent &Target, const MythicMassCombat::FAttack &Attack,
        const FMythicEffectContextHandle &Handle);
    static void ApplyLanding(class AMythicCharacter &Body, float Speed);
    static void ApplyWorldBoundary(AActor &Body, float Health);
    static bool CaptureStatusDefense(const FMythicEffectSpec &Spec, UMythicCombatComponent &Target,
                                     FMythicStatusSpill &Group);
    /** Pays the amount the source supplied under Magnitude: a fall, a price in health or one status pulse. */
    static bool ExecuteTargetDamage(const FMythicEffectSpec &Spec, UMythicCombatComponent *Target, FGameplayTag Magnitude);
    static float ApplySkillDamageBonus(float Damage, bool bIsSkillHit, float BonusSkillDamage);

    // Buildup one landed proc contributes. Never negative: a hit must never drain the meter it is filling.
    static float ComputeBuildupPerProc(float BasePerProc, float SourceMultiplier);

    // Armour must not reduce a hit below the chip floor, but a hit already nullified stays nullified —
    // otherwise immunity through IncomingDamageMultiplier cannot be expressed.
    static float ApplyChipFloor(float Damage, float MinChipDamage);

private:
    static bool DeliverDamage(UMythicCombatComponent &Target, const FMythicDamageInput &Input, float Shield,
        const FMythicDamagePayment &Payment, TFunctionRef<bool()> StillAllowed);
};
