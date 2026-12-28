#pragma once

#include "AI/Cognition/CognitiveTypes.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "UObject/Interface.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Ownership/MythicOwnership.h"
#include "MythicWorldActionProvider.generated.h"

class FMythicParticipant;
class UItemDefinition;
struct FMythicCarriedStack;
struct FRewardsToGive;

/** Goods that an action can hand over. */
struct FMythicOfferedGoods {
    const UItemDefinition* Definition;
    /** Chance from zero to one that the user really gets them. */
    float Odds = 1.f;
    int32 Count = 1;
};

/** Goods that an action asks its user to have. It says what they must be, and never where to find them. */
struct FMythicNeededGoods {
    TFunction<bool(const FMythicCarriedStack&)> Fits;
    int32 Count = 1;
    /** True for a tool or a key, which the user still has afterwards. */
    bool bStays = false;
};

/** What a user picks where one action leaves a choice, such as a recipe at a workbench or goods on a stall. */
struct MYTHIC_API FMythicActionChoice {
    FGameplayTag Way;
    /** The kind of goods, where the way alone does not say. */
    FName Goods;

    bool IsValid() const { return Way.IsValid() || !Goods.IsNone(); }
    FString ToString() const;
    bool operator==(const FMythicActionChoice& Other) const { return Way == Other.Way && Goods == Other.Goods; }
};

/**
 * What an action does, as plain facts. An offer cannot be made without them. Each NPC weighs them against the state that it
 * is in, so nothing here says what anybody should want.
 */
struct MYTHIC_API FMythicActionEffect {
    /** The goods that the user can expect. */
    TArray<FMythicOfferedGoods, TInlineAllocator<2>> Goods;
    /** The switch that it moves, which can open a way through. */
    FGuid Moves;
    /** Somebody who is helped by it. */
    FMythicEntityId Helps;
    /** What the user learns by it. Unset when it says nothing about the world. */
    FMythicBelief Lesson;
    /** True when the user hears what somebody knows. */
    bool bTellsNews = false;
    /** True for an action that takes a place for a while, such as a workbench or a guard post. */
    bool bTakesPlace = false;
    /** True for something that any number can do at once, such as telling somebody what happened. */
    bool bForMany = false;
    /** Whose property it takes. Unowned when nobody is wronged. */
    FMythicOwner Wrongs;
    /** The side of somebody dead who is laid to rest by it. */
    FMythicFactionId Buries;
    /** Coins of a bounty that the user is rid of afterwards. */
    int32 Settles = 0;
    /** True for a duty of an officer, such as arresting somebody. */
    bool bUpholds = false;
    /** How much it matters to find out what a noise or a figure in the dark was, from zero to one. */
    float Urgency = 0.f;
    /** Coins that the user gives for it. */
    int32 Pays = 0;
    /** Coins that the user's own gear is worth more afterwards. */
    int32 Mends = 0;
    /** Centimeters per second at which it carries the user from then on. Zero for an action that leaves them on foot. */
    float Carries = 0.f;
    /** World seconds that one go keeps the user busy. */
    float Seconds = 0.f;
    /** World seconds that the user stays beside the subject afterwards, such as a guard who wants an answer. Zero for an act that is over once it is done. */
    float Waits = 0.f;
    /** How often it has to be done before it has its effect, such as the strokes that fell a tree. */
    int32 Rounds = 1;
    /** True for goods that come on another day, such as a harvest. They help nobody who needs them now. */
    bool bLater = false;
    /** True for goods that somebody already put away, so moving them adds nothing to what a settlement has. */
    bool bStored = false;
    /** How much the user wants the subject to know what they saw, from zero to one. */
    float Tells = 0.f;
    /** True when everybody in earshot learns that the user needs help. */
    bool bCalls = false;
    /** Somebody whom it moves in one of the three ways below. */
    FMythicEntityId Toward;
    /** How much it scares them, from zero to one. */
    float Frightens = 0.f;
    /** How welcome it is to them, from -1 for an insult to 1. */
    float Pleases = 0.f;
    /** How much of what weighs on them it takes off, from zero to one. */
    float Comforts = 0.f;
    /** The mercy that somebody who stops fighting can expect, from zero to one. Unset for an act that ends no fight. */
    TOptional<float> Mercy;
    /** True when it lets somebody go who is at the mercy of the user. */
    bool bSpares = false;
    /** Nourishment that the user takes in at once. */
    float Feeds = 0.f;

