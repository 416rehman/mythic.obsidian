#pragma once

#include "Interaction/WorldActions/MythicParticipant.h"

class AMythicPlayerController;
class AMythicPlayerState;
class APawn;

/** A player who uses the world. It lives for one call, while its character is up. */
class FMythicPlayerParticipant final : public FMythicParticipant {
public:
    /** Null for a player who is down, dead or without a character. */
    static TUniquePtr<FMythicParticipant> Find(UWorld& World, const FMythicEntityId& Id);

private:
    FMythicPlayerParticipant(UWorld& World, const FMythicEntityId& Id, AMythicPlayerController& InPlayer, AMythicPlayerState& InState, APawn& InBody);

    virtual FVector GetLocation() const override;
    virtual float GetHealth() const override;
    virtual FMythicFactionId GetFaction() const override;
    virtual bool HasHands() const override { return true; }
    virtual int32 GetLevel(const UProficiencyDefinition* Skill) const override;
    virtual int32 GetCombatLevel() const override;
    virtual FGameplayTagContainer GetTraits() const override;
    virtual float GetStanding(FMythicFactionId Side) const override;

    virtual void VisitCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Visit) const override;
    virtual bool Consume(const FMythicCarriedStack& Stack, int32 Count) override;
    virtual bool Spend(TFunctionRef<bool(TConstArrayView<UMythicItemInstance*>, TArray<FMythicSpentItem>&)> Choose) override;
    virtual void WearOut(const FMythicCarriedStack& Tool, int32 Points) override;
    virtual AActor& GetItemOwner() const override;
    virtual int32 Keep(UMythicItemInstance& Item, bool bWhole = false) override;
    virtual void Receive(const FRewardsToGive& Rewards) override;
    virtual void Accept(UMythicItemInstance& Item) override;
    virtual UMythicItemInstance* GiveUp(const FMythicCarriedStack& Stack, int32 Count) override;
    virtual void Mend(const FMythicCarriedStack& Gear, int32 Points) override;

    virtual bool HasRoom(const UItemDefinition& Goods) const override;
    /** One, because a player says in the window how many they want. */
    virtual int32 CountWanted(const UItemDefinition&, int32) const override { return 1; }
    virtual bool Pay(const UItemDefinition& Coin, int32 Count) override;
    virtual void Earn(UItemDefinition& Coin, int32 Count) override;

    virtual void Learn(const UProficiencyDefinition* Skill, float Experience, const FGameplayTagContainer& Work) override;
    virtual void Record(FGameplayTag Stat, int32 Count) override;
    virtual void RememberTrade(const FMythicEntityId& Keeper, FMythicFactionId Side) override;
    virtual void LearnRecipe(const UMythicCookingRecipe& Recipe) override;

    virtual bool Visit(UMythicContainerInventory& Container) override;
    virtual bool CanDiscover(const FMythicSecretDef& Secret) const override;
    virtual void Discover(const FMythicSecretDef& Secret, const FVector& Place) override;
    virtual bool CanRide() const override;
    virtual bool Ride(FMassEntityHandle Mount, const UMythicNpcKindDefinition& Kind) override;
    virtual bool TalkTo(const FMythicEntityId& Speaker) override;

    virtual void Tell(const FText& News, EMythicNews Manner, const FText& Detail, const FVector* UntilVisit = nullptr) override;
    virtual void Read(const FText& Words, const FMythicBelief& Lesson) override;
    virtual void Hear(USoundBase& Sound, float Volume, float Pitch) override;
    virtual void Swing(float) override {}
    virtual void Show(FGameplayTag Cue, const FMythicCueParameters& Parameters) override;

    /** The item behind a stack that VisitCarried reported. */
    UMythicItemInstance* FindItem(int32 Index) const;
    /** Null when the stack changed since, holds fewer than Count or takes part in a trade. */
    UMythicItemInstance* FindItem(const FMythicCarriedStack& Stack, int32 Count) const;

    AMythicPlayerController& Player;
    AMythicPlayerState& State;
    APawn& Body;
};
