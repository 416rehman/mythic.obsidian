#pragma once

#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicReactionPath.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MassAbilities/Grants.h"

struct FMythicTriggerSpec;
struct FTalentSpec;
struct FMythicTalentProgress;
class UTalentDefinition;
struct FGameplayEventData;
class UAbilitySystemComponent;
class UMythicGA_Triggered;

struct FMythicTriggerParty {
    FMythicCombatQueryHit Contact;
    FVector Forward = FVector::ZeroVector;
    FGameplayTagContainer Tags;
    float Health = 1.f;

    bool IsPresent() const { return Contact.Actor.IsValid() || Contact.MassEntity.IsSet(); }
    void ReadActor(AActor &Actor);
    void ReadOther(const FGameplayEventData &Event);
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
    const UMythicGA_Triggered *Ability = nullptr;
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
    void Dispatch(TConstArrayView<FMythicTriggerSpec> Rules, UAbilitySystemComponent &Source,
        const FGameplayEventData *Payload, FGameplayTag EventTag, TFunctionRef<bool()> IsBound,
        const UTalentDefinition *Talent, const UMythicGA_Triggered *Instance = nullptr);
    bool Fire(int32 Index, const FMythicTriggerSpec &Rule,
        const FMythicTriggerEvent &Event, TFunctionRef<bool(FMythicCombatQueryHit &, float, uint32, float, const FMythicReactionPath &)> Apply);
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
