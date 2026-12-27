#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Engine/DataAsset.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicReputationTypes.generated.h"

class UMythicContextActionDefinition;
enum class EMythicFactionRelation : uint8;

/** A kind of crime, the acts that it covers, and what it costs. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCrimeDefinition {
    GENERATED_BODY()

    /** The crime that these acts are. Law rules and the journal name it by this tag. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (Categories = "Crime"))
    FGameplayTag Crime;

    /** What a player reads in the journal and hears from a guard, such as Theft. */
    UPROPERTY(EditAnywhere, Category = "Crime")
    FText Name;

    /** Acts that are this crime when no law rule of the faction says otherwise. A tag covers every act below it. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (Categories = "LivingWorld.Action,Trading.Action"))
    FGameplayTagContainer Acts;

    /** Points of standing lost with the faction that judges it, from 0 to 200. Raise it to make people turn against the culprit sooner. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (ClampMin = "0", ClampMax = "200"))
    float StandingLoss = 0.f;

    /** Coins added to the bounty. Raise it for a dearer fine, a harsher answer from guards and stronger bounty hunters. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (ClampMin = "0"))
    int32 Price = 0;

    /** Share of the standing lost that also moves with the faction's friends and enemies, from 0 to 1. Zero keeps it between the culprit and that faction. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (ClampMin = "0", ClampMax = "1"))
    float Spill = 0.f;

    /** Turn on to let the faction that holds the land judge it too, besides the faction that was wronged. Leave it off for a matter between two sides. */
    UPROPERTY(EditAnywhere, Category = "Crime")
    bool bLandJudges = true;

    /** Turn on for a crime against a body. Fighting back, and fighting an enemy of the faction, is then no crime. */
    UPROPERTY(EditAnywhere, Category = "Crime")
    bool bViolent = false;

    /** The news that spreads once the crime is known, so quests and factions can answer it. */
    UPROPERTY(EditAnywhere, Category = "Crime", meta = (Categories = "LivingWorld.Event.Crime"))
    FGameplayTag News;
};

/** How people of a faction act towards somebody they regard in one way. */
UENUM(BlueprintType)
enum class EMythicStance : uint8 { Hostile, Neutral, Friendly };

/** One word for how a faction thinks of somebody, and what changes with it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStandingWord {
    GENERATED_BODY()

    /** Names the word in quests, dialogue and encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (Categories = "Standing"))
    FGameplayTag Word;

    /** What a player reads in the journal and at a merchant, such as Trusted. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing")
    FText Name;

    /** Lowest standing that earns this word, from -100 to 100. The word holds up to where the next one starts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "-100", ClampMax = "100"))
    float From = 0.f;

    /** How people of the faction act. Hostile people attack on sight. Friendly ones greet, help and offer more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing")
    EMythicStance Stance = EMythicStance::Neutral;

    /** What a merchant of the faction asks, as a multiple of the usual price. Lower it below 1 for a discount. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.1"))
    float BuyMultiplier = 1.f;

    /** What a merchant of the faction pays, as a multiple of the usual price. Raise it above 1 to pay friends better. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.1"))
    float SellMultiplier = 1.f;

    /** Turn on to let people of the faction travel with somebody of this standing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing")
    bool bMayRecruit = false;

    /** Largest bounty in coins that the faction forgives when asked. Zero means that nobody forgives anything. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0"))
    int32 Pardons = 0;
};

/** What an officer does about somebody who owes the law an answer. */
UENUM(BlueprintType)
enum class EMythicSanction : uint8 {
    /** Tells them off, and names what they owe. */
    Warn,
    /** Tells them that they are being watched. */
    Watch,
    /** Demands the bounty as a fine. */
    Fine,
    /** Orders them to give themselves up. Whoever ignores it is wanted. */
    Arrest,
    /** Makes them wanted at once. */
    Hunt
};

