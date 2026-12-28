#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPtr.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicDecisionSettings.generated.h"


USTRUCT()
struct FMythicDecisionUtility {
    GENERATED_BODY()

    /** Minimum NPCs per parallel scoring task, at least one. Raise to keep small groups on the game thread or lower to split crowds sooner. */
    UPROPERTY(EditAnywhere, Category = "Batch", meta = (ClampMin = "1"))
    int32 MinParallelDecisions = 0;

    /** Maximum world seconds per intention, zero or more. Raise to commit longer or lower to reconsider goals sooner. */
    UPROPERTY(EditAnywhere, Category = "Commitment", meta = (ClampMin = "0"))
    float IntentionSeconds = 0;

    /** Highest routine utility, from 0 to 1. Raise to let trade-offs favour rallying, reporting and exploiting or lower to favour urgent responses. */
    UPROPERTY(EditAnywhere, Category = "Commitment", meta = (ClampMin = "0", ClampMax = "1"))
    float RoutineCeiling = 0;

    /** Utility retained during despair except for rest and flight, from 0 to 1. Raise for more resolve or lower to retreat more readily. */
    UPROPERTY(EditAnywhere, Category = "Commitment", meta = (ClampMin = "0", ClampMax = "1"))
    float DespairScale = 0;

    /** Threat pressure above which fear shows, zero or higher. Raise to tolerate more threats or lower to show fear earlier. */
    UPROPERTY(EditAnywhere, Category = "Emotions", meta = (ClampMin = "0"))
    float FearThreshold = 0;

    /** Grief pressure above which grief shows, zero or higher. Raise for rarer grief or lower for earlier grief. */
    UPROPERTY(EditAnywhere, Category = "Emotions", meta = (ClampMin = "0"))
    float GriefThreshold = 0;

    /** Total pressure below which rest and company bring joy, zero or higher. Raise for more joy or lower to require calmer conditions. */
    UPROPERTY(EditAnywhere, Category = "Emotions", meta = (ClampMin = "0"))
    float JoyThreshold = 0;

