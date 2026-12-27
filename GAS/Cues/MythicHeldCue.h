#pragma once

#include "GAS/Cues/MythicCue.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "MythicHeldCue.generated.h"

class UMythicCombatComponent;
class UNiagaraComponent;

/** A cue that plays on a character from the moment an action starts it until the action ends it. */
USTRUCT()
struct FMythicHeldCue : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY()
    FGameplayTag Cue;

    UPROPERTY()
    FMythicCueParameters Parameters;

    /** The action that started it. Known to the server only. */
    UPROPERTY(NotReplicated)
    FGuid Activation;

    /** The body this machine plays it on. */
    UPROPERTY(NotReplicated)
    TWeakObjectPtr<AActor> Body;

    UPROPERTY(NotReplicated)
    TWeakObjectPtr<UNiagaraComponent> Particles;

    /** Play it on the character's body, once per body. The cue can reach a client before the body does. */
    void Show(const UMythicCombatComponent &Character);
    void Hide();
    void PostReplicatedAdd(const struct FMythicHeldCues &List);
    void PreReplicatedRemove(const FMythicHeldCues &List);
};

USTRUCT()
struct FMythicHeldCues : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicHeldCue> Items;

    /** Plays the cues that arrive from the server. */
    UPROPERTY(NotReplicated)
    TWeakObjectPtr<UMythicCombatComponent> Character;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &Info) {
        return FastArrayDeltaSerialize<FMythicHeldCue, FMythicHeldCues>(Items, Info, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicHeldCues> : TStructOpsTypeTraitsBase2<FMythicHeldCues> {
    enum { WithNetDeltaSerializer = true };
};