    /** For an action that leaves its user as they were, such as looking into a pack. */
    static FMythicActionEffect ChangesNothing() { return {}; }
    static FMythicActionEffect Gives(const UItemDefinition* Definition, int32 Count = 1);
    static FMythicActionEffect Gives(const FRewardsToGive& Rewards);
    static FMythicActionEffect Gives(TConstArrayView<FMythicOfferedGoods> Goods);
    /** Goods that the subject yields on another day because of this. */
    static FMythicActionEffect Grows(const FMythicActionEffect& Yield);
    static FMythicActionEffect MovesSwitch(const FGuid& Switch);
    static FMythicActionEffect HelpsEntity(const FMythicEntityId& Entity);
    static FMythicActionEffect TellsNews();
    /** For something that can be read, such as a gravestone or tracks. */
    static FMythicActionEffect Teaches(const FMythicBelief& Lesson);
    static FMythicActionEffect TakesPlace();
    static FMythicActionEffect LaysToRest(FMythicFactionId Side);
    static FMythicActionEffect MendsGear(int32 Coins);
    static FMythicActionEffect CarriesUser(float Speed);
    /** For a look at whatever somebody noticed. */
    static FMythicActionEffect Answers(float Urgency, float Seconds);
    /** For something that somebody says or does to another. */
    static FMythicActionEffect Affects(const FMythicEntityId& Other, float Pleases, float Frightens = 0.f, float Comforts = 0.f);
    FMythicActionEffect& And(const FRewardsToGive& Rewards);
    FMythicActionEffect& Against(const FMythicOwner& Owner);
    FMythicActionEffect& Lasting(float InSeconds, int32 InRounds = 1);
    FMythicActionEffect& For(int32 Coins);

private:
    FMythicActionEffect() = default;
};

/** One thing that a participant can do with a subject now, or the reason why not and what would change that. */
struct MYTHIC_API FMythicWorldActionOffer {
    FMythicWorldActionOffer(UMythicContextActionDefinition& InDefinition, const FMythicActionEffect& InEffect, uint32 InRevision = 0)
        : Definition(&InDefinition), Effect(InEffect), Revision(InRevision) {}

    /** For a reason that no goods can change. */
    FMythicWorldActionOffer& Refuse(FGameplayTag Reason) {
        Refusal = Reason;
        Missing.Reset();
        return *this;
    }

    /**
     * Refuses unless the user carries Count units that fit, and then names what is missing. Use it for everything that the
     * action uses up. A player reads the reason, and an NPC looks for the goods.
     */
    FMythicWorldActionOffer& Require(const FMythicParticipant& User, TFunction<bool(const FMythicCarriedStack&)> Fits, int32 Count,
        FGameplayTag Reason) { return Require(User, {MoveTemp(Fits), Count}, Reason); }
    /** The same for something that the user still has afterwards, such as a tool. */
    FMythicWorldActionOffer& RequireTool(const FMythicParticipant& User, TFunction<bool(const FMythicCarriedStack&)> Fits,
        FGameplayTag Reason) { return Require(User, {MoveTemp(Fits), 1, true}, Reason); }

    bool IsAvailable() const { return !Refusal.IsValid(); }
    bool NeedsOnlyGoods() const { return !Missing.IsEmpty(); }

    UMythicContextActionDefinition* Definition;
    /** Tells apart what one action lets its user choose between. */
    FMythicActionChoice Choice;
    FMythicActionEffect Effect;
    /** Changes with the subject, so a choice made from an older offer is refused. */
    uint32 Revision;
    FGameplayTag Refusal;
    TArray<FMythicNeededGoods, TInlineAllocator<1>> Missing;
    /** Everything it asks for, including what the user already has. */
    TArray<FMythicNeededGoods, TInlineAllocator<1>> Needs;

private:
    FMythicWorldActionOffer& Require(const FMythicParticipant& User, FMythicNeededGoods Need, FGameplayTag Reason);
};

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UMythicWorldActionProvider : public UInterface {
    GENERATED_BODY()
};

/**
 * Answers for what can be done with a kind of subject. It learns who acts only through the participant, so whatever it
 * offers is open to players and NPCs alike. UMythicWorldActions is the only caller.
 */
class MYTHIC_API IMythicWorldActionProvider {
    GENERATED_BODY()

private:
    friend class UMythicWorldActions;

    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const = 0;

    /** The offers behind an action that lets its user choose. A player sees them in a window once the action is under way. */
    virtual void GatherChoices(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const {}

    /** By came across the subject and can see it. */
    virtual void NoteSeen(const FMythicParticipant& By, const FMythicEntityId& Subject) {}

    /** Carries out an offer that was gathered again in the same call. False means that nothing changed. */
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) = 0;
};