    /** Initial relevance points per local event, zero or higher. Raise to notice more events or lower to rely on personality. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float BaseRelevance = 0;

    /** Relevance per point of fighting preference for combat, zero or higher. Raise to remember more fights or lower to ignore them. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float FightRelevance = 0;

    /** Relevance per point of enforcement preference for crime, zero or higher. Raise to notice more crimes or lower to overlook them. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float EnforceRelevance = 0;

    /** Relevance per point of reporting preference for crime, zero or higher. Raise to remember more offences or lower to overlook them. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float ReportRelevance = 0;

    /** Relevance per point of rallying preference for social events, zero or higher. Raise to remember more gatherings or lower to ignore them. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float RallyRelevance = 0;

    /** Relevance per point of tending preference for social events, zero or higher. Raise to remember more interaction or lower to ignore it. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float TendRelevance = 0;

    /** World seconds after which news alarms people half as much, above zero. They can remember it for far longer. Raise it to keep a town on edge for longer after an attack. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "1", Units = "s"))
    float AlarmHalfLifeSeconds = 1.f;

    /** Minimum relevance points for a local belief, zero or higher. Raise for more selective memories or lower for broader recall. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float MinRelevance = 0;

    /** Initial belief confidence floor, from 0 to 1. Raise to retain weaker observations or lower to forget them sooner. */
    UPROPERTY(EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0", ClampMax = "1"))
    float MinConfidence = 0;

    /** Baseline flight weight, zero or higher. Raise to prioritise survival sooner or lower to rely on temperament. */
    UPROPERTY(EditAnywhere, Category = "Survival", meta = (ClampMin = "0"))
    float SurvivalBias = 0;

    /** Utility per weighted squared threat, zero or higher. Raise for earlier retreat or lower to favour other goals. */
    UPROPERTY(EditAnywhere, Category = "Survival", meta = (ClampMin = "0"))
    float SurvivalScale = 0;

    /** Home defense radius in cells on each axis, zero or more. Raise to defend farther away or lower to stay near home. */
    UPROPERTY(EditAnywhere, Category = "Defense", meta = (ClampMin = "0"))
    int32 DefenseRadius = 0;

    /** Home defense points per nearby belief confidence, zero or higher. Raise to respond to weaker reports or lower to require more evidence. */
    UPROPERTY(EditAnywhere, Category = "Defense", meta = (ClampMin = "0"))
    float DefenseConfidence = 0;

    /** Defense weight per point of rallying preference, zero or higher. Raise to defend allies more often or lower to favour personal safety. */
    UPROPERTY(EditAnywhere, Category = "Defense", meta = (ClampMin = "0"))
    float DefenseLoyalty = 0;

    /** Utility per weighted home threat, zero or higher. Raise to defend more often or lower to favour other goals. */
    UPROPERTY(EditAnywhere, Category = "Defense", meta = (ClampMin = "0"))
    float DefenseScale = 0;

    /** Revenge weight per point of wrath, zero or higher. Raise to seek revenge more often or lower to resist anger. */
    UPROPERTY(EditAnywhere, Category = "Revenge", meta = (ClampMin = "0"))
    float WrathWeight = 0;

    /** Revenge weight per point of grief, zero or higher. It counts only while the deed is fresh and the NPC knows who did it. Raise to seek revenge after a loss or lower to resist it. */
    UPROPERTY(EditAnywhere, Category = "Revenge", meta = (ClampMin = "0"))
    float GriefWeight = 0;

    /** Utility per weighted grievance, zero or higher. Raise to seek vengeance or lower to favour other goals. */
    UPROPERTY(EditAnywhere, Category = "Revenge", meta = (ClampMin = "0"))
    float RevengeScale = 0;

    /** Patrol utility per enforcement weight, zero or higher. Raise to patrol more often or lower to favour other duties. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float PatrolScale = 0;

    /** Trade utility per safe opportunity, zero or higher. Raise to trade more often or lower to favour other goals. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float TradeScale = 0;

    /** Social utility per point of tending and rallying preference, zero or higher. Raise to seek company or lower to favour solitude. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float SocialScale = 0;

    /** Rest utility during scheduled rest, zero or higher. Raise to prioritise rest or lower to accept interruptions. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float RestScheduled = 0;

    /** Rest utility outside scheduled rest, zero or higher. Raise for more breaks or lower to stay active. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float RestIdle = 0;

    /** Belief confidence above which an opportunity counts, from 0 to 1. Raise to trust fewer reports or lower to act on rumours. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0", ClampMax = "1"))
    float OpportunityThreshold = 0;

    /** Extra exploit multiplier per trusted belief, zero or higher. Raise to act on reports more readily or lower to limit their influence. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float OpportunityScale = 0;

    /** Utility per point of exploitation preference, zero or higher. Raise to favour seizing opportunities or lower to rely on desire. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float ExploitWeight = 0;

    /** Exploit utility per point of desire pressure, zero or higher. Raise to act on cravings or lower to resist them. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float DesireWeight = 0;

    /** Schedule utility during work, zero or higher. Raise for more reliable shifts or lower to accept interruptions. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float WorkScheduled = 0;

    /** Schedule utility outside work, zero or higher. Raise to keep to routine or lower to favour leisure. */
    UPROPERTY(EditAnywhere, Category = "Routine", meta = (ClampMin = "0"))
    float WorkIdle = 0;

    /** A depleted NPC can buckle under a lighter blow. Players always use the incoming force band. */
    bool BucklesOnBreak(bool bNPC, bool bExhausted, float Force, float Threshold, float HeavyBand) const {
        return (bNPC && bExhausted) || Force >= Threshold * HeavyBand;
    }

};

USTRUCT()
struct FMythicEngagementLimits {
    GENERATED_BODY()

    /** Simultaneous close strikes facing a target, zero or more. Raise to allow more frontal pressure and attack montages. */
    UPROPERTY(EditAnywhere, Category = "Combat", meta = (ClampMin = "0"))
    int32 Melee = 0;

    /** Simultaneous ranged strikes against a target, zero or more. Raise to allow denser volleys and more projectile work. */
    UPROPERTY(EditAnywhere, Category = "Combat", meta = (ClampMin = "0"))
    int32 Ranged = 0;

