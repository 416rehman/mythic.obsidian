#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"

class AActor;
class UAbilitySystemComponent;
class UMythicLifeComponent;
class UWorld;

UENUM()
enum class EMythicLifePhase : uint8 {
    Alive = 0,
    Downed,
    Dead
};

/** Server combat strain recovers between hits, including time spent away from the world. */
struct MYTHIC_API FMythicStrainSample {
    double WrittenAt = 0.;
    float Value = 0.f;

    float Read(double Now) const;
    void Add(float Amount, double Now);
};

/** Authority life state for any entity, stored in Combat and mirrored into Mass condition fragments. */
struct MYTHIC_API FMythicEntityLifeState {
    EMythicLifePhase Phase = EMythicLifePhase::Alive;
    FMythicEntityId DownedBy;
    FMythicEntityId ReviverId;
    double BleedOutAt = 0.0;
    double ReviveLastSampleAt = 0.0;
    double InCombatUntil = 0.0;
    float ReviveProgressSeconds = 0.0f;
    float ReviverHealthAtLastTick = 0.0f;
    bool bRevivable = false;
    bool bPayReviverOnNextRevive = false;

    bool IsAlive() const { return Phase == EMythicLifePhase::Alive; }
    bool IsDowned() const { return Phase == EMythicLifePhase::Downed; }
    bool IsDead() const { return Phase == EMythicLifePhase::Dead; }
};
static_assert(std::is_trivially_copyable_v<FMythicEntityLifeState>);

/** Pure life state machine and Mass/actor query helpers free of ACharacter or timer ownership. */
struct MYTHIC_API FMythicLifeRules {
    static bool CanReviveTarget(bool bTargetDowned, bool bReviverDowned);
    static float ComputeReviveReward(bool bReviverIsEligiblePlayer, float ConfiguredReward);
    static float ComputeReviveProgressAfterTick(float CurrentSeconds, float DeltaSeconds, float ChannelSeconds);
    static bool IsReviveComplete(float ProgressSeconds, float ChannelSeconds);
    static bool ShouldContinueReviveChannel(bool bTargetDowned, bool bReviverValid, bool bReviverDowned, bool bReviverInRange);
    static bool ShouldInterruptReviveOnDamage(float ReviverHealthNow, float ReviverHealthAtLastTick);
    static bool IsEligibleForSharedKillCredit(bool bIsKiller, float DistSqToVictim, float RangeSq);
    static float EffectiveStaminaCost(float RawCost, float StaminaCostReduction);
    static float HealthAfterGain(float Current, float Maximum, float Amount);
    static float ComputeRegenTarget(float Cur, float Max, float Rate, float DeltaSeconds);
    static float ComputeStaminaAfterSprintTick(float Cur, float DrainPerSecond, float DeltaSeconds);
    static bool ShouldRecoverFromExhaustion(float CurrentStamina, float MaxStamina, float RecoverFraction);

    static FMassEntityHandle ResolveMassEntity(const UWorld *World, const AActor *Actor, FMassEntityHandle ExplicitMassEntity = {});
    static void ApplyMovementScale(UWorld *World, FMassEntityHandle MassEntity, const FMythicEntityId &Expected, float Scale,
                                   double ValidUntil = MAX_dbl);
    static FVector ResolveEntityVelocity(const UWorld *World, FMassEntityHandle MassEntity, const AActor *Actor);
    static bool ResolveEntityLocation(const UWorld *World, FMassEntityHandle MassEntity, const AActor *Actor, FVector &OutLocation);
};

namespace MythicCombat {
/** Authority map of per-entity life state indexed by FMythicEntityId. */
class MYTHIC_API FLifeStore {
public:
    struct FEntry {
        FMythicEntityLifeState State;
        FMassEntityHandle MassEntity;
        TWeakObjectPtr<UMythicLifeComponent> BoundComponent;
        TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
        TWeakObjectPtr<AActor> BoundActor;
    };

    void Upsert(const FMythicEntityId &EntityId, const FMythicEntityLifeState &State, FMassEntityHandle MassEntity = {},
                UMythicLifeComponent *Component = nullptr, UAbilitySystemComponent *ASC = nullptr, AActor *Actor = nullptr);
    void UpdateState(const FMythicEntityId &EntityId, const FMythicEntityLifeState &State);
    void UnbindComponent(const FMythicEntityId &EntityId, const UMythicLifeComponent *Component);

    const FMythicEntityLifeState *FindState(const FMythicEntityId &EntityId) const;
    FMythicEntityLifeState *FindState(const FMythicEntityId &EntityId);
    const FEntry *FindEntry(const FMythicEntityId &EntityId) const { return Entries.Find(EntityId); }
    FEntry *FindEntry(const FMythicEntityId &EntityId) { return Entries.Find(EntityId); }
    bool IsEmpty() const { return Entries.IsEmpty(); }
    int32 Num() const { return Entries.Num(); }

    void SyncToMassFragment(UWorld &World, const FMythicEntityId &EntityId) const;
    void SyncFromMassFragment(UWorld &World, const FMythicEntityId &EntityId);
    void Remove(const FMythicEntityId &EntityId) { Entries.Remove(EntityId); }
    void Flush() { Entries.Reset(); }

private:
    TMap<FMythicEntityId, FEntry> Entries;
};
}
