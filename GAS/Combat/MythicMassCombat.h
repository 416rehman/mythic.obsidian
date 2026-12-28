#pragma once

#include "Containers/RingBuffer.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Combat/MythicReactionPath.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/Executions/MythicMassImpact.h"
#include "GAS/Combat/MythicAttackActions.h"
#include "Templates/PimplPtr.h"
#include "World/LivingWorld/LivingWorldTypes.h"

struct FMassEntityManager;
struct FMythicStat;
struct FMythicStatusSpill;
struct FMythicSkillStatus;
struct FMythicConditionValues;
struct FMythicTriggerParty;
struct FMythicTalentBurst;
class UAttackFragment;
class UMythicCognitiveBrainSubsystem;
class UMythicLivingWorldSubsystem;
class UMythicStatusEffectDefinition;

namespace MythicMassCombat {

inline FParticipant Participant(FMassEntityHandle Entity) {
    return Entity.IsSet() ? FParticipant{uint32(Entity.Index) + 1, uint32(Entity.SerialNumber)} : FParticipant{};
}

FParticipant Participant(const AActor *Actor);
class FShieldGrants;
struct FProfile;
struct FCombatant;
struct FPulse;

struct FAction {
    const FGameplayTagContainer &State;
    MythicCombat::FHitRollKey Rolls;
    float Damage;
    float Share;
    bool bScaleWithPrimaryStats;
    const FMythicSkillStatus *SkillStatus = nullptr;
};

struct FAttack {
    FMythicEntityId Id;
    FVector Location;
    const FGameplayTagContainer &Tags;
    const FGameplayTagContainer &Weapon;
    const FGameplayTagContainer &Facets;
    FGameplayTag Origin;
    TFunctionRef<float(const FMythicStat &, const FGameplayTagContainer &)> Read;
    bool bSecondary = false;
    /** A developer cheat: any wound empties the target's shield and health. */
    bool bOneShot = false;
    float Bonus = 1.f;
    float Control = 1.f;
    /** How hard the weapon throws a body it kills. */
    float DeathImpact = 1.f;
    const FGameplayTagContainer *Intents = nullptr;
    const FGameplayTagContainer *Overrides = nullptr;
    FGuid Activation;
    uint32 Branch = 0;
    FMythicReactionPath Reactions;
    const FAction *Action = nullptr;
};

DECLARE_DELEGATE_ThreeParams(FShieldPayment, FGuid, float, const FAttack &);

struct FEventTarget {
    FMassEntityHandle Entity;
    FVector Location = FVector::ZeroVector;
    FVector Forward = FVector::ZeroVector;
    float HealthFraction = 1.f;
    FGameplayTagContainer Tags;

    void Describe(const FMythicEntityId &Id, FMythicTriggerParty &Out) const;
};

struct FReceipt : FEventTarget {
    MythicCombat::FHitRollKey Key;
    FMythicFactionId Faction;
    FGameplayTag Role;
    FGameplayTagContainer Intents;
    float Attempted = 0.f;
    float Dealt = 0.f;
    float Lost = 0.f;
    float Absorbed = 0.f;
    float Strain = 0.f;
    float Force = 0.f;
    bool bHostile = false;
    bool bDodged = false;
    bool bCritical = false;
    bool bKilled = false;
};

struct FStatusKill {
    FMythicEntityId Source;
    FGameplayTag Status;
    MythicCombat::FHitRollKey Key;
    FGuid Activation;
    uint32 Branch;
    FMythicReactionPath Reactions;
};

struct FStrike {
    FMythicStrikeTarget Attacker;
    FMythicStrikeTarget Victim;
    FActionHandle Handle;
    float Reach = 0.f;
    FGuid Weapon;
    int32 Action = INDEX_NONE;
    int32 NextSample = 0;
};

struct FKind {
    int32 Profile = INDEX_NONE;
    int32 Strike = INDEX_NONE;
};

class FCombat {
    UMythicLivingWorldSubsystem &Living;
    FImpactExecution Impacts;
    FAttackActions Actions;
    FTimeline Pulses;
    TArray<TPimplPtr<FProfile>> Profiles;
    TMap<FGameplayTag, FKind> Kinds;
    TMap<FParticipant, FStrike> Strikes;
    TSharedPtr<FShieldGrants> Shields;
    TMap<FParticipant, float> PermanentShieldLimits;
    TMap<FGuid, FShieldPayment> ShieldPayments;
    TRingBuffer<FMassEntityHandle> PendingEquipment;
    TPimplPtr<FCombatant> Attacking;
    TPimplPtr<FCombatant> Defending;
    uint64 Sequence = 0;
    bool bReady = false;
    bool bRejected = false;
    bool bAdvancingPulses = false;