    /** Simultaneous close strikes behind a target, zero or more. Raise to let more attackers exploit a flank at once. */
    UPROPERTY(EditAnywhere, Category = "Combat", meta = (ClampMin = "0"))
    int32 Flank = 0;
};

/** How NPCs come to feel something, how long it lasts and what they do when it gets too much. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPressureTuning {
    GENERATED_BODY()

    /** Fraction of DespairThreshold below which total pressure must fall before a despaired NPC recovers, from zero to one. Lower widens hysteresis so despaired NPCs stay broken longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DespairRecoveryFraction = 0.f;

    /** Base severity multiplier applied to witnessed Disapprove events before channel routing, zero or more. Raise to make minor offenses push NPCs faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float DisapproveSeverityScale = 0.f;

    /** Base severity multiplier applied to witnessed Condemn events before channel routing, zero or more. Raise to heighten pressure spikes from condemned acts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float CondemnSeverityScale = 0.f;

    /** Base severity multiplier applied to witnessed Hostile events before channel routing, zero or more. Raise to amplify pressure from hostile actions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float HostileSeverityScale = 0.f;

    /** Share of Combat severity added to Wrath alongside full Threat gain, zero or more. Raise to provoke angry retaliation from combat witnesses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float CombatWrathScale = 0.f;

    /** Multiplier on Death severity added to Grief, zero or more. Raise to deepen bereavement pressure when nearby deaths are witnessed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float DeathGriefScale = 0.f;

    /** Multiplier on Magic severity added to Threat, zero or more. Raise to make NPCs more fearful of witnessed sorcery. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float MagicThreatScale = 0.f;

    /** Multiplier on Environment severity added to Threat, zero or more. Raise to make hazards drive stronger flight or alarm. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float EnvironmentThreatScale = 0.f;

    /** Fallback multiplier on uncategorized event severity added to Threat, zero or more. Raise to heighten reactions to miscellaneous alarms. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0"))
    float DefaultThreatScale = 0.f;

    /** Fraction of the peak pressure channel retained after venting triggers, from zero to one. Lower drains vented emotion faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PostVentRetainFraction = 0.f;

    /** Grief over the death of somebody dear, above zero. The strength of the tie and the regard for that kind of tie scale it, so a cousin is mourned less than a wife. Above Grief Threshold people show it. Raise it so that deaths weigh on more people for longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.1"))
    float LossGrief = 1.f;

    /** Share of their grief that people keep after they stood at the grave, from zero to one. Lower it so that a visit helps more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float GraveGriefShare = 1.f;

    /** World seconds in which each feeling loses half its strength. Every feeling needs a row above zero. Raise a value for a feeling that stays with people for longer, such as grief that lasts for days. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "1"))
    TMap<EMythicPressureChannel, float> HalfLifeSeconds;

    /** Strength below which a feeling is gone, above zero. Raise it so that people get over things sooner and fewer rows are saved. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pressure", meta = (ClampMin = "0.001"))
    float LeastFeeling = 0.001f;

    /** Whether all feelings together break somebody. Whoever is broken recovers only well below the threshold. */
    bool IsDespair(float Total, float Threshold, bool bWas) const { return Total >= Threshold * (bWas ? DespairRecoveryFraction : 1.f); }
};

