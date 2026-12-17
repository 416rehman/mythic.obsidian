#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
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

    /** Reports settled per world clock crime update, at least one. Raise to shorten the wait for standing and guard orders. Lower to spread the work over more updates. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "1"))
    int32 ReportsPerUpdate;

    /** Standing points lost for a disapproved act, at least zero. Raise for a stronger response to minor offenses. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "0"))
    float DisapprovalLoss;

    /** Standing points lost for assault or another condemned act, at least zero. Raise to reach a faction's guard threshold sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "0"))
    float CondemnationLoss;

    /** Standing points lost for murder or another hostile act, at least zero. Raise to increase the cost of escalation. An earlier assault counts toward this total. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "0"))
    float HostileActLoss;

    /** Recent verdicts per debugger list, at least one. Raise for more history. Older entries leave the display without changing reports or standing. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "1"))
    int32 DecisionHistory;

    /** Game seconds before another alarm against the same player in the same faction, at least zero. Raise to space out guard orders or set zero to allow each incident to alert them. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (ClampMin = "0"))
    float GuardDispatchCooldownSeconds;

    /** Active service orders across all players in one server world, at least one. Raise to enlist more players at once or lower to restrict new orders until earlier ones expire. */
    UPROPERTY(Config, EditAnywhere, Category = "Authorizations", meta = (ClampMin = "1"))
    int32 MaxActiveServiceOrders;

    /** Active mission exemptions across all players in one server world, at least one per permitted action and scope. Raise for more simultaneous quests or lower to bound law storage. A quest must fit in full. */
    UPROPERTY(Config, EditAnywhere, Category = "Authorizations", meta = (ClampMin = "1"))
    int32 MaxMissionExemptions;

    /** Standing credit rules granted when a faction confirms a witnessed public defense or civic recognition event inside its jurisdiction. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Faction Law")
    TArray<FMythicFactionRecognitionRule> FactionRecognitionRules;

    /** Enable server-side theft and lockpicking crime reporting on owned containers, stalls, and doors via MythicOwnership. Disable to suppress all property crimes globally. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ownership")
    bool bOwnershipCrimeEnabled = true;

    /** Minimum faction standing in [-100, 100] required before an NPC of that faction agrees to join a player party on recruit request. Raise to require higher faction trust. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Companions", meta = (ClampMin = "-100.0", ClampMax = "100.0"))
    float RecruitStandingThreshold = 70.0f;

    /** Inter-faction diplomacy weights, alliance and hostility score thresholds, boundary hysteresis, and event scan budgets evaluated by World Simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Diplomacy")
    FMythicDiplomacyConfig Diplomacy;

    /** Companion party size ceiling, loyalty departure threshold, rest recovery, and betrayal pressure rules enforced by PartySubsystem. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Companions")
    FMythicCompanionPartyConfig CompanionParty;

    bool CanIssueServiceOrder(int32 Active) const { return Active >= 0 && Active < MaxActiveServiceOrders; }

    bool CanGrantMissionActions(int32 Active, int32 Requested) const {
        return Active >= 0 && Requested >= 0
            && (Requested == 0 || (Active <= MaxMissionExemptions && Requested <= MaxMissionExemptions - Active));
    }

    float BondRegard(const UMythicSocialGraph &Graph, const FMythicSocialEdge &Contact, double Now) const {
        return SocialRegard.FindRef(Contact.Relation) * Graph.StrengthAt(Contact, Now);
    }

    uint32 GetRuleRevision() const { return RuleRevision; }
    virtual void PostReloadConfig(FProperty *PropertyThatWasLoaded) override;
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent &Event) override;
#endif

private:
    // Open incidents compare this alongside their other facts. No rule scan is needed on a repeated hit.
    uint32 RuleRevision = 0;
};
