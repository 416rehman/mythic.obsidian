#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicPeopleTypes.generated.h"

class UMythicContextActionDefinition;

/** One way to address somebody, how they take it, and what they answer. Players and NPCs use the same rows. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicApproach {
    GENERATED_BODY()

    /** The action behind it, with the reply that a player can pick and the range within which NPCs use it. */
    UPROPERTY(EditAnywhere, Category = "Approach")
    TSoftObjectPtr<UMythicContextActionDefinition> Action;

    /** The act that others see and remember. A row under Crimes that covers it makes it a crime, and a row under Record Rules says how right or wrong it is. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (Categories = "LivingWorld.Action"))
    FGameplayTag Act;

    /** How welcome it is, from -1 for a deep insult to 1 for the kindest words. NPCs insult people they dislike and please people they like, the more so the further this is from 0. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "-1", ClampMax = "1"))
    float Pleases = 0.f;

    /** How much it leaves behind, as a share of a full friendship from 0 to 1, or of a full grudge when the words hurt or scare. The same words count again only once they are old news. Raise it to make friends or enemies faster, which also decides who joins a fight and who tells the law about whom. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "0", ClampMax = "1"))
    float Bonds = 0.f;

    /** How much it scares, from 0 to 1. Raise it so that fewer people dare to tell the law about whoever did it. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "0", ClampMax = "1"))
    float Frightens = 0.f;

    /** Share of the strongest fear or grief that it takes away, from 0 to 1. It is offered only for somebody who feels bad. Raise it so that one kind word helps for longer. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "0", ClampMax = "1"))
    float Comforts = 0.f;

    /** Points of standing that a player earns with the side of the listener the first time they say it to them. Zero earns nothing. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "0", ClampMax = "100"))
    float Standing = 0.f;

    /** How ready to fight somebody must be to answer with an attack, from 0 to 1. Raise it to make that rarer. It does nothing for a friendly approach. */
    UPROPERTY(EditAnywhere, Category = "Approach", meta = (ClampMin = "0", ClampMax = "1"))
    float AngerFrom = 1.f;

    /** What somebody answers who has nothing against it. Leave it empty for the greeting of the People settings. */
    UPROPERTY(EditAnywhere, Category = "Approach")
    FText Answer;

    /** What a player hears when an NPC says it to them. */
    UPROPERTY(EditAnywhere, Category = "Approach")
    FText Says;

    /** How much it hurts, from 0 to 1. */
    float FindHarm() const { return FMath::Max3(0.f, Frightens, -Pleases); }
};

/** What people do for and against each other in and after a fight, and what they say about it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPeopleTuning {
    GENERATED_BODY()

    /** Shout for help. Its noise says how far it is heard. Whoever hears it decides for themselves whether to come. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Call;

    /** Tell an officer what they saw. Only NPCs use it, because players report a crime by calling. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Tell;

    /** Stop fighting and ask for mercy. Used by players and NPCs alike. Its range says how far away the winner may stand. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Yield;

    /** Let somebody go who gave up. The winner is remembered as merciful, so more people give up to them later. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Spare;

    /** Take coins from somebody who gave up, and let them go. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Rob;

    /** Pay a witness to keep quiet about a crime. Offered only while the law has not heard of it. The price comes from Hush Share. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Hush;

    /** World seconds that somebody who gave up waits for an answer before they go. Raise it to give the winner longer to decide. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", Units = "Seconds"))
    float HoldSeconds = 0.f;

    /** World seconds after somebody gave up in which a blow that was already on its way is forgiven, from 0 up. Raise it when players who stop at once still count as cruel. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", Units = "Seconds"))
    float GraceSeconds = 0.f;

    /** World seconds after that wait in which nobody on the side of the winner fights them. Raise it to give them longer to get away. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", Units = "Seconds"))
    float TruceSeconds = 0.f;

    /** The mercy that people expect from somebody they know nothing about, from 0 to 1. Raise it so that more people give up to strangers. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", ClampMax = "1"))
    float ExpectedMercy = 0.f;

    /** How far one remembered act of mercy or cruelty moves what people expect, from 0 to 1. Raise it so that a name for mercy or cruelty spreads faster. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", ClampMax = "1"))
    float MercyPerDeed = 0.f;

    /** How much more somebody likes to fight than to care before they strike people who gave up, from 0 to 1. Lower it to make the world crueler. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", ClampMax = "1"))
    float MercilessFrom = 1.f;

    /** Share of the coins that somebody who gave up loses to a winner who takes them, from 0 to 1. Raise it to make robbing pay more. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", ClampMax = "1"))
    float RobShare = 0.f;

    /** How badly the odds have to be against a player before they are offered to give up or to call for help, from 0 for always to 1. Raise it to keep these prompts out of even fights. */
    UPROPERTY(EditAnywhere, Category = "Giving Up", meta = (ClampMin = "0", ClampMax = "1"))
    float HopelessFrom = 0.f;

    /** World seconds after a call for help before the same person calls again. Raise it to keep long fights quieter. */
    UPROPERTY(EditAnywhere, Category = "Calling", meta = (ClampMin = "0", Units = "Seconds"))
    float CallSeconds = 0.f;

    /** Share of the bounty for a crime that a witness wants for their silence, from 0 to 1. Raise it to make silence cost more. */
    UPROPERTY(EditAnywhere, Category = "Silence", meta = (ClampMin = "0", ClampMax = "1"))
    float HushShare = 0.f;

    /** How timid somebody must be to give in to a threat, from 0 to 1. Raise it so that fewer people do. */
    UPROPERTY(EditAnywhere, Category = "Answers", meta = (ClampMin = "0", ClampMax = "1"))
    float CowerFrom = 1.f;

    /** How strict somebody must be to call out for officers over words that the law forbids, from 0 to 1. Raise it so that fewer people do. */
    UPROPERTY(EditAnywhere, Category = "Answers", meta = (ClampMin = "0", ClampMax = "1"))
    float CallFrom = 1.f;

    /** The least fear or grief at which somebody can be comforted. Losing somebody close adds the Loss Grief of the Decision settings. Lower it so that small worries count. */
    UPROPERTY(EditAnywhere, Category = "Answers", meta = (ClampMin = "0"))
    float ComfortFrom = 0.f;

    /** What somebody says to a stranger when they have no news. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Hello;

    /** What somebody says to a friend when they have no news. Players read it when they talk to them or greet them. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Warm;

    /** The answer to somebody they want nothing to do with. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Cold;

    /** The answer of somebody who gives in to a threat. It tells the player that the threat worked. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Afraid;

    /** The answer of somebody who attacks after a threat or an insult. It warns the player before the first blow. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Angry;

    /** What somebody shouts who calls for officers after a threat. It warns the player that others heard it. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Calls;

    /** What somebody says who gives up. It tells the winner that the fight is over and that they decide what happens now. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText GivesUp;

    /** What a player hears from an NPC who lets them go. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText LetsGo;

    /** What a player who gave up hears when the winner does nothing with them until Hold Seconds are over. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Ignores;

    /** The answer of a witness who takes the coins. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Silent;

    /** The answer of a witness who wants no coins. */
    UPROPERTY(EditAnywhere, Category = "Words")
    FText Honest;
};

