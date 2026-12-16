#pragma once

#include "CoreMinimal.h"
#include "MythicEncounterAssessment.generated.h"

class AActor;
class UMythicLivingWorldSubsystem;
struct FMythicEncounterBias;
struct FMythicStance;

/** How a combatant's condition and the odds of a fight are read. The encounter AI and the armed response share it. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterAssessmentTuning {
    GENERATED_BODY()

    /** Readiness a combatant keeps at zero health. It rises evenly to full at full health. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HealthReadinessFloor = 0.0f;

    /** Readiness a combatant keeps with no stamina left. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StaminaReadinessFloor = 0.0f;

    /** Share of readiness that full strain takes away. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StrainReadinessLoss = 0.0f;

    /** Strength assumed for a threat that cannot be perceived, as a multiple of the assessor's own healthy strength. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float UnseenThreatStrengthRatio = 0.0f;

    /** How much a strength advantage lowers risk. At 1, a fight that cannot be lost carries no risk. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RiskAdvantageWeight = 0.0f;

    /**
     * How much risk an NPC reads from being surrounded, added at full surrounding pressure (more foes close in than
     * allies). Unitless, 0 or more; risk itself is clamped to 0-1. Raising it makes surrounded NPCs back off or flee
     * sooner; lowering it makes them hold even when outnumbered. Feeds every NPC's fight assessment, which the
     * encounter AI and the armed response both read.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float RiskPressureWeight = 0.0f;

    /**
     * How long a hit keeps its attacker known, in seconds. It is the damage sense's memory and an NPC's grudge,
     * so an NPC struck from behind can turn and answer for exactly as long as it remembers the blow.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.1", Units = "s"))
    float StruckMemorySeconds = 0.0f;
};

/** Strain is the short shock of trading blows. It lowers readiness and wears off over time. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterStrainTuning {
    GENERATED_BODY()

    /**
     * Seconds an NPC needs to shed a full load of strain (the shock of taking or dealing heavy blows) once the fight
     * stops feeding it, 0.1 or more. Raising it keeps a hurt or tired NPC cautious for longer after a fight; lowering
     * it lets it bounce back and re-engage quickly. Read by the strain decay that every fight assessment uses.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.1", Units = "s"))
    float RecoverySeconds = 0.0f;

    /** Strain a victim takes per whole health bar lost. A hit taking a tenth of its health adds a tenth of this. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float VictimPerHealthLost = 0.0f;

    /** Strain an attacker takes for every hit it lands, for the effort of the blow. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AttackerPerHit = 0.0f;

    /** Strain an attacker takes per whole health bar it removes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AttackerPerHealthRemoved = 0.0f;

    /** Extra strain an attacker takes for a killing blow. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AttackerPerKill = 0.0f;
};

/**
 * How an NPC weighs each response to everything it perceives. Every response scores a utility and the highest
 * wins. A floor is the share of a term kept when its input is zero; the term rises evenly to full at one.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterUtilityTuning {
    GENERATED_BODY()

    /**
     * How far raw fighting power separates two combatants in an NPC's eyes. Capability is the combat pressure
     * nameplates rate (sustained damage times survivability) raised to this power. At 0.5, double the health and
     * double the damage read as double the strength. At 0, every combatant reads as an equal.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CapabilityExponent = 0.0f;

    /** Seconds between an NPC's reads of its surroundings while nothing new reaches it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.05", Units = "s"))
    float AwarenessInterval = 0.0f;

    /**
     * Earliest first read of its surroundings after an NPC takes a body, in seconds, from 0 up to AwarenessInterval.
     * The first read lands at a random moment between this and AwarenessInterval, drawn from the NPC's own entity id,
     * so a herd or pack that appears together never thinks in lockstep. Raising it makes fresh NPCs slower to notice
     * a player already standing near; lowering it spreads first reads less. Read by the encounter AI controller only.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float FirstAwarenessDelay = 0.0f;

    /**
     * Random spread added to every later read, plus or minus this many seconds, drawn from the NPC's own entity id.
     * Keeps neighbours from thinking on the same frame, which smooths the AI's frame cost and makes a group react
     * one by one instead of as a block. Range 0 up to half of AwarenessInterval; raising it makes reactions less
     * regular, lowering it makes the group more synchronised. Read by the encounter AI controller only.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float AwarenessJitter = 0.0f;

    /** Shortest awareness range an NPC is given, so one authored with a tiny sight radius still notices what reaches it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float MinimumAwarenessRange = 0.0f;

    /** Multiple of the awareness range within which a forced target is still followed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "1.0"))
    float OrderedAwarenessScale = 0.0f;

    /**
     * Share of its real distance a packmate's attacker counts as when more is perceived than an NPC can weigh at
     * once, so it is kept over nearer strangers. Whoever struck this NPC, or is forced on it, is always kept.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float AllyStruckPriorityScale = 0.0f;

    /** Herd threat a wounded packmate raises per whole health bar lost. A hit taking a tenth of its health adds a tenth of this. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float HerdThreatPerHealthLost = 0.0f;

    /**
     * Seconds an NPC keeps a target it was ordered to fight (by a pack leader, its owner or a quest) before its own
     * judgement takes back over, 0 or more. Raising it makes ordered NPCs stubborn, chasing well past their comfort;
     * lowering it lets them break off soon after the order. Read by the encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float OrderMemorySeconds = 0.0f;

    /** Seconds a fleeing NPC keeps running from a threat it can no longer perceive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float FleeMemorySeconds = 0.0f;

    /**
     * Distance in centimetres within which a packmate or herdmate counts as backing this NPC up, 0 or more. Raising it
     * makes a spread-out pack act brave together; lowering it means only packmates right beside it give it courage.
     * Read by the encounter AI's support count, which raises advantage and lowers risk.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float PackSupportRadius = 0.0f;

    /** Distance from a packmate beyond which an NPC moves to regroup. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float RegroupDistance = 0.0f;

    /** How far from home and from where a fight began an NPC will pursue an unprovoked fight. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float PursuitLeash = 0.0f;

    /** Closing speed, in cm/s, that reads as a full charge. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "1.0"))
    float FullApproachSpeed = 0.0f;

    /**
     * Length in centimetres of one fleeing run before the NPC re-reads its surroundings, 0 or more. Raising it sends
     * fleeing NPCs far away in one go; lowering it makes them run in short bursts and look back more often. Read by the
     * encounter AI's movement when it chooses to flee.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float FleePathLength = 0.0f;

    /**
     * Length in centimetres of one wary step back from a threat that is not yet worth fleeing, 0 or more. Raising it
     * makes wary NPCs give a wide berth; lowering it makes them edge away a little at a time. Read by the encounter
     * AI's movement when it chooses to avoid.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "cm"))
    float AvoidPathLength = 0.0f;

    /** Share of its strike reach an NPC closes to before it stops and swings. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.1", ClampMax = "1.0"))
    float StrikeApproachFraction = 0.0f;

    /** Utility a response must beat before an NPC acts on it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float MinimumInterest = 0.0f;

    /** Utility added to the response already under way, so close scores do not flicker. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float TargetCommitment = 0.0f;

    /** Interest a packmate at the edge of awareness adds above the minimum, pulling the pack together. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float RegroupInterest = 0.0f;

    /**
     * Threat, from 0 to 1, an NPC reads from whoever just struck it, before distance or support are weighed. Raising it
     * makes a struck NPC take its attacker more seriously, so it defends or flees more readily; lowering it lets a
     * light blow pass with little reaction. Read by the encounter AI's threat per candidate target.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StruckThreat = 0.0f;

    /** Threat read from another NPC attacking this NPC's pack. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ThreatenedThreat = 0.0f;

    /** Threat read from whoever struck a nearby packmate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float AllyStruckThreat = 0.0f;

    /** Danger a pack attacker adds to the surroundings at contact, fading with distance. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ThreatenedDanger = 0.0f;

    /** Weight of the NPC's ecological pressure in the pressure it fights under. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float EcologyPressureWeight = 0.0f;

    /** Weight of other nearby dangers in the pressure it fights under. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float SurroundingDangerWeight = 0.0f;

    /** Share of its strength a fighter already attacking the same target lends its side. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float EngagedSupportWeight = 0.0f;

    /** Share of its strength a ready fighter standing nearby lends its side. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float NearbySupportWeight = 0.0f;

    /** Readiness a packmate needs to count as support. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ReadyAllyReadiness = 0.0f;

    /** Proximity at which an attacker of the pack counts as an attack on this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float UnderAttackProximity = 0.0f;

    /** Stake in defending home ground from a calm intruder. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float IntrusionStake = 0.0f;

    /** Stake in home ground added by full aggression. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float IntrusionStakePerAggression = 0.0f;

    /**
     * How much an ordered fight matters to the NPC, as stake (the reason to stand its ground), 0 or more; the other
     * stakes (struck, ally struck, intrusion) sit on the same scale. Raising it makes ordered NPCs defend and hold
     * against worse odds; lowering it lets fear win over orders. Read by the encounter AI's danger and defend scores.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float OrderedStake = 0.0f;

    /** Stake in answering a hit on this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float StruckStake = 0.0f;

    /** Stake in answering a hit on a packmate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AllyStruckStake = 0.0f;

    /** Stake in answering an attack on the pack at close range. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float UnderAttackStake = 0.0f;

    /** How much stake, readiness and advantage together hold an NPC's nerve against danger. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float ResolveWeight = 0.0f;

    /** Advantage added before resolve is read, so an NPC holds its nerve slightly below even odds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ResolveAdvantageOffset = 0.0f;

    /** Share of risk that reads as danger at the edge of awareness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerRiskBase = 0.0f;

    /** Share of risk added as the threat closes to contact. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerRiskPerProximity = 0.0f;

    /** Share of risk added as readiness runs out. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerRiskPerFatigue = 0.0f;

    /**
     * Danger an NPC adds when a target charges straight at it at full speed, scaled down for slower or angled
     * approaches, 0 or more. Raising it makes NPCs startle and back off from a rush; lowering it lets them stand still
     * as something runs at them. Read by the encounter AI's danger, which drives avoid and flee.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerPerApproach = 0.0f;

    /** Danger added while the threat is attacking the pack. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerWhenThreatened = 0.0f;

    /** Danger added while the threat has struck this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerWhenStruck = 0.0f;

    /** Danger added while the threat has struck a packmate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerWhenAllyStruck = 0.0f;

    /** Danger added by a packmate's warning about a threat this NPC cannot perceive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DangerWhenReported = 0.0f;

    /**
     * Danger at which an NPC stops weighing other choices and runs, on the same 0-or-more scale as every danger term.
     * Raising it makes NPCs stand and fight longer before they bolt; lowering it makes them skittish. Read by the
     * encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float FleeDanger = 0.0f;

    /** Danger at which an NPC backs warily away. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AvoidDanger = 0.0f;

    /** Share of danger that becomes the utility of backing away. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AvoidUtilityScale = 0.0f;

    /**
     * Flat bonus added to the utility of backing away, on the same scale as every choice's utility (the highest wins);
     * may be negative. Raising it makes NPCs prefer stepping back whenever danger is near; lowering or making it
     * negative makes them stand their ground. Read by the encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    float AvoidUtilityBias = 0.0f;

    /** Weight of threat plus competition in the utility of watching. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float WatchInterestWeight = 0.0f;

    /** Share of the watch interest kept at the edge of awareness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WatchProximityFloor = 0.0f;

    /**
     * Utility of watching a target (facing it, alert but not acting) that a full-speed approach adds, 0 or more.
     * Raising it makes NPCs turn and stare at anything that comes toward them; lowering it lets an approach go
     * unremarked until it is close. Read by the encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float WatchApproachWeight = 0.0f;

    /**
     * Utility of watching a target added per unit of stake (how much the situation matters to the NPC), 0 or more.
     * Raising it makes NPCs with something to protect keep their eyes on intruders; lowering it makes them shrug off
     * threats to what they guard. Read by the encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float WatchStakeWeight = 0.0f;

    /**
     * Utility of watching a target added per unit of risk (0 to 1), 0 or more. Raising it makes NPCs keep a wary eye on
     * anything dangerous instead of carrying on; lowering it makes them ignore danger until it acts. Read by the
     * encounter AI's choice of what to do next.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float WatchRiskWeight = 0.0f;

    /**
     * Hunger, from 0 to 1, below which an NPC whose kind hunts another kind ignores it, set by the kind relation
     * table's Predation. Raising it means only hungrier hunters go after quarry, so wolves leave goats alone more often.
     * lowering it makes hunters stalk whenever quarry is near. Read by the encounter AI's hunt choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HuntMinimumHunger = 0.0f;

    /** Share of the hunting opportunity kept at the minimum hunger. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HuntHungerFloor = 0.0f;

    /** Share of the hunting opportunity kept at the edge of awareness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HuntProximityFloor = 0.0f;

    /**
     * Utility of hunting added per unit of advantage (how much stronger the hunter and its pack are than the quarry and
     * its friends), 0 or more. Raising it makes hunters press attacks when they have the numbers; lowering it makes
     * hunger alone decide. Read by the encounter AI's hunt choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float HuntAdvantageWeight = 0.0f;

    /**
     * Utility of hunting lost per unit of risk (0 to 1), 0 or more. Raising it makes hunters give up on dangerous
     * quarry, such as a guarded traveller; lowering it makes them take risky hunts when hungry. Read by the encounter
     * AI's hunt choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float HuntRiskWeight = 0.0f;

    /** Proximity at which a rival on home ground can be contested. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ContestMinimumProximity = 0.0f;

    /** Approach at which a rival still out of reach can be contested. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ContestMinimumApproach = 0.0f;

    /** Contest opportunity from an intruder that is no competitor. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float ContestCompetitionBase = 0.0f;

    /**
     * How much an intruding rival of a competing kind (the kind relation table's Competition) adds to the urge to drive
     * it off, at full competition, 0 or more. Raising it makes NPCs fight rivals over food and territory; lowering it
     * makes them share ground. Read by the encounter AI's contest choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float ContestCompetitionWeight = 0.0f;

    /** Share of the contest opportunity kept at the edge of awareness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ContestProximityFloor = 0.0f;

    /**
     * Utility of contesting a rival added per unit of advantage, 0 or more. Raising it makes NPCs pick fights with
     * rivals they can beat; lowering it makes them posture without committing. Read by the encounter AI's contest
     * choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float ContestAdvantageWeight = 0.0f;

    /**
     * Utility of contesting a rival lost per unit of risk (0 to 1), 0 or more. Raising it makes NPCs back down from
     * strong rivals; lowering it makes them fight rivals regardless of the danger. Read by the encounter AI's contest
     * choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float ContestRiskWeight = 0.0f;

    /** Share of the defence drive kept at the edge of awareness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DefendProximityFloor = 0.0f;

    /**
     * Utility of defending (fighting back at whoever threatens the NPC or its group) added per unit of advantage, 0 or
     * more. Raising it makes NPCs fight back hard when they have the edge; lowering it makes them defend only out of
     * stake. Read by the encounter AI's defend choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DefendAdvantageWeight = 0.0f;

    /**
     * Utility of defending lost per unit of risk (0 to 1), 0 or more. Raising it makes outmatched NPCs give up the
     * fight and avoid or flee sooner; lowering it makes them defend to the end. Read by the encounter AI's defend
     * choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DefendRiskWeight = 0.0f;

    /**
     * Flat utility added to defending while the NPC is under an order to fight, 0 or more. Raising it makes ordered
     * NPCs fight even when their own judgement says leave; lowering it lets fear override the order. Read by the
     * encounter AI's defend choice.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float DefendOrderedBonus = 0.0f;

    /** Threat above which an NPC that is not retreating still bends its escape route away from a candidate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SteerAwayThreat = 0.0f;

    /** Risk above which an NPC that is not retreating still bends its escape route away from a candidate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SteerAwayRisk = 0.0f;

    /** Proximity above which an NPC that is not retreating still bends its escape route away from a candidate. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SteerAwayProximity = 0.0f;

    /** Weight a threat being fled adds to the escape route, on top of its risk. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float SteerRetreatWeight = 0.0f;

    /** Escape-route weight of a threat at the edge of awareness, before its proximity is added. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float SteerProximityBase = 0.0f;

    /**
     * Seconds between a struck or ordered creature noticing a blow or order and running its next encounter
     * assessment, 0 or more. Keeping this short lets threats trigger quick reactions without evaluating every frame.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float StruckReactionDelay = 0.0f;

    /**
     * Seconds between spotting a newly perceived target and running the next encounter assessment, 0 or more. A
     * small delay batches concurrent sight events instead of spiking the frame when several creatures spot a player.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float SightReactionDelay = 0.0f;

    /**
     * Earliest delay, in seconds, before a newly embodied creature picks its first idle roam destination, 0 or more.
     * Combined with InitialRoamDelayMax using a deterministic seed so herds start roaming asynchronously.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float InitialRoamDelayMin = 0.0f;

    /**
     * Latest delay, in seconds, before a newly embodied creature picks its first idle roam destination,
     * InitialRoamDelayMin or more. Spreads initial pathing queries across frames when creatures spawn together.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", Units = "s"))
    float InitialRoamDelayMax = 0.0f;
};

/** How an armed NPC reads the fight it is in and when it presses, holds or breaks off. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicArmedResponseTuning {
    GENERATED_BODY()

    /**
     * How far raw fighting power separates two combatants in an armed NPC's eyes, read like the encounter AI's. Kept
     * low because ordinary NPCs are built far weaker than players and must still fight them: numbers and condition
     * decide most armed fights, and only a vast gap in power makes a healthy NPC give way.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CapabilityExponent = 0.0f;

    /**
     * Seconds between an armed NPC's reassessments of a fight it is in (whether to keep fighting, hold back or
     * retreat), 0.05 or more. Raising it makes armed NPCs commit longer to a choice and costs less CPU; lowering it
     * makes them react faster to a turning fight. Read by the armed response of the NPC AI controller.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.05", Units = "s"))
    float AssessmentInterval = 0.0f;

    /** Range within which allies and enemies count toward the fight. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "1.0", Units = "cm"))
    float SupportRange = 0.0f;

    /** Risk at which an outmatched NPC holds off and watches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WatchRisk = 0.0f;

    /** Risk below which a watching or retreating NPC presses the fight again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ResumeRisk = 0.0f;

    /** Risk at which an outmatched NPC breaks off and retreats. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RetreatRisk = 0.0f;

    /** Risk below which a retreating NPC stops running. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StopRetreatRisk = 0.0f;

    /** Advantage below which an NPC counts as outmatched. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float OutmatchedAdvantage = 0.0f;

    /** Readiness at or below which an NPC counts as outmatched whatever the odds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ExhaustedReadiness = 0.0f;

    /** Threat read from a target whose blow this NPC still remembers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StruckThreat = 0.0f;

    /** Threat read from a target at the edge of the support range. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ThreatAtRange = 0.0f;

    /**
     * Threat, from 0 to 1, an armed NPC reads from a target standing at melee contact; it blends toward ThreatAtRange
     * as the target moves away. Raising it makes armed NPCs treat anyone in their face as dangerous; lowering it makes
     * them calm until struck. Read by the armed response's threat.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ThreatAtContact = 0.0f;

    /** Share of its strength an ally at the edge of the support range lends. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AllySupportAtRange = 0.0f;

    /** Share of its strength an ally at contact lends. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float AllySupportAtContact = 0.0f;

    /** Share of its strength another enemy at the edge of the support range adds against this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float HostileSupportAtRange = 0.0f;

    /** Share of its strength another enemy at contact adds against this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter", meta = (ClampMin = "0.0"))
    float HostileSupportAtContact = 0.0f;
};

/** Every number behind how AI reads a fight and picks its response. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterTuning {
    GENERATED_BODY()

    /**
     * How every NPC turns what it sees into advantage and risk, each from 0 to 1: the weights of strength, readiness,
     * support and being surrounded. Raising a weight makes that factor count for more in every fight. Read by every
     * fight assessment, so it reaches the encounter AI and the armed response alike.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    FMythicEncounterAssessmentTuning Assessment;

    /**
     * How the shock of taking and dealing heavy blows builds up in an NPC and wears off, as strain from 0 to 1. More
     * strain lowers an NPC's readiness, so it fights more cautiously and breaks sooner. Read by every fight assessment.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    FMythicEncounterStrainTuning Strain;

    /**
     * How an NPC picks what to do in an encounter (hunt, contest, defend, watch, avoid or flee) by scoring each choice
     * and taking the highest, plus how often it looks around and how far it moves. The weights and thresholds inside
     * set how bold, wary or hungry NPCs behave. Read by the encounter AI controller.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    FMythicEncounterUtilityTuning Utility;

    /**
     * How an armed NPC, such as a guard, soldier or bandit, reads the fight it is in and when it presses, holds or
     * breaks off. Its thresholds set how readily armed NPCs retreat and come back. Read by the armed response in the
     * NPC AI controller.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    FMythicArmedResponseTuning ArmedResponse;
};

UENUM(BlueprintType)
enum class EMythicEncounterMode : uint8 {
    Idle,
    Roam,
    Regroup,
    Flee,
    Hunt,
    Defend,
    Contest,
    Confined,
    Watch,
    Avoid
};

struct FMythicEncounterUtilityInput {
    float Predation = 0.0f;
    float Threat = 0.0f;
    float Competition = 0.0f;
    float Grievance = 0.f;
    float Proximity = 0.0f;
    float Approach = 0.0f;
    float Hunger = 0.0f;
    float Temperament = 1.0f;
    float Readiness = 1.0f;
    float Aggression = 0.0f;
    float Risk = 0.0f;
    float Advantage = 0.0f;
    EMythicEncounterMode PreviousMode = EMythicEncounterMode::Idle;
    bool bHomeIntrusion = false;
    bool bThreatening = false;
    bool bHitUs = false;
    bool bHitAlly = false;
    bool bOrdered = false;
    bool bReported = false;
    bool bCanEngage = false;
    bool bSeen = false;
    bool bYoungNearby = false;
    bool bTargetShowsFire = false;
    float Care = 0.f;

    void ReadStance(const FMythicStance& Stance, const FMythicEncounterBias& Bias, const FMythicEncounterUtilityTuning& Rules);
};

struct FMythicEncounterUtilityChoice {
    EMythicEncounterMode Mode = EMythicEncounterMode::Idle;
    float Utility = 0.0f;
    float Stake = 0.0f;
};

FMythicEncounterUtilityChoice ChooseMythicEncounterUtility(const FMythicEncounterUtilityInput &Input, const FMythicEncounterTuning &Tuning);

/** What an assessment samples from a live combatant. */
struct FMythicEncounterVitals {
    float HealthFraction = 1.0f;
    float StaminaFraction = 1.0f;
    float Strain = 0.0f;
    double EffectivePressure = 0.0;
    bool bShowsFire = false;
};