/** How NPCs act on strong feelings and on pain: when they give in to a feeling, when they despair and when a wound shows. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcBehaviorConfig {
    GENERATED_BODY()

    /** Pressure level above which an NPC vents through personality-driven actions, 0.1 to 10. Lower makes NPCs more reactive while higher delays behavioral outbursts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0.1", ClampMax = "10.0"))
    float VentThreshold = 1.0f;

    /** Total accumulated pressure across all channels that triggers Despair state, 1 to 50. Lower induces despair sooner while higher increases resilience before collapse. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "1.0", ClampMax = "50.0"))
    float DespairThreshold = 8.0f;

    /** Share of what it takes to stagger somebody that the bravest shrug off in one blow, from 0 to 1. Others shrug off less, and the timid nothing. Raise it so that brave fighters flinch less often. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SteadyShare = 0.f;

    /** Share of full health that one blow must take before the most timid person cries out, from 0 to 1. Braver people take more, and the bravest never cry out. Whoever hears the cry may come. Lower it for louder fights. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CryShare = 1.f;

    /** Share of full health that somebody loses before they think again about fighting on, above 0 to 1. Lower it so that they call for help or give up sooner after a wound, at the price of more decisions in large fights. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0.05", ClampMax = "1.0"))
    float WoundShare = 1.f;
};

/** Decision timing and the utility margin for changing course on scheduled NPCs. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcCognitionConfig {
    GENERATED_BODY()

    /** Shortest decision interval in world seconds, 0.1 to 5. Raise to reduce work or lower for faster reactions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cognitive", meta = (ClampMin = "0.1", ClampMax = "5.0", Units = "s"))
    float CognitiveThinkIntervalMin = 0.5f;

    /** Longest decision interval in world seconds, 0.5 to 10. Widen the range above the minimum to spread decisions across frames. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cognitive", meta = (ClampMin = "0.5", ClampMax = "10.0", Units = "s"))
    float CognitiveThinkIntervalMax = 2.0f;

    /** Utility margin a rival desire must beat to override the active intention, 0 to 1. Raise for steadier focus or lower so NPCs pivot more often. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cognitive", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DesireHysteresis = 0.2f;
};

/** Daily town schedule hour boundaries, per-NPC stagger window, and off-screen resident travel speed. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcScheduleConfig {
    GENERATED_BODY()

    /** Game hour from 0 to 24 when residents wake from rest and travel to morning posts. Must stay ascending relative to later schedule bounds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleDayStartHour = 6.0f;

    /** Game hour from 0 to 24 when residents begin daily work duties. Keep above ScheduleDayStartHour to preserve morning commute travel. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleWorkStartHour = 8.0f;

    /** Game hour from 0 to 24 when residents wrap up work and travel toward evening gathering spots. Keep below ScheduleSocialStartHour. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleWorkEndHour = 14.0f;

    /** Game hour from 0 to 24 when residents enter social evening routines. Keep between work end and social end hours. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleSocialStartHour = 15.0f;

    /** Game hour from 0 to 24 when evening social routines end and residents head home. Keep below ScheduleDayEndHour for commute time. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleSocialEndHour = 18.0f;

    /** Game hour from 0 to 24 when residents enter night rest until next dawn. Lower for shorter townsfolk days or raise to keep streets active later. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "24.0"))
    float ScheduleDayEndHour = 19.0f;

    /** Deterministic per-NPC schedule offset range in hours plus or minus, 0 to 6. Raise for staggered organic commutes or set 0 for synchronized shifts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0.0", ClampMax = "6.0"))
    float ScheduleStaggerHours = 2.0f;

    /** Fractional walk speed variance seeded per resident name, 0 to 1. Raise to spread individual transit speeds or set 0 for uniform cadence. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schedule", meta = (ClampMin = "0", ClampMax = "1"))
    float ResidentWalkSpeedVariance = 0.1f;
};

USTRUCT()
struct FMythicErrandTuning {
    GENERATED_BODY()

    /** Microseconds in which all NPCs together may look for something to do in one frame. The time that fights take in a frame comes off it, and
     * searches wait for one frame at most when nothing is left. A search that needs longer goes on in the next frame, so a slow machine spreads
     * searches over more frames instead of stalling. Raise it to let crowds react sooner or lower it to save time on the game thread. */
    UPROPERTY(EditAnywhere, Category = "Search", meta = (ClampMin = "0", Units = "us"))
    int32 SearchMicroseconds = 0;

    /** World seconds before an NPC that found nothing looks again. Raise it to save time or lower it for more attentive NPCs. */
    UPROPERTY(EditAnywhere, Category = "Search", meta = (ClampMin = "0", Units = "s"))
    float SearchSeconds = 0.f;

    /** World seconds that an NPC leaves alone what refused it or could not be reached. Raise it to stop repeated tries at a locked chest. */
    UPROPERTY(EditAnywhere, Category = "Search", meta = (ClampMin = "0", Units = "s"))
    float AvoidSeconds = 0.f;

    /** What a thing must be worth before anybody sets out for it, from 0 to 1. Raise it to keep NPCs from walking off for trifles. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float MinUtility = 0.f;

    /** Centimeters around an NPC in which it knows the trees, workbenches and stores of its own side without seeing them. Raise it to let
     * residents work farther from home. Goods on the ground, bodies and other people always have to be in sight. */
    UPROPERTY(EditAnywhere, Category = "Search", meta = (ClampMin = "0", Units = "cm"))
    float FamiliarRange = 0.f;

    /** How many errands an NPC thinks ahead, at least one. With two it fetches an axe to fell a tree, with three it first makes that axe. Raise
     * it for longer plans, which cost more time on the game thread. */
    UPROPERTY(EditAnywhere, Category = "Plan", meta = (ClampMin = "1"))
    int32 MaxSteps = 1;

    /** How much of a goal's worth is left for each errand that has to come first, from 0 to 1. Lower it to make NPCs prefer what they can do at once. */
    UPROPERTY(EditAnywhere, Category = "Plan", meta = (ClampMin = "0", ClampMax = "1"))
    float StepShare = 0.f;

    /** How much of a goal's worth is left for each part that nothing around yields, from 0 to 1. People collect the parts they can find and
     * keep them for the day the others turn up. Raise it for more hopeful collectors. At 0 nobody starts what they cannot finish. */
    UPROPERTY(EditAnywhere, Category = "Plan", meta = (ClampMin = "0", ClampMax = "1"))
    float UnknownShare = 0.f;

    /** Seconds that a ride has to save before an NPC goes to a free mount first, from zero. Raise it to see fewer riders on short trips. */
    UPROPERTY(EditAnywhere, Category = "Plan", meta = (ClampMin = "0", Units = "s"))
    float RideSaving = 0.f;

    /** Seconds an NPC stays in the saddle without a way to go, above zero. Raise it if riders get down while they still choose where to go. */
    UPROPERTY(EditAnywhere, Category = "Plan", meta = (ClampMin = "0.1", Units = "s"))
    float DismountSeconds = 1.f;

    /** Worth lost by a walk as long as the Familiar Range, from 0 to 1. Time spent working counts as the walk it would allow. Raise it to make
     * NPCs prefer what is close by and quickly done. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float TravelCost = 0.f;

    /** Worth lost by hunting prey as strong as the NPC itself, from 0 to 1. Raise it for hunters that leave dangerous prey alone. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float RiskAversion = 0.f;

    /** How much of a full meal's worth the smallest snack or cure has, from 0 to 1. Raise it to make hungry or hurt NPCs take whatever there is. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float SnackShare = 0.f;

    /** Coins at which goods to sell or wear reach half of their full worth. Raise it to make NPCs ignore cheap things. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "1"))
    float TemptingCoins = 1.f;

    /** Full worth of better gear, from 0 to 1. Raise it to make NPCs arm and dress themselves more readily. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float WearWeight = 0.f;

    /** How much more gear is worth to somebody who faces a hopeless fight, from zero. At 2 it is worth three times as much. Raise it to make
     * people run for a weapon more often before they flee. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0"))
    float DangerWeight = 0.f;

    /** Full worth of insulting or threatening somebody they hate, from 0 to 1. Temper scales it, and the timid only pick on the weak. Raise it for more quarrels in the streets. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float GrudgeWeight = 0.f;

    /** Full worth of giving up a lost fight, 0 or more. It falls with the odds, the wounds, the pride of the loser and the mercy they expect. Raise it so that more fights end before somebody dies. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0"))
    float YieldWeight = 0.f;

    /** Share of the Yield Weight that counts for somebody without a scratch, from 0 to 1. Lower it so that nobody gives up before they are hurt. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float UnhurtShare = 0.f;

    /** Worth of a duty of the law, such as arresting somebody, and of telling an officer about a crime, from 0 to 1. Lower it for people who first finish what they are at. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float DutyWeight = 0.f;

    /** Full worth of getting rid of a large bounty, from 0 to 1. Raise it for culprits who come to pay before a guard finds them. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float DebtWeight = 0.f;

    /** Worth of helping a party leader, from 0 to 1. A stranger of the same faction gets the part that the NPC's Tend weight allows. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float HelpWeight = 0.f;

    /** Worth of reading something new, such as tracks or a stake stone, in leisure hours, from 0 to 1. Raise it for more curious people. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float CuriosityWeight = 0.f;

    /** Worth of a visit to the grave of somebody dear at the height of grief, from 0 to 1. It falls with the grief. Raise it to see more people at the graves of their dead. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float MourningWeight = 0.f;

    /** Worth of hearing somebody's news in leisure hours, from 0 to 1. The NPC's Tend weight scales it. Raise it to spread rumors faster. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float ChatWeight = 0.f;

    /** Hunger or thirst from 0 to 1 at which somebody off work has a meal where they live, or where they camp on the road. Lower it for better fed
     * people. A famine stops these meals. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float MealHunger = 1.f;

    /** Worth lost by taking what belongs to others, from 0 to 1. A high Exploit weight lowers it. Raise it for more honest towns, where only the starving steal. */
    UPROPERTY(EditAnywhere, Category = "Worth", meta = (ClampMin = "0", ClampMax = "1"))
    float TheftAversion = 0.f;

    /** Worth of a workbench or another place of work beyond walking about at work, from 0 to 1. Raise it to keep workers at their places. */
    UPROPERTY(EditAnywhere, Category = "Work", meta = (ClampMin = "0", ClampMax = "1"))
    float WorkplaceAppeal = 0.f;

    /** Worth of gathering or making goods that the settlement has none of, beyond walking about at work, from 0 to 1. It falls as the reserve
     * fills. Raise it to send more people out to work when a settlement runs short. */
    UPROPERTY(EditAnywhere, Category = "Work", meta = (ClampMin = "0", ClampMax = "1"))
    float ShortageWeight = 0.f;

    /** Units of each resource that people want their settlement to hold in reserve. Below it they go out for more during working hours, and
     * the emptier the reserve, the more it matters. Raise it to keep people gathering for longer. */
    UPROPERTY(EditAnywhere, Category = "Work", meta = (ClampMin = "1"))
    float ReserveTarget = 1.f;

    /** World seconds that an NPC keeps a place before others can have it. Raise it for longer shifts at a workbench. */
    UPROPERTY(EditAnywhere, Category = "Work", meta = (ClampMin = "0", Units = "s"))
    float PlaceSeconds = 0.f;

    /** Worth of an errand from which an NPC runs to it instead of walking, 0 or more. A cry for help and an arrest are worth about 1. Raise it so that people hurry less often. */
    UPROPERTY(EditAnywhere, Category = "Travel", meta = (ClampMin = "0"))
    float HurryFrom = 0.f;

    /** Share of an action's range at which an NPC stops and acts, from 0 to 1. Lower it to make NPCs step closer. */
    UPROPERTY(EditAnywhere, Category = "Travel", meta = (ClampMin = "0.1", ClampMax = "1"))
    float ReachShare = 1.f;

    /** World seconds of waiting that an NPC accepts on the way, such as at a door. Raise it to give up less often. */
    UPROPERTY(EditAnywhere, Category = "Travel", meta = (ClampMin = "0", Units = "s"))
    float Patience = 0.f;

    /** How many times the direct walking time an errand may take. Raise it in places with winding streets. */
    UPROPERTY(EditAnywhere, Category = "Travel", meta = (ClampMin = "1"))
    float Detour = 1.f;
};