/** One rung of the ladder that the law climbs. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSanctionRung {
    GENERATED_BODY()

    /** What the officer does on this rung. A hunt means that they attack instead of talking. */
    UPROPERTY(EditAnywhere, Category = "Sanction")
    EMythicSanction Answer = EMythicSanction::Warn;

    /** The act of the officer that others see and remember. */
    UPROPERTY(EditAnywhere, Category = "Sanction", meta = (Categories = "LivingWorld.Action.Law"))
    FGameplayTag Act;

    /** The action that carries it out, with its prompt and its range. A hunt needs none. */
    UPROPERTY(EditAnywhere, Category = "Sanction")
    TSoftObjectPtr<UMythicContextActionDefinition> Action;

    /** The law starts here with a bounty of at least this many coins. The last rung that fits both this and From Offences is where it starts. */
    UPROPERTY(EditAnywhere, Category = "Sanction", meta = (ClampMin = "0"))
    int32 FromBounty = 0;

    /** The law starts here from this many remembered offences on, at least 1. Lower it to be harder on people who do it again. */
    UPROPERTY(EditAnywhere, Category = "Sanction", meta = (ClampMin = "1"))
    int32 FromOffences = 1;

    /** World seconds to answer before the law climbs to the next rung. The officer stays beside them for as long. Raise it to be more patient. */
    UPROPERTY(EditAnywhere, Category = "Sanction", meta = (ClampMin = "0", Units = "Seconds"))
    float Seconds = 0.f;

    /** What the officer says. {Crime} is the latest crime and {Coins} is what is owed. */
    UPROPERTY(EditAnywhere, Category = "Sanction")
    FText Line;
};

/** How the law hears of a crime, how long it looks for somebody, and how a bounty goes away. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicLawTuning {
    GENERATED_BODY()

    /** Centimeters from a prop that belongs to a shop to the stall whose keeper owns it. Raise it when keepers store goods in a back room. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Property", meta = (ClampMin = "0", Units = "cm"))
    float ShopReach = 0.f;

    /** World seconds before a witness with no officer near has told the law. Raise it to give a culprit longer to get away or to silence them. */
    UPROPERTY(EditAnywhere, Category = "Reports", meta = (ClampMin = "0", Units = "Seconds"))
    float ReportSeconds = 0.f;

    /** World seconds before an officer who was called has heard what happened. Lower it to make guards answer faster. */
    UPROPERTY(EditAnywhere, Category = "Reports", meta = (ClampMin = "0", Units = "Seconds"))
    float CallSeconds = 0.f;

    /** World seconds between two looks for witnesses while an attack goes on that nobody has seen yet. Raise it to save time in large fights. */
    UPROPERTY(EditAnywhere, Category = "Reports", meta = (ClampMin = "0", Units = "Seconds"))
    float LookAgainSeconds = 0.f;

    /** How far a witness can call an officer, in centimeters. Raise it to make crimes inside a town harder to hide. */
    UPROPERTY(EditAnywhere, Category = "Reports", meta = (ClampMin = "0", Units = "Centimeters"))
    float CallRange = 0.f;

    /** World seconds in which officers look around once for everybody who is wanted or owes something. Raise it to save time when a world is
     * full of thieves, lower it to make officers notice sooner. */
    UPROPERTY(EditAnywhere, Category = "Wanted", meta = (ClampMin = "0.1", Units = "Seconds"))
    float SeekSeconds = 1.f;

    /** World seconds without being seen by an officer after which somebody wanted is no longer looked for. The bounty stays. */
    UPROPERTY(EditAnywhere, Category = "Wanted", meta = (ClampMin = "0", Units = "Seconds"))
    float WantedSeconds = 0.f;

    /** The crime of somebody who does not answer an officer or strikes at one. Its row under Crimes says what that costs. Leave it empty to charge nothing. */
    UPROPERTY(EditAnywhere, Category = "Wanted", meta = (Categories = "Crime"))
    FGameplayTag ResistCrime;

    /** World seconds in which the law leaves somebody alone who gave themselves up and still owes something. Raise it to leave more time to work it off. */
    UPROPERTY(EditAnywhere, Category = "Settling", meta = (ClampMin = "0", Units = "Seconds"))
    float ParoleSeconds = 0.f;

    /** Share of the bounty that a bribe costs, from 0 to 1. Lower it to make bribing more tempting than paying. */
    UPROPERTY(EditAnywhere, Category = "Settling", meta = (ClampMin = "0", ClampMax = "1"))
    float BribeShare = 0.f;

    /** How greedy an officer must be to take a bribe, from 0 to 1. Anybody else reports the attempt as a crime. */
    UPROPERTY(EditAnywhere, Category = "Settling", meta = (ClampMin = "0", ClampMax = "1"))
    float BribeGreed = 0.f;

    /** Points of standing that asking for a pardon costs. Raise it to make a pardon a favor that people save up for. */
    UPROPERTY(EditAnywhere, Category = "Settling", meta = (ClampMin = "0"))
    float PardonCost = 0.f;

    /** Coins of a bounty that each point of standing earned by a good deed works off. Zero means that only coins and pardons clear it. */
    UPROPERTY(EditAnywhere, Category = "Settling", meta = (ClampMin = "0"))
    float CoinsPerPoint = 0.f;

    /** World seconds after which an offence no longer makes the next one worse. Raise it for a longer memory. */
    UPROPERTY(EditAnywhere, Category = "Memory", meta = (ClampMin = "0", Units = "Seconds"))
    float OffenceSeconds = 0.f;

    /** How many deeds each faction remembers of somebody, newest first, from 1 to 64. The journal lists them. */
    UPROPERTY(EditAnywhere, Category = "Memory", meta = (ClampMin = "1", ClampMax = "64"))
    int32 DeedsKept = 1;

    /** What somebody who owes a bounty can do with an officer of that faction: pay it. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Pay;

    /** Slip the officer a part of it instead. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Bribe;

    /** Give themselves up, with what they stole and the coins they have. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> GiveUp;

    /** Ask to have it forgiven. Only standing that pardons as much makes an officer agree. */
    UPROPERTY(EditAnywhere, Category = "Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> AskPardon;
};

