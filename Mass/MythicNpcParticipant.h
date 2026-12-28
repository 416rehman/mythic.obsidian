#pragma once

#include "Interaction/WorldActions/MythicParticipant.h"
#include "MassEntityView.h"

class UMythicLivingWorldSubsystem;

/** An NPC that uses the world, read from its Mass row and its saved belongings. */
class FMythicNpcParticipant final : public FMythicParticipant {
public:
    /** Null for somebody who is dead, stunned or not in the world. */
    static TUniquePtr<FMythicParticipant> Find(UWorld& World, const FMythicEntityId& Id);

private:
    FMythicNpcParticipant(UMythicLivingWorldSubsystem& InLiving, UWorld& World, const FMythicEntityId& Id);

    virtual FVector GetLocation() const override;
    virtual float GetHealth() const override;
    virtual FMythicFactionId GetFaction() const override;
    virtual bool HasHands() const override;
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
    virtual int32 CountWanted(const UItemDefinition& Goods, int32 Available) const override;
    virtual bool Pay(const UItemDefinition& Coin, int32 Count) override;
    virtual void Earn(UItemDefinition& Coin, int32 Count) override;

    virtual void Learn(const UProficiencyDefinition*, float, const FGameplayTagContainer&) override {}
    virtual void Record(FGameplayTag, int32) override {}
    virtual void RememberTrade(const FMythicEntityId&, FMythicFactionId) override {}
    virtual void LearnRecipe(const UMythicCookingRecipe&) override {}

    virtual bool Visit(UMythicContainerInventory& Container) override;
    /** Whoever lives here can use a hidden lever, but finds nothing that they did not know about. */
    virtual bool CanDiscover(const FMythicSecretDef&) const override { return true; }
    virtual void Discover(const FMythicSecretDef&, const FVector&) override {}
    virtual bool CanRide() const override;
    virtual bool Ride(FMassEntityHandle Mount, const UMythicNpcKindDefinition& Kind) override;
    virtual bool TalkTo(const FMythicEntityId& Speaker) override;

    virtual void Tell(const FText&, EMythicNews, const FText&, const FVector* = nullptr) override {}
    virtual void Read(const FText& Words, const FMythicBelief& Lesson) override;
    virtual void Hear(USoundBase&, float, float) override {}
    virtual void Swing(float Seconds) override;
    virtual void Show(FGameplayTag Cue, const FMythicCueParameters& Parameters) override;

    /** Mass moves rows, so each use finds the row again. */
    FMassEntityView GetRow() const;
    void Take(const UItemDefinition& Goods, int32 Quantity);

    UMythicLivingWorldSubsystem& Living;
};