USTRUCT()
struct FMythicEncounterInfluence {
    GENERATED_BODY()

    /** Apply to observers of this kind, role or trait. Choose a parent to include all descendants. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (Categories = "Npc.Trait,Npc.Kind,Npc.Role"))
    FGameplayTag Observer;

    /** Required time, season or weather. Leave empty for a permanent influence. Matching appetite and caution multipliers stack. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (Categories = "Environment"))
    FGameplayTag Condition;

    /** Nonnegative food value multiplier. Raise to pursue more prey. One leaves the kind relation unchanged. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0"))
    float Appetite = 1.f;

    /** Hunting drive at full nourishment, from zero to one. Raise to keep hunting after a meal. Hunger fills the rest. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0", ClampMax = "1"))
    float HuntWhenFed = 0.f;

    /** Nonnegative threat multiplier. Raise to avoid more encounters. One preserves the original threat score. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0"))
    float Caution = 1.f;

    /** Added danger from a visible fire, from zero to one. Raising this makes an observer more likely to retreat. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0", ClampMax = "1"))
    float FireRisk = 0.f;

    /** Share of the ally defence score from zero to one. Raise to protect nearby young from a close threat. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0", ClampMax = "1"))
    float Care = 0.f;

    /** Share of an unaffiliated target's standing, from zero to one. Raise to let factions respond to independent members. */
    UPROPERTY(EditAnywhere, Category = "Decision", meta = (ClampMin = "0", ClampMax = "1"))
    float Standing = 0.f;
};

