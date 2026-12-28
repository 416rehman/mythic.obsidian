#pragma once

#include "GameplayTagContainer.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicReactionPath.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MassAbilities/Grants.h"

namespace MythicMassCombat { struct FAttack; }
struct FMythicTriggerSpec;
struct FTalentSpec;
struct FMythicTalentProgress;
class UTalentDefinition;
struct FMythicEventData;
class UMythicCombatComponent;

struct FMythicTriggerParty {
    FMythicCombatQueryHit Contact;
    FVector Forward = FVector::ZeroVector;
    FGameplayTagContainer Tags;
    float Health = 1.f;

    bool IsPresent() const { return Contact.Actor.IsValid() || Contact.MassEntity.IsSet(); }
    void ReadActor(AActor &Actor);
    void ReadOther(const FMythicEventData &Event);
    void ReadSource(UWorld &World, const FMythicEntityId &Id);
    static const FMythicTriggerParty *ResolveTarget(const FMythicTriggerSpec &Rule,
        const FMythicTriggerParty &Owner, const FMythicTriggerParty &Other);
};

struct FMythicTriggerEvent {
    UWorld &World;
    FGameplayTag Tag;
    const FGameplayTagContainer &Facets;
    const FMythicTriggerParty &Owner;
    const FMythicTriggerParty &Other;
    MythicCombat::FHitRollKey Key;
    uint32 Branch;
    bool bPeriodic;
    const FMythicReactionPath &Reactions;
};

struct FMythicTriggerRoll {
    float Chance;
    float Radius;
    float Duration;
};

/** One damage roll and one target filter per release, shared by bodies and residents. */
struct FMythicTalentBurst {
    explicit FMythicTalentBurst(const UTalentDefinition &Definition);
    float Damage;
    float Radius;
    MythicCombat::FHitRollKey Roll;
    TWeakObjectPtr<const UTalentDefinition> Source;

    void Gather(UWorld &World, const FMythicTriggerParty &Owner, TArray<FMythicCombatQueryHit> &Out) const;
    void Release(UMythicCombatComponent &Owner) const;
};

struct FMythicTriggerState {
    static bool CanStore(FGameplayTag Origin);
    bool Bind(const UTalentDefinition &Definition, FGuid Item, const FTalentSpec &Talent,
              TConstArrayView<FTalentSpec> Peers = {}, const FGameplayTagContainer *ItemTags = nullptr);
    bool Bind(TConstArrayView<FMythicTriggerSpec> Rules, const FString &Path, TFunctionRef<float(FGameplayTag, float)> Value,
        FGuid Item = {}, TConstArrayView<FMythicTalentProgress> Progress = {});
    bool Save(FTalentSpec &Talent) const;
    void Dispatch(const UTalentDefinition &Talent, UMythicCombatComponent &Source, const FMythicEventData *Payload,
        FGameplayTag EventTag, TFunctionRef<bool()> IsBound, TFunctionRef<bool(const UTalentDefinition *)> InUse);
    bool Trigger(int32 Index, const UTalentDefinition &Talent, const FMythicTriggerEvent &Event,
        MythicMassCombat::FAttack &Source, TFunctionRef<bool()> IsBound);
    bool Fire(int32 Index, const FMythicTriggerSpec &Rule,
        const FMythicTriggerEvent &Event, TFunctionRef<bool(FMythicCombatQueryHit &, float, uint32, float, const FMythicReactionPath &)> Apply);
    bool ListensFor(FGameplayTag Tag) const;
    bool IsDirty() const;
    void Saved();
    const UTalentDefinition *Borrowed() const;
    /** One event path for bodies and residents. Count only the kill event credited to this wearer. */
    bool React(const UTalentDefinition &Power, const FMythicTriggerEvent &Event, MythicMassCombat::FAttack &Source,
               TFunctionRef<bool()> IsBound, TFunctionRef<bool(const UTalentDefinition *)> InUse);
    bool CountKill(const UTalentDefinition &Power, TFunctionRef<bool(const UTalentDefinition *)> InUse);
    bool Absorb(const UTalentDefinition &Power, float &Damage);

private:
    struct FListener {
        FGameplayTag Event;
        UE::MassAbilities::FGrantHandle Grant;
        FMythicTriggerRoll Amounts;
    };
    TSharedPtr<struct FMythicPowerState> PowerState;
    UE::MassAbilities::TGrantStore<FGameplayTag> Grants;
    UE::MassAbilities::FEventBatch Deliveries;
    TArray<FListener, TInlineAllocator<1>> Listeners;
    FMythicReactionGrant Grant;
    uint32 Branch = 0;
    uint64 Sequence = 0;
    int32 Depth = 0;
    bool bDirty = false;
};
