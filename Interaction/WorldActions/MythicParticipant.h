#pragma once

#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "Templates/UniquePtr.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class UItemDefinition;
class UMythicContainerInventory;
class UMythicCookingRecipe;
class UMythicItemInstance;
class UMythicNpcKindDefinition;
class UProficiencyDefinition;
class USoundBase;
class UWorld;
struct FMythicCueParameters;
struct FMythicBelief;
struct FMythicSecretDef;
struct FRewardsToGive;
struct FMythicStandingWord;

/** One stack that a participant carries, whether it is a live item or a line in an NPC's record. */
struct MYTHIC_API FMythicCarriedStack {
    const UItemDefinition* Definition = nullptr;
    FGameplayTagContainer Types;
    /** Common for goods without a grade. */
    EMythicYieldQuality Grade = EMythicYieldQuality::Common;
    int32 Quantity = 0;
    /** Finds the stack again within the same call. */
    int32 Index = INDEX_NONE;
    /** Points of condition left, and how many it has when new. Zero for goods that do not wear out. */
    int32 Condition = 0;
    int32 MaxCondition = 0;
    /** Too worn to work with. */
    bool bBroken = false;
    /** In use as a weapon, armour or tool. */
    bool bWorn = false;
    /** The side that it was stolen from, whose merchants and officers know it again. */
    FGameplayTag StolenFrom;

    /** One new unit, to test whether goods of this kind would do. */
    static FMythicCarriedStack Of(const UItemDefinition& Definition);
    static FMythicCarriedStack Of(const UMythicItemInstance& Item);
};

/** Part of a stack that a participant gives up. */
struct FMythicSpentItem {
    UMythicItemInstance* Item;
    int32 Count;
};

/** How a piece of news reads to a player. */
enum class EMythicNews : uint8 {
    Progress,
    /** Something that went on while the user was busy elsewhere. */
    Report,
    /** Bad news to take in at a glance, such as why something did not work. */
    Trouble,
    /** What somebody says to the user. */
    Speech,
};

/**
 * Whoever carries out a world action. Players and NPCs each have one version, and every ability here is required of both.
 * An action that needs something new from its user adds it here, so it cannot work for players alone.
 */
class MYTHIC_API FMythicParticipant {
public:
    virtual ~FMythicParticipant() = default;

    /** Null when nobody with this identity is in the world and able to act. */
    static TUniquePtr<FMythicParticipant> Find(UWorld& World, const FMythicEntityId& Id);

    const FMythicEntityId& GetId() const { return Id; }
    UWorld& GetWorld() const { return World; }

    /** The middle of the body. */
    virtual FVector GetLocation() const = 0;
    virtual float GetHealth() const = 0;
    virtual FMythicFactionId GetFaction() const = 0;
    /** False for a kind that cannot turn a handle or hold a tool, such as a wolf. */
    virtual bool HasHands() const = 0;
    /** Zero without a skill. */
    virtual int32 GetLevel(const UProficiencyDefinition* Skill) const = 0;
    /** Decides how good the goods are that the participant makes or gathers. */
    virtual int32 GetCombatLevel() const = 0;
    /** What the participant has learned or was born with, such as schematics and traits. */
    virtual FGameplayTagContainer GetTraits() const = 0;
    /** What the participant has earned with a faction, in points. */
    virtual float GetStanding(FMythicFactionId Side) const = 0;
    /** What that faction thinks of the participant, and what comes with it. */
    const FMythicStandingWord& GetWord(FMythicFactionId Side) const;

