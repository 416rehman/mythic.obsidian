#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"
#include "World/LivingWorld/Social/MythicPeopleTypes.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "MythicRelationsAndLawSettings.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFactionRecognitionRule {
    GENERATED_BODY()

    /** Jurisdictional faction tag granted standing credit when Event confirms inside its territory. */
    UPROPERTY(EditAnywhere, Category = "Recognition", meta = (Categories = "Faction"))
    FGameplayTag Faction;

    /** Confirmed LivingWorld.Event tag matched exactly against public defense and recognition incidents. */
    UPROPERTY(EditAnywhere, Category = "Recognition", meta = (Categories = "LivingWorld.Event"))
    FGameplayTag Event;

    /** Standing delta awarded for a witnessed qualifying outcome under this faction's jurisdiction, from -100 to 100. */
    UPROPERTY(EditAnywhere, Category = "Recognition", meta = (ClampMin = "-100.0", ClampMax = "100.0"))
    float StandingDelta = 0.0f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicLockRules {
    GENERATED_BODY()

    /** Chance from 0 to 1 that a try opens a lock when the player's level equals the lock's Pick Level. Raise it to make every lock easier. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locks", meta = (ClampMin = "0", ClampMax = "1"))
    float BaseChance = 0.f;

    /** Added to the chance for each level above the lock, and taken away for each level below it, from 0 to 1. Raise it to make skill matter more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locks", meta = (ClampMin = "0", ClampMax = "1"))
    float ChancePerLevel = 0.f;

    /** Smallest chance a try can have, above 0 and at most 1. Raise it so that patience opens hard locks sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locks", meta = (ClampMin = "0.01", ClampMax = "1"))
    float MinimumChance = 0.f;

    /** Largest chance a try can have, from 0 to 1. Lower it so that even a master fails now and then. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locks", meta = (ClampMin = "0", ClampMax = "1"))
    float MaximumChance = 0.f;

    /** The line a player reads when the lock opens under their hands. */
    UPROPERTY(EditAnywhere, Category = "Locks")
    FText GaveWay;

    /** The line a player reads after a try that did not open the lock. */
    UPROPERTY(EditAnywhere, Category = "Locks")
    FText Held;

    /** The chance of one try by a player who is this many levels above the lock. A player below it has a negative number. */
    float FindChance(int32 LevelsAbove) const {
        return FMath::Clamp(BaseChance + ChancePerLevel * LevelsAbove, MinimumChance, MaximumChance);
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicDiplomacyConfig {
    GENERATED_BODY()

    /** Weight applied to moral ideology distance when scoring pairwise faction diplomacy, zero or higher. Raise to make opposing ideals spark wars sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0"))
    float IdeologyWeight = 1.0f;

    /** Weight applied to mutual trade volume dependency in pairwise faction diplomacy scoring, zero or higher. Raise to bind trading partners closer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0"))
    float DependencyWeight = 0.5f;

    /** Weight applied to recent shared causal fabric events in faction diplomacy scoring, zero or higher. Raise so local clashes or aid sway treaties faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0"))
    float EventWeight = 0.3f;

    /** Diplomacy relationship score above which two factions transition into Allied status. Raise to make formal alliances rarer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    float AllyThreshold = 1.5f;

    /** Diplomacy relationship score above which two factions treat each other as Friendly. Raise for stricter friendship criteria. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    float FriendlyThreshold = 0.5f;

    /** Diplomacy relationship score at or below which factions slip from Neutral into Unfriendly. Lower to preserve neutrality longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    float UnfriendlyThreshold = -0.5f;

    /** Diplomacy relationship score at or below which factions treat each other as Hostile. Lower to make open war harder to trigger. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    float HostileThreshold = -1.5f;

    /** Buffer margin added around diplomacy tier boundaries to prevent treaty state oscillation on borderline pairs, zero or higher. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0"))
    float HysteresisMargin = 0.2f;

    /** Maximum causal fabric events scanned per faction pair during each diplomacy pass, 1 to 50. Raise for fuller history sensitivity or lower to cap tick cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "1", ClampMax = "50"))
    int32 DiplomacyEventScanCap = 10;

    /** What a peaceful shared event counts against a fight of the same significance, 0 to 1. Raise it so that trade and treaties mend
     * relations faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PeacefulEventWeight = 0.5f;

    /** How far one point of favour from a quest, a conversation or another world change moves two factions on the scale of the
     * thresholds above, zero or higher. An insult moves them as far the other way. Raise it so that a single deed can start or end a feud. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "0.0"))
    float FavorWeight = 1.5f;

    /** World seconds until half of a favour or an insult is forgotten, above zero. A day lasts 2,880. Raise it so that factions hold
     * grudges and keep friendships for longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Diplomacy", meta = (ClampMin = "1.0", Units = "s"))
    float FavorHalfLifeSeconds = 8640.0f;

    /** News significance when two factions become allies or enemies, 0 to 1. Raise it to reach more news readers and quests. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "News", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float AllianceOrWarNews = 0.9f;

    /** News significance when two factions become friendly or unfriendly, 0 to 1. Lower it to keep small shifts out of the news. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "News", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MildShiftNews = 0.6f;

    /** News significance when two factions return to neutral, 0 to 1. Lower it to keep the end of a quarrel out of the news. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "News", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float NeutralNews = 0.4f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCompanionPartyConfig {
    GENERATED_BODY()

    /** Companion loyalty score [0, 1] below which a companion voluntarily departs the party. Raise for more demanding companions or lower for greater tolerance. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float LoyaltyDepartureThreshold = 0.15f;

    /** Accumulated betrayal pressure at or above which an alienated companion turns against the player, 0.5 to 20. Raise to forgive more offenses before mutiny. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "0.5", ClampMax = "20.0"))
    float BetrayalPressureThreshold = 5.0f;

    /** Companion loyalty restored per party member each campsite or world rest phase, 0 to 1. Raise for faster campfire bonding. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CompanionRestLoyaltyRecovery = 0.02f;

    /** Companion betrayal pressure cooled off per rest phase, 0 to 20. Raise to let peaceful rests smooth over earlier mistakes sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "0.0", ClampMax = "20.0"))
    float CompanionRestBetrayalDecay = 0.1f;

    /** Negative loyalty change below which a player act accrues companion betrayal pressure, -1 to 0. Less negative catches smaller slights; more negative ignores minor dips. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "-1.0", ClampMax = "0.0"))
    float CompanionBetrayalTriggerDelta = -0.1f;

    /** Betrayal pressure added per unit of negative loyalty delta from an objectionable player action, 0 to 20. Raise to escalate serious betrayals faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Party", meta = (ClampMin = "0.0", ClampMax = "20.0"))
    float CompanionBetrayalPressureMultiplier = 2.0f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWitnessCategoryMoralOffset {
    GENERATED_BODY()

    /** LivingWorld action category that triggers this moral shift for witnesses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness")
    EMythicActionCategory Category = EMythicActionCategory::Melee;

    /** Moral axis adjusted when a bystander witnesses an action in Category. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness")
    EMythicMoralAxis Axis = EMythicMoralAxis::Violence;

    /** Signed shift added to the action's moral signature axis before evaluating faction severity, from -2 to 2. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness", meta = (ClampMin = "-2.0", ClampMax = "2.0"))
    float Offset = 0.0f;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Relations and Law"))
class MYTHIC_API UMythicRelationsAndLawSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicRelationsAndLawSettings &Get() { return *GetDefault<UMythicRelationsAndLawSettings>(); }
    virtual FName GetCategoryName() const override { return FName("Game"); }

    /** Directed kind rules. Add an exact pair for a narrower response or use a parent to cover its descendants. The deepest combined match wins. Ties are invalid. */
    UPROPERTY(Config, EditAnywhere, Category = "Kind Relations", meta = (TitleProperty = "{Observer} to {Target}"))
    TArray<FMythicKindRule> KindRules;

    /** Regard per point of current social bond, from -1 (hostile) to 1 (trusting). Zero makes this relation neutral in encounters. */
    UPROPERTY(Config, EditAnywhere, Category = "Kind Relations")
    TMap<EMythicSocialRelation, float> SocialRegard;

    /** Ordered verdicts for each faction and action. The first matching row wins within each authority. Move specific permissions above general crimes to exempt those acts from charges. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (TitleProperty = "Action"))
    TArray<FMythicFactionLawRule> FactionLawRules;

    /** Moral signature offsets applied by witnesses per action category before scoring faction disapproval or crime severity. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Witness", meta = (TitleProperty = "Category"))
    TArray<FMythicWitnessCategoryMoralOffset> WitnessActionCategoryOffsets;

    /** Game seconds after the last attack on a resident, at least zero. Raise to give players longer to defend that town. Scripted threats last until resolved. */
    UPROPERTY(Config, EditAnywhere, Category = "Public Defense", meta = (ClampMin = "0"))
    float PublicThreatSeconds;

    /** Number of recent public defense decisions to display in the debugger, at least one. Higher values retain more history without changing standing or pending claims. */
    UPROPERTY(Config, EditAnywhere, Category = "Public Defense", meta = (ClampMin = "1"))
    int32 PublicDefenseHistory;

    /** Recent verdicts per debugger list, at least one. Raise for more history. Older entries leave the display without changing reports or standing. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "1"))
    int32 DecisionHistory;

    /** Every kind of crime, with its price. An act is the crime whose row names it most closely, unless a law rule says otherwise. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (TitleProperty = "Crime"))
    TArray<FMythicCrimeDefinition> Crimes;

    /** What officers do about somebody who broke the law, from the mildest answer to the hardest. The law climbs one rung each time its answer is ignored. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (TitleProperty = "Answer"))
    TArray<FMythicSanctionRung> Sanctions;

    /** How news of a crime reaches the law, how long somebody is wanted, and how a bounty is settled. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law")
    FMythicLawTuning Law;

    /** The words for how a faction thinks of somebody, from the lowest standing to the highest. */
    UPROPERTY(Config, EditAnywhere, Category = "Standing", meta = (TitleProperty = "Word"))
    TArray<FMythicStandingWord> StandingWords;

    /** What the journal calls each deed that is not a crime, such as a finished contract. A tag also names every act below it. An act without a name is not listed. */
    UPROPERTY(Config, EditAnywhere, Category = "Standing", meta = (ForceInlineRow, Categories = "LivingWorld"))
    TMap<FGameplayTag, FText> DeedNames;

    /** What players read about a deed. Empty for an act without a name. */
    FText NameDeed(const FMythicKnownDeed &Deed) const;
    /** The least standing at which somebody of a faction joins a party. Null when no word allows it. */
    const FMythicStandingWord *FindRecruitWord() const;

    /** Highest standing that somebody can have with a faction, in points. The lowest is the same below zero. */
    UPROPERTY(Config, EditAnywhere, Category = "Standing", meta = (ClampMin = "1"))
    float StandingLimit = 100.f;

    /** How friends and enemies of a faction take what somebody did to it. */
    UPROPERTY(Config, EditAnywhere, Category = "Standing")
    FMythicStandingSpill StandingSpill;

    /** Standing credit rules granted when a faction confirms a witnessed public defense or civic recognition event inside its jurisdiction. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Faction Law")
    TArray<FMythicFactionRecognitionRule> FactionRecognitionRules;

    /** Enable server-side theft and lockpicking crime reporting on owned containers, stalls, and doors via MythicOwnership. Disable to suppress all property crimes globally. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ownership")
    bool bOwnershipCrimeEnabled = true;

    /** How likely a player is to pick a lock, and what they read afterwards. Applies to every Mythic Switch with a Pick Action. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ownership")
    FMythicLockRules Locks;

    /** Everything that people can say to each other, from a greeting to a threat. Players find the rows in the talk panel in this order, and NPCs use them on anybody. */
    UPROPERTY(Config, EditAnywhere, Category = "People", meta = (TitleProperty = "Act"))
    TArray<FMythicApproach> Approaches;

    /** How people call for help, give up, show mercy and buy silence, and what they say while they do it. */
    UPROPERTY(Config, EditAnywhere, Category = "People")
    FMythicPeopleTuning People;

    /** What makes somebody tell the law what they saw, or keep it to themselves. */
    UPROPERTY(Config, EditAnywhere, Category = "People")
    FMythicTestimonyTuning Testimony;

    /** Inter-faction diplomacy weights, alliance and hostility score thresholds, boundary hysteresis, and event scan budgets evaluated by World Simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    FMythicDiplomacyConfig Diplomacy;

    /** Loyalty, rest and betrayal thresholds for each companion. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Companions")
    FMythicCompanionPartyConfig CompanionParty;

    float BondRegard(const UMythicSocialGraph &Graph, const FMythicSocialEdge &Contact, double Now) const {
        return SocialRegard.FindRef(Contact.Relation) * Graph.StrengthAt(Contact, Now);
    }

    /** The crime that an act is by default. Null for an act that nobody forbids. */
    const FMythicCrimeDefinition *FindCrimeFor(FGameplayTag Act) const;
    const FMythicCrimeDefinition *FindCrime(FGameplayTag Crime) const;
    /** The words behind an act. Null for an act without any. */
    const FMythicApproach *FindApproach(FGameplayTag Act) const;

    /** The word for a standing. The lowest word also covers everything below it. */
    const FMythicStandingWord &GetWord(float Standing) const;
    const FMythicStandingWord *FindWord(FGameplayTag Word) const;
    /** How a standing weighs in an encounter: -1 for every hostile word, 1 for every friendly one, and in between for the rest. */
    float FindRegard(float Standing) const;

    /** Every mistake in the crimes, words, sanctions and approaches, each naming the row to fix. */
    TArray<FText> FindMistakes() const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