/** How much of what somebody does to one faction is felt by another, by how the two stand. Applied to the share that a crime spills. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStandingSpill {
    GENERATED_BODY()

    /** Share that an ally of the wronged faction feels as well, from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Spill", meta = (ClampMin = "0", ClampMax = "1"))
    float Allied = 0.f;

    /** Share that a friend of the wronged faction feels as well, from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Spill", meta = (ClampMin = "0", ClampMax = "1"))
    float Friendly = 0.f;

    /** Share by which a faction on bad terms with the wronged one is pleased, from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Spill", meta = (ClampMin = "0", ClampMax = "1"))
    float Unfriendly = 0.f;

    /** Share by which an enemy of the wronged faction is pleased, from 0 to 1. */
    UPROPERTY(EditAnywhere, Category = "Spill", meta = (ClampMin = "0", ClampMax = "1"))
    float Hostile = 0.f;

    float ShareFor(EMythicFactionRelation Relation) const;
};

/** Something that somebody did, as one faction knows it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicKnownDeed {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    FGameplayTag Act;

    /** Unset for a good deed. */
    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    FGameplayTag Crime;

    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    float Standing = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    int32 Coins = 0;

    /** World time at which it was done. */
    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    double Time = 0.;

    /** Known to the server only. */
    FGuid Incident;

    bool operator==(const FMythicKnownDeed& Other) const {
        return Act == Other.Act && Crime == Other.Crime && Standing == Other.Standing && Coins == Other.Coins && Time == Other.Time;
    }
};

/** What the officers of a faction are doing about somebody. */
struct FMythicSuspicion {
    /** Crimes that still make the next one worse. */
    int32 Offences = 0;
    double LastOffence = 0.;
    /** The rung of the ladder that was reached. INDEX_NONE before anybody spoke to them. */
    int32 Rung = INDEX_NONE;
    /** True until an officer has answered the latest crime. */
    bool bOpen = false;
    /** World time until which they can answer the last rung. Zero when nothing was asked of them. */
    double AnswerBy = 0.;
    /** World time at which an officer last saw them while they were wanted. */
    double SeenAt = 0.;
    /** World time until which nobody bothers them. */
    double ParoleUntil = 0.;

    /** Everything that ends with the matter. The offences stay. */
    void Close() {
        Rung = INDEX_NONE;
        bOpen = false;
        AnswerBy = SeenAt = 0.;
    }
};

/** What one faction thinks of somebody, and what they owe it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicReputationRow {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    FMythicFactionId Faction;

    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    float Standing = 0.f;

    /** Coins. */
    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    int32 Bounty = 0;

    /** True while officers of the faction are after them. */
    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    bool bWanted = false;

    /** Newest first. */
    UPROPERTY(BlueprintReadOnly, Category = "Reputation")
    TArray<FMythicKnownDeed> Deeds;

    /** Known to the server only. */
    FMythicSuspicion Suspicion;

    bool IsSuspect() const { return bWanted || Bounty > 0 || Suspicion.bOpen || Suspicion.Rung != INDEX_NONE; }
};