    /** Visits what the participant carries until Visit returns false. */
    virtual void VisitCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Visit) const = 0;
    TOptional<FMythicCarriedStack> FindCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Fits) const;
    /** Uses up part of a stack. False when it no longer holds that many. */
    virtual bool Consume(const FMythicCarriedStack& Stack, int32 Count) = 0;
    /**
     * Shows the items in the pack to Choose and uses up what it lists. Choose returns false to leave everything as it is. Use
     * this for goods whose level, grade or freshness matters.
     */
    virtual bool Spend(TFunctionRef<bool(TConstArrayView<UMythicItemInstance*> Pack, TArray<FMythicSpentItem>& Spent)> Choose) = 0;
    /** Takes points off the condition of a tool. */
    virtual void WearOut(const FMythicCarriedStack& Tool, int32 Points) = 0;
    /** The actor that new items for this participant are made under. */
    virtual AActor& GetItemOwner() const = 0;
    /** Packs as many units of the item as fit, or all or none with bWhole. Returns how many. The caller destroys the rest. */
    virtual int32 Keep(UMythicItemInstance& Item, bool bWhole = false) = 0;
    /** Goods that do not fit drop beside the participant. */
    virtual void Receive(const FRewardsToGive& Rewards) = 0;
    /** Takes over an item that belongs to nobody. What does not fit drops beside the participant. */
    virtual void Accept(UMythicItemInstance& Item) = 0;
    /** Hands over part of a stack as an item that belongs to nobody. Null, with nothing changed, when it no longer holds that many. */
    virtual UMythicItemInstance* GiveUp(const FMythicCarriedStack& Stack, int32 Count) = 0;
    /** Gives points of condition back to worn gear. */
    virtual void Mend(const FMythicCarriedStack& Gear, int32 Points) = 0;

    /** True when at least one more unit fits. */
    virtual bool HasRoom(const UItemDefinition& Goods) const = 0;
    /** How many units the participant buys when it can have up to Available. */
    virtual int32 CountWanted(const UItemDefinition& Goods, int32 Available) const = 0;
    /** False, with nothing paid, when there are too few coins. */
    virtual bool Pay(const UItemDefinition& Coin, int32 Count) = 0;
    virtual void Earn(UItemDefinition& Coin, int32 Count) = 0;

    /** Without a skill this is fighting experience. Work says what was done, for perks that watch for it. */
    virtual void Learn(const UProficiencyDefinition* Skill, float Experience, const FGameplayTagContainer& Work = {}) = 0;
    virtual void Record(FGameplayTag Stat, int32 Count = 1) = 0;
    /** Gets better known to somebody by trading with them. */
    virtual void RememberTrade(const FMythicEntityId& Keeper, FMythicFactionId Side) = 0;
    /** Remembers how to make a dish that was found by trying. */
    virtual void LearnRecipe(const UMythicCookingRecipe& Recipe) = 0;
    /** Reports a crime by this participant when what stands at the site belongs to somebody else. */
    void Steal(const FMythicEntityId& Site) const;

    /** Gives access to an open container. A player gets a window and an NPC takes the goods that do most for it. */
    virtual bool Visit(UMythicContainerInventory& Container) = 0;
    /** False when the participant already found it or does not meet its conditions. */
    virtual bool CanDiscover(const FMythicSecretDef& Secret) const = 0;
    virtual void Discover(const FMythicSecretDef& Secret, const FVector& Place) = 0;
    virtual bool CanRide() const = 0;
    virtual bool Ride(FMassEntityHandle Mount, const UMythicNpcKindDefinition& Kind) = 0;
    /** Talks with an NPC. A player gets a dialogue and an NPC hears what the speaker knows. */
    virtual bool TalkTo(const FMythicEntityId& Speaker) = 0;

    virtual void Tell(const FText& News, EMythicNews Manner, const FText& Detail = {}, const FVector* UntilVisit = nullptr) = 0;
    /** Reads something in the world, such as an epitaph. A player sees the words. An NPC takes in Lesson, which says the same. */
    virtual void Read(const FText& Words, const FMythicBelief& Lesson) = 0;
    virtual void Hear(USoundBase& Sound, float Volume = 1.f, float Pitch = 1.f) = 0;
    /** Plays a stroke with what is in the participant's hands. */
    virtual void Swing(float Seconds) = 0;
    /** Shows a cue to everybody near this participant. */
    virtual void Show(FGameplayTag Cue, const FMythicCueParameters& Parameters) = 0;

protected:
    FMythicParticipant(UWorld& InWorld, const FMythicEntityId& InId) : World(InWorld), Id(InId) {}

private:
    UWorld& World;
    FMythicEntityId Id;
};