struct FMythicEncounterBias {
    float Appetite = 1.f;
    float HuntWhenFed = 0.f;
    float Caution = 1.f;
    float FireRisk = 0.f;
    float Care = 0.f;
    float Standing = 0.f;

    float HuntDrive(float Hunger) const { return FMath::Lerp(HuntWhenFed, 1.f, Hunger); }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Decision"))
class MYTHIC_API UMythicDecisionSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicDecisionSettings &Get() { return *GetDefault<UMythicDecisionSettings>(); }
    /** Weapon attack range for armed NPCs in cm, above zero. Raise to start swings farther away. Contact still uses the equipped weapon's hit samples. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat", meta = (ClampMin = "0.0", Units = "cm"))
    float MeleeAttackRange = 0.f;

    /** Distance in cm at which an armed NPC stops closing on a target. Keep below attack range. Lower to press closer before striking. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat", meta = (ClampMin = "0.0", Units = "cm"))
    float PursueAcceptanceRadius = 0.f;

    /** Extra space between waiting attackers in cm, zero or more. Increase to open paths for the next strikers or lower for tighter crowds. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat", meta = (ClampMin = "0", Units = "cm"))
    float SupportSpacing = 0.f;

    /** World seconds to yield after a strike or stalled approach, zero or more. Increase to let more NPCs take a turn or reduce for quicker repeats. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat", meta = (ClampMin = "0", Units = "s"))
    float StrikeRotationSeconds = 0.f;

    /** Concurrent attack slots per player, in attackers per role. Raising limits increases incoming pressure and replicated attacks. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat")
    FMythicEngagementLimits PlayerSlots;

    /** Concurrent attack slots per NPC, in attackers per role. Raising limits increases incoming pressure and replicated attacks. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat")
    FMythicEngagementLimits NpcSlots;

    /** Per target identity definition, override attackers per role from zero up. Higher counts let large targets face more simultaneous strikes. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat")
    TMap<FPrimaryAssetId, FMythicEngagementLimits> TargetSlots;

    /** Ability asset tag for ranged attacks. More matching attacks use volley slots instead of close or flanking slots. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat", meta = (Categories = "Ability.Action.Reach"))
    FGameplayTag RangedReach;

    const FMythicEngagementLimits &SlotsFor(const FPrimaryAssetId &Definition, bool bPlayer) const {
        if (const auto *Limits = TargetSlots.Find(Definition)) return *Limits;
        return bPlayer ? PlayerSlots : NpcSlots;
    }

    /** Fraction of local alarm reaching a fully bonded group, from zero to one. Raise for faster collective flight or lower for more independent members. */
    UPROPERTY(Config, EditAnywhere, Category = "Decision", meta = (ClampMin = "0", ClampMax = "1"))
    float GroupAlarmShare;

