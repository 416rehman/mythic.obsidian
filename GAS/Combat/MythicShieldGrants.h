#pragma once

#include "MassAbilityEffectRuntime.h"

namespace MythicMassCombat {
using namespace UE::MassAbilities;

/** The ordinary reserve stays on the entity. Only temporary points and their extra capacity live here. */
class FShieldGrants {
    enum ESlot { Points, Capacity, Count };
    struct FGrant {
        FGuid Id;
        FGuid Activation;
        FName Key;
        FParticipant Source;
        FEffectHandle Effect;
    };

public:
    DECLARE_DELEGATE_TwoParams(FRemoved, FGuid, float);

    bool Compile(FGameplayTag Balance, FGameplayTag Maximum, float Duration);
    void Advance(FTimespan Through);
    FGuid Find(FParticipant Target, FParticipant Source, FGuid Activation, FName Key) const;
    FGuid Grant(FParticipant Target, FParticipant Source, FGuid Activation, FName Key, float Extra, float Added,
                float Duration, FRemoved Removed);
    bool Remove(FParticipant Target, FGuid Id);
    void Clear(FParticipant Target);
    float Remaining(FParticipant Target, FGuid Id);
    float Total(FParticipant Target) const;
    float ExtraCapacity(FParticipant Target) const;
    void Settle(FParticipant Target, float Before, float After, bool bDamage, TFunctionRef<void(FGuid, float)> Credit);

private:
    struct FAccount {
        FModifierValue Values[Count]{};
        TArray<FModifierInput, TInlineAllocator<Count>> Inputs;
        TArray<int32, TInlineAllocator<1>> Grants;
        FRemoved Removed;
        bool bClearing = false;

        FMassAbilityRows Rows() { return {Values, Inputs}; }
    };

    FMassAbilityProgram Program;
    FEffectRuntime Effects{Program};
    FMassAbilityWorkspace Work;
    FGameplayTag Shield;
    TMap<FParticipant, FAccount> Accounts;
    TSparseArray<FGrant> Links;
    TArray<FEffectSpend> Paid;

    const FGrant *Lookup(FParticipant Target, FGuid Id) const;
    bool Resolve(const FEffectDelivery &Event, FAccount &Account);
};
}
