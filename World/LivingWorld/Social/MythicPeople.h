#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "UObject/Object.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPeople.generated.h"

class UMythicLivingWorldSubsystem;
struct FMassEntityView;
struct FMythicApproach;

/** What somebody has who gave up a fight. */
struct FMythicTruce {
    FMythicEntityId Winner;
    /** The side of the winner. Unset for a player, who speaks only for themself. */
    FMythicFactionId Side;
    /** World time at which it ends. */
    double Until = 0.;
    /** True while they wait for the winner to decide. */
    bool bAtMercy = true;
    /** True after they struck somebody whom they had given up to. It protects nobody then, and they cannot give up to that side again. */
    bool bBroken = false;
};

/** What somebody answers a player who addressed them. */
struct FMythicSaid {
    FText Line;
    /** True when they are done talking. */
    bool bLeaves = false;
};

/**
 * What people can do to each other with words and gestures: greet, insult, threaten, comfort, call for help, tell on somebody, pay
 * for silence, give up, and show mercy or none. Players and NPCs use the same actions. The game thread owns this, and nothing in it is
 * saved, because a fight does not outlast the world it was in. What people remember of it is in their minds.
 */
UCLASS()
class MYTHIC_API UMythicPeople final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    void Initialize(UMythicLivingWorldSubsystem& InLiving);
    void Reset();

    /** Everybody who gave up. Ends what is over at Now. */
    const TMap<FMythicEntityId, FMythicTruce>& ReadTruces(double Now);
    const FMythicTruce* FindTruce(const FMythicEntityId& Who) const { return Truces.Find(Who); }
    /** Everybody who waits for Winner to decide. */
    void VisitAtMercy(const FMythicEntityId& Winner, TFunctionRef<void(const FMythicEntityId& Loser)> Visit) const;
    /** True while Who waits for the winner to decide. */
    bool IsHeld(const FMythicEntityId& Who) const;
    /** True while somebody waits for Winner to decide. */
    bool HasAtMercy(const FMythicEntityId& Winner) const;
    /** A blow ends what two people had agreed on. Striking somebody who gave up is an act of its own. */
    void NoteBlow(const FMythicEntityId& Attacker, const FMythicEntityId& Victim);

    /** The mercy that Who expects from Of, from zero to one. */
    float FindMercy(const FMythicEntityId& Who, const FMythicEntityId& Of, double Now) const;
    /** How frightening everything is that Who remembers Culprit saying to them, from zero to one. */
    float FindThreat(const FMythicEntityId& Who, const FMythicEntityId& Culprit, double Now) const;

    /** What Speaker answered Player last. Each answer is handed out once. */
    TOptional<FMythicSaid> TakeAnswer(const FMythicEntityId& Speaker, const FMythicEntityId& Player);

    /** Something that Doer does to Subject in front of everybody. */
    static void Submit(const FMythicParticipant& Doer, const FMythicEntityId& Subject, FGameplayTag Act,
        EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None);

    /** Whom Id gave up to, and what they would tell the law, for a debugging view. */
    TArray<FString> Describe(const FMythicEntityId& Id, double Now) const;

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    void OfferCall(const FMythicParticipant& User, const FMythicEntityId& Attacker, TArray<FMythicWorldActionOffer>& Offers) const;
    void OfferFight(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;
    void OfferTestimony(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;
    void OfferApproaches(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;

    void GiveUp(FMythicParticipant& User, const FMythicEntityId& Winner);
    bool Release(FMythicParticipant& User, const FMythicEntityId& Loser, bool bRob);
    void Silence(FMythicParticipant& User, const FMythicEntityId& Witness);
    void Approach(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicApproach& Row);
    /** What Subject does about words that hurt. */
    FMythicSaid Resent(const FMythicEntityId& User, const FMythicEntityId& Subject, const FMassEntityView& Body, const FMythicApproach& Row);
    void Shout(const FMythicEntityId& Who) const;
    /** Ends Who's part in a fight with Other. */
    void StopFighting(const FMythicEntityId& Who, const FMythicEntityId& Other, float StandSeconds) const;
    /** Lets somebody move again who waited for an answer. */
    void Free(const FMythicEntityId& Who, FMythicTruce& Truce, double Now) const;
    /** Hands an answer to the talk panel of a player. */
    void Answer(const FMythicEntityId& Speaker, const FMythicEntityId& Listener, FMythicSaid Said);
    /** True when one of the two fights the other or still remembers doing so. */
    bool AreFighting(const FMythicEntityId& First, const FMythicEntityId& Second) const;
    /** The strongest of the feelings that company helps against. Unset for somebody who feels well. */
    TOptional<EMythicPressureChannel> FindWorry(const FMythicEntityId& Id) const;
    /** False for a while after somebody called for help. */
    bool MayCall(const FMythicEntityId& Id) const;
    /** True while Listener still thinks about the last time that Speaker did the same. */
    bool IsRepeat(const FMythicEntityId& Speaker, const FMythicEntityId& Listener, FGameplayTag Act) const;
    /** Lets both of them remember what one did to the other. */
    void Remember(const FMythicEntityId& Doer, const FMythicEntityId& Subject, FGameplayTag Act) const;
    double Now() const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> CallAction;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> TellAction;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> YieldAction;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> SpareAction;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> RobAction;
    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> HushAction;
    /** One for each approach in the settings. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicContextActionDefinition>> Approaches;

    TMap<FMythicEntityId, FMythicTruce> Truces;
    /** World time until which each person who called does not call again. */
    TMap<FMythicEntityId, double> QuietUntil;
    /** The last answer to each player, and who gave it. */
    TMap<FMythicEntityId, TPair<FMythicEntityId, FMythicSaid>> Answers;
};