    /** Decision weights, time limits and memory thresholds for NPCs. Higher scores win once they clear the current intention's margin. */
    UPROPERTY(Config, EditAnywhere, Category = "Decision", meta = (ShowOnlyInnerProperties))
    FMythicDecisionUtility Utility;

    /** What makes NPCs set out to use things in the world, such as goods, chests, workbenches and doors. It covers every action that players have. */
    UPROPERTY(Config, EditAnywhere, Category = "Decision")
    FMythicErrandTuning Errands;

    /** Active tags that signal exposed fire. A match increases perceived danger for observers with a fire response. */
    UPROPERTY(Config, EditAnywhere, Category = "Decision")
    FGameplayTagContainer FireSignals;

    /** Encounter influences by kind, role or trait. Appetite and caution multiply. Other values use the highest match. */
    UPROPERTY(Config, EditAnywhere, Category = "Decision", meta = (TitleProperty = "{Observer} in {Condition}"))
    TArray<FMythicEncounterInfluence> EncounterInfluences;

    /** Friendship required for recruitment, from 0 to 1. Raise to require a closer bond or lower to let weaker friendships count. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0", ClampMax = "1"))
    float JoinFriendshipThreshold;

    /** Weakest bond that qualifies for recruitment, from 0 to 1. Raise to exclude distant contacts or lower to retain old debts. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0", ClampMax = "1"))
    float JoinMinimumStrength;

    /** Recruitment score for a life debt, zero or higher. Raise to encourage repayment or lower to favour independent action. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float DebtUtility;

    /** Recruitment score per point of friendship, zero or higher. Raise to favour loyal friends or lower to reduce their advantage. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float FriendUtility;

    /** Maximum controlled cells for a displaced faction, zero or higher. Raise to include larger holdings or lower to limit the recruitment bonus. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    int32 FewCells;

    /** Recruitment bonus in score points for displaced factions, zero or higher. Raise to encourage joining or lower to retain allegiance. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float DisplacedUtility;

    /** Population below which a faction is small, zero or more NPCs. Raise to include more factions or lower to restrict recruitment. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    int32 FewMembers;

    /** Recruitment bonus in points for a small faction, zero or higher. Raise to encourage joining or lower for stronger allegiance. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float SmallFactionUtility;

    /** Recruitment points per unit of threat or grief, zero or higher. Raise to seek company sooner or lower to resist pressure. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float PressureUtility;

    /** Maximum recruitment points from pressure, zero or higher. Raise to allow larger swings or lower to limit the effect of combat. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float PressureLimit;

    /** Recruitment multiplier before personality, zero or higher. Raise to favour joining or lower to rely more on personality. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float BaseAffinity;

    /** Recruitment multiplier per unit of tending preference, zero or higher. Raise to attract carers or lower for less influence. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float TendAffinity;

    /** Recruitment multiplier per unit of rally preference, zero or higher. Raise to attract leaders or lower for less influence. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float RallyAffinity;

    /** Fraction of flight utility lost per unit of fight preference, from 0 to 1. Raise to stand longer or lower to flee sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0", ClampMax = "1"))
    float FightSuppression;

    /** Flight score per weighted threat, zero or higher. Raise to flee sooner or lower to stay longer. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0"))
    float ThreatFlightScale;

    /** Fraction of flight score kept when protecting a close contact, from 0 to 1. Raise to favour escape or lower to favour protection. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0", ClampMax = "1"))
    float ProtectFlightScale;

    /** How strongly NPCs feel about what they see and lose, and how soon each feeling passes. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pressure")
    FMythicPressureTuning Pressure;

    /** Strength at which NPCs act on a feeling or despair, and how many cells away others are drawn in. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    FMythicNpcBehaviorConfig Behavior;

    /** How often NPCs near players think, and how much better something else has to be before they change their mind. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Cognitive")
    FMythicNpcCognitionConfig Cognition;

    /** Daily schedule hour bounds, commute stagger window, and off-screen resident travel speeds driving FollowSchedule transitions. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Schedule")
    FMythicNpcScheduleConfig Schedule;

    FMythicEncounterBias EncounterBias(FGameplayTag Kind, FGameplayTag Role, const FGameplayTagContainer& Traits,
        const FGameplayTagContainer& Conditions) const {
        FMythicEncounterBias Result;
        for (const auto& Rule : EncounterInfluences) {
            if (Rule.Condition.IsValid() && !Conditions.HasTag(Rule.Condition)) continue;
            if (!Kind.MatchesTag(Rule.Observer) && !Role.MatchesTag(Rule.Observer) && !Traits.HasTag(Rule.Observer)) continue;
            Result.Appetite *= Rule.Appetite;
            Result.HuntWhenFed = FMath::Max(Result.HuntWhenFed, Rule.HuntWhenFed);
            Result.Caution *= Rule.Caution;
            Result.FireRisk = FMath::Max(Result.FireRisk, Rule.FireRisk);
            Result.Care = FMath::Max(Result.Care, Rule.Care);
            Result.Standing = FMath::Max(Result.Standing, Rule.Standing);
        }
        return Result;
    }

    virtual FName GetCategoryName() const override { return FName("Game"); }
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