struct FMythicEncounterCondition {
    float Strength = 1.0f;
    float Readiness = 1.0f;
    float Strain = 0.0f;
    /** Strength at full readiness. */
    float Capability = 1.0f;
    bool bShowsFire = false;
};

struct FMythicEncounterAssessment {
    float Advantage = 0.0f;
    float Risk = 0.0f;
};

namespace MythicEncounter {
    MYTHIC_API const FMythicEncounterTuning &GetTuning();

    /** CapabilityExponent is the assessor's own row: the encounter AI and the armed response weigh raw power differently. */
    MYTHIC_API FMythicEncounterCondition MakeCondition(const FMythicEncounterVitals &Vitals, float CapabilityExponent,
                                                       const FMythicEncounterTuning &Tuning);
    MYTHIC_API FMythicEncounterCondition ReadCondition(const AActor &Actor, const UMythicLivingWorldSubsystem *LivingWorld,
                                                       float CapabilityExponent, const FMythicEncounterTuning &Tuning);
    MYTHIC_API float UnseenThreatStrength(const FMythicEncounterCondition &Own, const FMythicEncounterTuning &Tuning);
    MYTHIC_API FMythicEncounterAssessment Assess(float Threat, float Pressure, float FriendlyStrength, float OpposingStrength,
                                                 const FMythicEncounterTuning &Tuning);

    MYTHIC_API float VictimStrain(float HealthLostFraction, const FMythicEncounterTuning &Tuning);
    MYTHIC_API float AttackerStrain(float HealthRemovedFraction, bool bLethal, const FMythicEncounterTuning &Tuning);
    MYTHIC_API float DecayStrain(float Strain, double ElapsedSeconds, const FMythicEncounterTuning &Tuning);
    MYTHIC_API float HerdThreatFromWound(float HealthLostFraction, const FMythicEncounterTuning &Tuning);
}
