
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MassAbilityCooldown.h"
#include "UObject/SoftObjectPtr.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "MythicSkillProgressTypes.generated.h"

class UMythicSkillDefinition;
class UMythicSkillComponent;

/**
 * One skill's growth, keyed on the definition so a skill keeps what it earned whether or not it is currently bound
 * to a slot. Refinements are stored by ModifierId, so reordering a definition's Modifiers keeps every saved choice.
 */
USTRUCT(BlueprintType)
struct FMythicSkillProgress {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, SaveGame) bool bLearned = false;
    UPROPERTY(BlueprintReadOnly, SaveGame) TArray<FName> ActiveModifierIds;

    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Progression|Skills")
    TSoftObjectPtr<UMythicSkillDefinition> Skill;

    // Each level grants one point, so this doubles as the skill's point budget. A skill nobody has levelled is 1.
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Progression|Skills")
    int32 Level = 1;

    // Times the character has cast this skill. The authored ladder in UMythicValuesSettings turns this into Level,
    // which is why nothing a client can call needs to raise a level: practice is the only currency.
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Progression|Skills")
    int32 Uses = 0;
};

USTRUCT()
struct FMythicSkillProgressItem : public FFastArraySerializerItem {
    GENERATED_BODY()
    UPROPERTY() FMythicSkillProgress Data;
};

USTRUCT()
struct FMythicSkillProgressArray : public FFastArraySerializer {
    GENERATED_BODY()
    UPROPERTY() TArray<FMythicSkillProgressItem> Items;
    UPROPERTY(NotReplicated) TObjectPtr<UMythicSkillComponent> Owner;
    bool NetDeltaSerialize(FNetDeltaSerializeInfo& Info) {
        return FastArrayDeltaSerialize<FMythicSkillProgressItem, FMythicSkillProgressArray>(Items, Info, *this);
    }
    void PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters& Parameters);
};

template<> struct TStructOpsTypeTraits<FMythicSkillProgressArray> : TStructOpsTypeTraitsBase2<FMythicSkillProgressArray> {
    enum { WithNetDeltaSerializer = true };
};

USTRUCT()
struct FMythicSkillCooldown : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY(NotReplicated) FSoftObjectPath Source;
    UPROPERTY() FGameplayTag Group;
    UPROPERTY() FMassAbilityCooldown Timer;
};

USTRUCT()
struct FMythicSkillCooldownArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY() TArray<FMythicSkillCooldown> Items;
    FSimpleMulticastDelegate OnChanged;

    FMassAbilityCooldown Read(FGameplayTag Group) const;
    FMassAbilityCooldown ReadSource(const FSoftObjectPath &Source) const;
    void Record(FGameplayTag Group, const FSoftObjectPath &Source, FTimespan Now, const FMassAbilityCooldown &Timer,
                bool bRestart = false);
    bool Extend(FGameplayTag Group, const FSoftObjectPath &Source, FTimespan Now, float Seconds, float Duration = 0.f);

    // Only groups go to the skill bar. A socketed rune already sends its window with the badge.
    template<typename Type, typename SerializerType>
    bool ShouldWriteFastArrayItem(const Type &Item, bool bWritingOnClient) const {
        return Item.Group.IsValid() && FFastArraySerializer::ShouldWriteFastArrayItem<Type, SerializerType>(Item, bWritingOnClient);
    }

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &Info) {
        return FastArrayDeltaSerialize<FMythicSkillCooldown, FMythicSkillCooldownArray>(Items, Info, *this);
    }
    void PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters &) { OnChanged.Broadcast(); }
};

template<> struct TStructOpsTypeTraits<FMythicSkillCooldownArray> : TStructOpsTypeTraitsBase2<FMythicSkillCooldownArray> {
    enum { WithNetDeltaSerializer = true };
};

USTRUCT(BlueprintType)
struct FMythicAbilityCooldownSave {
    GENERATED_BODY()
    UPROPERTY(SaveGame) FSoftObjectPath Source;
    UPROPERTY(SaveGame) FGameplayTag Group;
    UPROPERTY(SaveGame) float RemainingSeconds = 0;
    UPROPERTY(SaveGame) float DurationSeconds = 0;
    UPROPERTY(SaveGame) FDateTime SavedAtUtc = FDateTime::MinValue();
};
