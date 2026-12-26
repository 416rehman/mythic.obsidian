#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "MythicTieRules.generated.h"

/** How many people somebody starts out knowing in one way, and how well. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTieRule {
    GENERATED_BODY()

    /** People everybody has at least, as long as enough of them live around. Raising it leaves fewer NPCs alone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0", ClampMax = "8"))
    int32 Fewest = 0;

    /** People anybody can have at most. Must be at least Fewest. Raising it spreads news, grief and grudges to more NPCs at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0", ClampMax = "8"))
    int32 Most = 0;

    /** Chance from zero to one of each person above Fewest. Raising it brings most NPCs closer to Most. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0", ClampMax = "1"))
    float Chance = 0.f;

    /** Strength of the weakest of these ties, above zero. NPCs help, defend and mourn people by the strength of the tie. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0.05", ClampMax = "1"))
    float Weakest = 0.5f;

    /** Strength of the strongest of these ties, from Weakest to one. Raising it deepens grief at a death and grudges over a wrong. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0.05", ClampMax = "1"))
    float Strongest = 0.5f;

    int32 Roll(FRandomStream& Random) const;
    bool IsValid() const;
};

/** Whom a new resident knows from the start. Named characters can list theirs on their assignment instead. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTieRules {
    GENERATED_BODY()

    /** Relatives in the same home or next door, besides the NPC itself. These ties never fade. Raising Most makes larger families and fewer households. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties")
    FMythicTieRule Household;

    /** People who work in the same place. They tell each other what they hear during the day. Raising Most carries news through a town sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties")
    FMythicTieRule Workmates;

    /** Friends among the neighbours. A friend helps in a fight and mourns a death. Raising Most ties a village closer together. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties")
    FMythicTieRule Friends;

    /** Neighbours who cannot stand each other. Rivals share no news and give no help. Raising Chance makes a place more quarrelsome. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ties")
    FMythicTieRule Rivals;

    /** Names what is wrong with each rule that cannot work. Owner is where a designer finds it. */
    void Validate(const FString& Owner, TArray<FString>& Errors) const;
};

/** Somebody that a named character knows from the start. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAuthoredTie {
    GENERATED_BODY()

    /** The assignment of the other person. The tie goes both ways, so list it on one of the two only. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Ties", meta = (Categories = "Npc.Trait.Assignment"))
    FGameplayTag Person;

    /** What they are to each other. Family ties never fade. Somebody with listed family gets no other relatives. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Ties")
    EMythicSocialRelation Relation = EMythicSocialRelation::Family;

    /** Strength of the tie, above zero and up to one. Raising it deepens grief, help in a fight and the grudge over a wrong. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Ties", meta = (ClampMin = "0.05", ClampMax = "1"))
    float Strength = 1.f;
};