    bool Prepare();
    void PrepareEquipment(FMassEntityManager &Manager);
    bool CanUse(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bAttack, FTransform *Ongoing = nullptr) const;
    bool Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, double Now, FCombatant &Row,
        const FTransform *Ongoing = nullptr, FPulse *Pulse = nullptr, float Withdrawn = 0.f);
    /** A due pulse or a retired ward can store a later time than its caller read, so this reads the clock itself. */
    bool Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, FCombatant &Row);
    void OnShieldRemoved(FGuid Id, float Remaining, const FMythicStrikeTarget &Target);
    void AdvancePulses(FMassEntityManager &Manager, double Now);
    void Contact(FMassEntityManager &Manager, const FStrike &Strike, double Now);
    void Write(FMassEntityManager &Manager, FCombatant &Subject);
    void HitPlayer(FMassEntityManager &Manager, FCombatant &Body, AActor &Target, const FAttack &Attack, const FHitResult &Hit, double Now);
    void Release(FMassEntityManager &Manager, const FMythicStrikeTarget &Wearer, const FMythicTalentBurst &Burst);
    void CommitHit(FMassEntityManager &Manager, FCombatant *Body, FCombatant *Target, AActor *Other,
        const FAttack *Attack, const FPulse *Pulse, const FGameplayTagContainer &Intents,
        const MythicCombat::FHitRollKey &Key, bool bLethal);
    bool Resolve(FMassEntityManager &Manager, const FAttack *Attack, FCombatant *Body, FCombatant &Target,
        const FHitResult &Hit, const MythicCombat::FHitRollKey &Reserved, FReceipt *Receipt, const FPulse *Pulse = nullptr);

public:
    explicit FCombat(UMythicLivingWorldSubsystem &Owner) : Living(Owner) {}
    FEffectHandle Schedule(int32 Slot, double From, TConstArrayView<FMythicStatusSpill> Groups);
    void Unschedule(FEffectHandle Handle) { Pulses.Cancel(Handle); }
    bool SettleDue(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, double Now, bool bLive);
    void ReportStatusKill(const FStatusKill &Kill, const FMythicTriggerParty &Victim);
    bool CanReceive(FMassEntityManager &Manager, const FMythicStrikeTarget &Target);
    bool Describe(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, FEventTarget &Out);
    MythicCombat::FHitRollKey Reserve(FMassEntityManager &Manager, const FMythicEntityId &Source, const FMythicStrikeTarget &Target);
    void Receive(FMassEntityManager &Manager, const FAttack &Source, const FMythicMassContact &Hit,
        const MythicCombat::FHitRollKey &Reserved, FReceipt &Receipt);
    FGuid GrantShield(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, FParticipant Source,
        FGuid Activation, FName Key, float Amount, float Duration, FShieldPayment Payment);
    void KeepPermanentShield(FMassEntityHandle Entity, FMythicConditionValues &Saved) const;
    void ClearShields(FMassEntityHandle Entity);
    bool ApplyExposure(FMassEntityManager &Manager, const FMythicStrikeTarget &Target,
        const UMythicStatusEffectDefinition &Definition, float Severity, float Duration);
    /** Gives points of health, nourishment and hydration to an NPC that is alive. */
    bool Feed(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, float Health, float Nourishment, float Hydration);
    bool ApplyStatus(FMassEntityManager &Manager, const FAttack &Source, const FMythicStrikeTarget &Target,
        FGameplayTag Status, float Duration, const MythicCombat::FHitRollKey &Key, float ResistRoll);
    void QueueEquipment(FMassEntityHandle Entity) { PendingEquipment.Add(Entity); }
    bool HasAction(FMassEntityHandle Entity) const;
    bool IsStriking(FMassEntityHandle Entity, const FMythicEntityId &Id, const FMythicStrikeTarget &Victim) const;
    bool CanStrike(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim) const;
    bool Start(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim);
    void Advance(FMassEntityManager &Manager, UMythicCognitiveBrainSubsystem &Brain, double Now);
    void Defend(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bHold);
    void CancelStrike(FMassEntityHandle Entity);
    void Cancel(FMassEntityHandle Entity);
};
}
