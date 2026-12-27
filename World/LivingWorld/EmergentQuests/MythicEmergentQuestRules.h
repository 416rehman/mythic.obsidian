#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"
#include "MythicEmergentQuestRules.generated.h"

UENUM(BlueprintType)
enum class EMythicQuestTask : uint8 {
    /** Find the person who did it. It ends when they die, whoever kills them. */
    Hunt,
    /** Bring goods to a shop or store of the faction. */
    Bring,
    /** Bring down people of the other side. */
    Defeat
};

/** A quest that a faction asks for when something happens to it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEmergentQuestRule {
    GENERATED_BODY()

    /** Names the quest in saves and in the console. A faction asks for each kind once at a time. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (Categories = "Quest.Emergent"))
    FGameplayTag Kind;

    /** Events that lead to it. A tag also covers the tags below it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (Categories = "LivingWorld,World.Event"))
    FGameplayTagContainer Events;

    /** Least significance of the event, from 0 to 1. Raise it to answer only great events. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ClampMin = "0", ClampMax = "1"))
    float MinSignificance = 0.f;

    /** What has to be done. Hunt needs an event with a known culprit. Defeat needs an event between two factions at war, or attackers on somebody's land. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest")
    EMythicQuestTask Task = EMythicQuestTask::Hunt;

    /** The stores that the goods have to fill. Goods Reserves in Mythic World Simulation says which goods count. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (EditCondition = "Task == EMythicQuestTask::Bring", EditConditionHides))
    EMythicResourceType Goods = EMythicResourceType::Food;

    /** Pieces to bring or people to defeat, from one. Everybody who helps works on the same number. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ClampMin = "1", EditCondition = "Task != EMythicQuestTask::Hunt", EditConditionHides))
    int32 Count = 1;

    /** Lowest stance of the faction toward a player whom it asks. Hostile asks everybody. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest")
    EMythicStance Asks = EMythicStance::Neutral;

    /** Coins that the faction would like to pay, from zero. It never offers more than Reward Share of what it has, and those coins are set aside at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ClampMin = "0"))
    int32 Coins = 0;

    /** What else changes for everybody who helped when it is done. Giver is the faction that asked. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ExcludeBaseStruct))
    TArray<TInstancedStruct<FMythicWorldChange>> OnDone;

    /** World seconds until the faction gives up and takes its coins back, above zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ClampMin = "1", Units = "s"))
    float Seconds = 2880.f;

    /** Centimeters from the place within which players hear of it, from zero. Raise it to reach players farther away. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest", meta = (ClampMin = "0", Units = "cm"))
    float Reach = 30000.f;

    /** The line that players read. It can use {Side}, {Target}, {Count}, {Goods} and {Coins}. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest")
    FText Line;

    /** The line when it is done, with the same words as Line. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest")
    FText DoneLine;

    /** What is wrong with the row, or empty. */
    FString FindMistake() const;
};

/** What makes the quests of all rules harder, dearer or rarer. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEmergentQuestTuning {
    GENERATED_BODY()

    /** Quests that factions ask for by themselves. Add a row to answer another event. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quests", meta = (TitleProperty = "Kind"))
    TArray<FMythicEmergentQuestRule> Rules;

    /** Largest part of its coins, from 0 to 1, that a faction sets aside for one quest. Lower it so that poor factions offer less. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quests", meta = (ClampMin = "0", ClampMax = "1"))
    float RewardShare = 0.25f;

    /** Extra share of Count for each step of danger where it happened, from zero. Raise it for longer work in dangerous places. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quests", meta = (ClampMin = "0"))
    float CountPerDanger = 0.25f;

    const FMythicEmergentQuestRule *Find(const FGameplayTag &Kind) const {
        return Rules.FindByPredicate([&Kind](const auto &Rule) { return Rule.Kind == Kind; });
    }
};

/** One quest that a faction has asked for. Everybody who helps works on the same one, and it is saved with the world. */
struct FMythicQuestOffer {
    struct FHelper {
        FMythicEntityId Who;
        /** Below zero for somebody who has taken more than they brought. */
        int32 Done = 0;
        /** Has their share of the reward. */
        bool bPaid = false;
    };

    FGuid Id;
    FGameplayTag Kind;
    FMythicFactionId Giver;
    /** The person to hunt. */
    FMythicEntityId Target;
    /** The side to defeat. */
    FMythicFactionId TargetSide;
    FVector Place = FVector::ZeroVector;
    int32 Count = 1;
    /** Coins that the giver has set aside. */
    int32 Coins = 0;
    double Until = 0.;
    /** Players who have heard of it. */
    TArray<FMythicEntityId> Told;
    TArray<FHelper> Helpers;

    /** Counts what somebody did for it, or takes it back when below zero. True when the progress changed. */
    bool Credit(const FMythicEntityId &Who, int32 Units);
    int32 CountDone() const;
    /** What this helper gets of the coins. The shares of all helpers add up to exactly the coins. */
    int32 FindShare(int32 Helper) const;
    bool IsDone() const { return CountDone() >= Count; }
};

namespace MythicEmergentQuests {
    /** The rows that an event leads to, in their order. */
    MYTHIC_API TArray<const FMythicEmergentQuestRule *, TInlineAllocator<4>> FindRules(
        const FMythicEmergentQuestTuning &Tuning, const FGameplayTag &Event, float Significance);
    /** Coins that a faction with this much sets aside when it would like to pay that much. */
    MYTHIC_API int32 FindReward(int32 Wanted, int32 Has, float Share);
}