/** What decides whether somebody tells the law what they saw. Each part is worked out from who they are and whom they serve. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTestimonyTuning {
    GENERATED_BODY()

    /** Standing lost for a crime that counts as wholly wrong, at least 1. Crimes with a smaller loss weigh less. Lower it so that people care more about small crimes. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "1"))
    float WorstLoss = 1.f;

    /** How wrong a crime is to somebody whose own side sees nothing bad in it, as a share from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0", ClampMax = "1"))
    float UnmovedShare = 0.f;

    /** What a wholly wrong act against their own side is worth to somebody who always does their duty. Raise it so that more people tell. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float DutyWeight = 0.f;

    /** What it adds when it was done to themselves or to somebody dear to them. Raise it so that victims are harder to silence. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float CareWeight = 0.f;

    /** What a friendship with the culprit takes away. Raise it so that people cover for their friends more often. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float RegardWeight = 0.f;

    /** What hating the culprit adds. Raise it so that people tell on their enemies for smaller things, and lower it so that threats silence more of them. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float SpiteWeight = 0.f;

    /** How much the good name of somebody with their side counts next to a friendship of their own, from 0 to 1. Lower it so that being popular protects less. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0", ClampMax = "1"))
    float NameShare = 0.f;

    /** What the greatest fear takes away from somebody without any courage. Raise it so that threats silence more people. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float FearWeight = 0.f;

    /** How much a dangerous culprit frightens people whom they never threatened, from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0", ClampMax = "1"))
    float StrangerFear = 0.f;

    /** What the full price of their silence takes away from the greediest person. Raise it so that more people can be bought. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float PaidWeight = 0.f;

    /** The least will to tell with which somebody does tell. Raise it so that more crimes stay hidden. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "0"))
    float LeastWill = 0.f;

    /** How much somebody minds what was done to an ally of their side, next to their own side, from -1 to 1. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "-1", ClampMax = "1"))
    float AlliedShare = 0.f;

    /** The same for a side they are friendly with. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "-1", ClampMax = "1"))
    float FriendlyShare = 0.f;

    /** The same for a side that means nothing to theirs. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "-1", ClampMax = "1"))
    float NeutralShare = 0.f;

    /** The same for a side on bad terms with theirs. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "-1", ClampMax = "1"))
    float UnfriendlyShare = 0.f;

    /** The same for an enemy of their side. Below zero they are glad about it and keep quiet. */
    UPROPERTY(EditAnywhere, Category = "Testimony", meta = (ClampMin = "-1", ClampMax = "1"))
    float HostileShare = 0.f;
};
