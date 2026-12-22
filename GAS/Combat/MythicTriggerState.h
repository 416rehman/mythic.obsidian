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
struct FGameplayEventData;
class UAbilitySystemComponent;

struct FMythicTriggerParty {
    FMythicCombatQueryHit Contact;
    FVector Forward = FVector::ZeroVector;
    FGameplayTagContainer Tags;
    float Health = 1.f;

    bool IsPresent() const { return Contact.Actor.IsValid() || Contact.MassEntity.IsSet(); }
    void ReadActor(AActor &Actor);
    void ReadOther(const FGameplayEventData &Event);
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

struct FMythicTriggerState {
    bool Bind(const UTalentDefinition &Definition, FGuid Item, const FTalentSpec &Talent);
    bool Bind(TConstArrayView<FMythicTriggerSpec> Rules, const FString &Path, TFunctionRef<float(FGameplayTag, float)> Value,
        FGuid Item = {}, TConstArrayView<FMythicTalentProgress> Progress = {});
    bool Save(FTalentSpec &Talent) const;
    void Dispatch(const UTalentDefinition &Talent, UAbilitySystemComponent &Source, const FGameplayEventData *Payload,
        FGameplayTag EventTag, TFunctionRef<bool()> IsBound);
    bool Trigger(int32 Index, const UTalentDefinition &Talent, const FMythicTriggerEvent &Event,
        MythicMassCombat::FAttack &Source, TFunctionRef<bool()> IsBound);
    bool Fire(int32 Index, const FMythicTriggerSpec &Rule,
        const FMythicTriggerEvent &Event, TFunctionRef<bool(FMythicCombatQueryHit &, float, uint32, float, const FMythicReactionPath &)> Apply);
    bool ListensFor(FGameplayTag Tag) const {
        return Listeners.ContainsByPredicate([Tag](const auto &Listener) { return Listener.Event == Tag; });
    }
    bool IsDirty() const { return bDirty; }
    void Saved() { bDirty = false; }

private:
    struct FListener {
        FGameplayTag Event;
        UE::MassAbilities::FGrantHandle Grant;
        FMythicTriggerRoll Amounts;
    };
    UE::MassAbilities::TGrantStore<FGameplayTag> Grants;
    UE::MassAbilities::FEventBatch Deliveries;
    TArray<FListener, TInlineAllocator<1>> Listeners;
    FMythicReactionGrant Grant;
    uint32 Branch = 0;
    uint64 Sequence = 0;
    int32 Depth = 0;
    bool bDirty = false;
};
