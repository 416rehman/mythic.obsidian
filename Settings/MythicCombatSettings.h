
#pragma once

#include "CoreMinimal.h"
#include "Engine/CurveTable.h"
#include "Engine/DeveloperSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "GAS/Executions/MythicDamageCompose.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicHealthBands.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/MythicWeatherCombatRules.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Combat/MythicCombatThreatAssessment.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "MassAbilityOutcome.h"
#include "MythicCombatSettings.generated.h"

class UGameplayEffect;
class UItemDefinition;
class UMythicAbilityTagRelationshipMapping;
class UMythicStatusEffectLibrary;
class UStaticMesh;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCombatQuerySettings {
    GENERATED_BODY()

    /** Vertical offset in cm from actor or entity center when starting ability line-of-sight traces. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query", meta = (ClampMin = "0.0", Units = "cm"))
    float LineOfSightHeightOffsetCm = 0.0f;

    /** Fallback capsule radius in cm when a queried Mass entity lacks a combat capsule fragment and agent radius. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query", meta = (ClampMin = "1.0", Units = "cm"))
    float DefaultCapsuleRadiusCm = 0.0f;

    /** Fallback capsule half-height in cm when a queried Mass entity lacks an explicit combat capsule fragment. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query", meta = (ClampMin = "1.0", Units = "cm"))
    float DefaultCapsuleHalfHeightCm = 0.0f;

    /** Half-height multiplier applied to agent radius when a Mass entity provides radius without a combat capsule fragment. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query", meta = (ClampMin = "0.5"))
    float CapsuleHalfHeightRadiusScale = 0.0f;

    /** Minimum query extent or step size in cm so degenerate zero-radius queries still resolve safely. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query", meta = (ClampMin = "0.01", Units = "cm"))
    float MinQueryExtentCm = 0.0f;

    /** Collision object channels queried by melee weapon hitboxes. Narrowing this list avoids unnecessary static-geometry narrow phase while keeping living pawns, dynamic actors, and harvestable destructibles reachable. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query")
    TArray<TEnumAsByte<ECollisionChannel>> MeleeObjectTypes;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicContactProxySettings {
    GENERATED_BODY()

    /** Within this distance from a player in cm, stationary and engaged NPCs block player movement. Zero disables contact. Larger values increase physics work. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy", meta = (ClampMin = "0.0", Units = "cm"))
    float ActivationDistanceCm = 0.0f;

    /** Distance in cm beyond which an active proxy is recycled. Keep above activation distance to avoid boundary churn. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy", meta = (ClampMin = "0.0", Units = "cm"))
    float DeactivationDistanceCm = 0.0f;

    /** Minimum world displacement in cm before an active proxy instance transform is updated in physics. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy", meta = (ClampMin = "0.0", Units = "cm"))
    float TransformUpdateThresholdCm = 0.0f;

    /** Maximum movement speed in cm per second at which an unengaged Mass agent still receives a contact proxy. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy", meta = (ClampMin = "0.0", Units = "cm/s"))
    float StationarySpeedThresholdCmPerSec = 0.0f;

    /** Static mesh used to back pooled Mass contact proxy instances. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy")
    TSoftObjectPtr<UStaticMesh> ProxyMesh;
};

/**
 * The whole Resolve to MaxStamina derivation, as three numbers instead of three literals buried in an attribute
 * callback. MaxStamina = Base + BonusCeiling * Resolve / (Resolve + HalfPoint): a hyperbola that pays half the
 * ceiling at HalfPoint Resolve and approaches but never reaches Base + BonusCeiling, so stacking Resolve always
 * buys something and never buys an unbounded pool.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicResolveStaminaConfig {
    GENERATED_BODY()

    /** Stamina a character carries at zero Resolve, in stamina points. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stamina", meta = (ClampMin = "0.0"))
    float BaseMaxStamina = 100.0f;

    /** Stamina the Resolve curve asymptotically approaches on top of the base, in stamina points. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stamina", meta = (ClampMin = "0.0"))
    float ResolveBonusCeiling = 150.0f;

    /** Resolve at which half the bonus ceiling is paid; larger values push the whole curve later. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stamina", meta = (ClampMin = "0.01"))
    float ResolveHalfPoint = 40.0f;
};

USTRUCT(BlueprintType)
struct FMythicPoiseRules {
    GENERATED_BODY()

    /** Force points per paid Health or Shield point, zero or higher. Raise for earlier breaks or lower for more glancing blows. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float ForcePerPoint = 0.f;

    /** Secondary attack force multiplier, zero or higher. Raise to reward committed swings or lower to favour quick attacks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float SecondaryScale = 0.f;

    /** Force multiplier at right angles to the target, zero or higher. Raise for stronger side hits or lower to soften them. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float FlankScale = 0.f;

    /** Force multiplier directly behind the target, zero or higher. Raise to reward flanking or lower to reduce ambush pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float RearScale = 0.f;

    /** Poise points per GAS Strength point, zero or higher. Raise to steady strong builds or lower to weaken their advantage. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float PerStrength = 0.f;

    /** Poise points per GAS Armor point, zero or higher. Raise to steady armoured targets or lower to soften the gear advantage. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float PerArmor = 0.f;

    /** Poise fraction lost at full encounter strain, zero to one. Raise to stagger tired targets sooner or lower to resist pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0", ClampMax = "1"))
    float StrainWeight = 0.f;

    /** Multiple of effective poise for a heavy break, one or higher. Raise to require heavier impacts or lower to prolong more reactions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "1"))
    float HeavyBand = 0.f;

    /** Base stagger duration in positive seconds. Raise to extend the opening for a follow-up hit or lower to recover sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float BriefSeconds = 0.f;

    /** Heavy stagger duration in positive seconds. Raise to keep a buckled target down longer or lower to shorten that opening. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float HeavySeconds = 0.f;

    /** Positive recovery seconds after control ends. Raise to space breaks farther apart or lower to let attackers renew pressure sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0"))
    float GraceSeconds = 0.f;

    /** Encounter strain added per break, zero to one. Raise to undermine readiness or lower to sustain a longer engagement. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0", ClampMax = "1"))
    float BreakStrain = 0.f;

    /** Multipliers by exact weapon class or skill facet, zero or higher. Raise to break a stance sooner or lower for lighter blows. Missing tags give unchanged force. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise")
    TMap<FGameplayTag, float> ForceScale;

    /** Multipliers by the target's GAS state, kind, role or tier, zero or higher. Raise to resist more force or lower to break sooner. Missing tags leave stance unchanged. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Poise")
    TMap<FGameplayTag, float> StanceScale;

    float Threshold(float Poise, float Strength, float Armor, float Strain, const FGameplayTagContainer &Tags) const {
        float Value = (Poise + Strength * PerStrength + Armor * PerArmor) * (1.f - Strain * StrainWeight);
        for (const auto &Tag : Tags) {
            if (const float *Scale = StanceScale.Find(Tag)) Value *= *Scale;
        }
        return Value;
    }

    float DirectionScale(float Facing) const {
        return Facing < 0.f ? FMath::Lerp(FlankScale, RearScale, -Facing) : FMath::Lerp(FlankScale, 1.f, Facing);
    }
};

USTRUCT(BlueprintType)
struct FMythicDamageOriginRules {
    GENERATED_BODY()

    /** On lets invincibility cancel the entire hit and its buildup. Off allows unavoidable sources such as costs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bInvincibility = false;

    /** On scales the hit by GAS incoming damage and the recipient's Terrify and Fortify. Off retains the source amount. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bTargetModifiers = false;

    /** On lets the recipient's armour absorb part of this source. Off ignores armour when settling this damage. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bArmor = false;

    /** On spends the current GAS shield before health. Off applies the hit to health even behind a shield. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bShield = false;

    /** On raises positive damage after armour to Combat's chip minimum. Off preserves smaller hits such as ticks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bChip = false;

    /** On makes each paid impact spend the target's armour wear step, including a fully shielded hit.
     * Off leaves equipped durability untouched. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bWearArmor = false;

    /** On counts a hit that removes health against clean-kill quality. Off preserves the existing strike count. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bCountStrike = false;

    /** On admits this source to the heavy hit reaction. Off still delivers damage and threat. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bCanStagger = false;

    /** On lets a lethal hit enter the cooperative downed state when enabled. Off sends a lethal hit directly to death, including a fall outside the world. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage")
    bool bAllowDown = true;

    /** Multiplier on health-loss share fed into LivingWorld encounter strain and herd alarm, zero or higher. Zero skips LivingWorld strain, one feeds the full share, and raising it escalates encounters and herd alarm sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float EncounterStrainWeight = 0.f;

    /** Multiplier on paid health lost recorded into combat incidents and faction violence reviews, zero or higher. Zero skips violence reporting, one records full health lost, and raising it weights this origin heavier in assaults. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float ViolenceWeight = 0.f;

    /** Weight per point of health lost. Higher values draw a struck NPC's attention away from other attackers more readily. Zero adds no threat. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float ThreatWeight = 0.f;

    /** Multiplier on the encounter memory time in seconds. Raising it lets an NPC remember hits from this origin longer. Zero prevents retaliation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float DamageSenseWeight = 0.f;
};

USTRUCT(BlueprintType)
struct FMythicAbilityQueryBounds {
    GENERATED_BODY()

    /** Shortest and longest ability radius in cm. Both must be positive and ordered. Raising the minimum widens
     * small searches. Lowering the maximum shortens aim, ground selection and area effects. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries")
    FFloatInterval Radius;

    /** Maximum distance in cm from the committed origin to a query or payload. Must be positive.
     * Raise it to allow longer chains or lower it to keep effects near the original cast. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "0", Units = "cm"))
    float Reach = 0.f;

    /** Recipients per query, at least one. Raising this admits more targets and line traces.
     * Lowering it limits the number of targets hit or healed by each area effect. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "1"))
    int32 MaxTargets = 0;

    /** Party aim cone in degrees from zero to a full circle. Widen it to include more allies or narrow
     * it to give the player finer control when party members are close together. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "0", ClampMax = "360", Units = "deg"))
    float PartyAngle = 0.f;

    /** Maximum chained reaction generation allowed for recursive ability payloads, at least one. Raising it permits deeper trigger chains; lowering it stops runaway chained payloads earlier. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "1"))
    int32 MaxReactionGeneration = 0;

    /** Maximum multiplier applied by script-driven ability payloads, zero or higher. Raising it allows stronger payload scaling; lowering it caps accidental multipliers in MythicGA_AbilityWindow. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "0.0"))
    float MaxPayloadScalar = 0.f;

    /** Maximum resource points a single ability window grant can restore, zero or higher. Raising it lifts per-cast stamina or resource restores; lowering it caps scripted grants. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "0.0"))
    float MaxResourceGrant = 0.f;

    /** Maximum simultaneous ability action groups open within one ability window activation, at least one. Raise it for multi-stage skills or lower it to bound per-cast action bookkeeping. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "1"))
    int32 MaxActionGroups = 0;

    /** Maximum distinct visited-target tracking keys per ability window activation, at least one. Raise it when one skill tracks many independent target sets or lower it to cap window state. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ability Queries", meta = (ClampMin = "1"))
    int32 MaxVisitedKeys = 0;

    float ClampRadius(float Requested) const { return FMath::Clamp(Requested, Radius.Min, Radius.Max); }
    bool InReach(const FVector &Origin, const FVector &Point) const {
        return FVector::DistSquared(Origin, Point) <= FMath::Square(Reach);
    }
};

USTRUCT(BlueprintType)
struct FMythicFallPoint {
    GENERATED_BODY()

    /** Downward speed of this landing in cm/s, at least zero. Higher speeds move the damage threshold to harder landings for players and NPCs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Landing", meta = (ClampMin = "0"))
    float Speed = 0.f;

    /** Unmodified damage at this speed in health points, zero or more. Larger values make falls more costly before GAS defenses and rune hooks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Landing", meta = (ClampMin = "0"))
    float Damage = 0.f;
};

USTRUCT(BlueprintType)
struct FMythicActionCategoryRule {
    GENERATED_BODY()

    /** Tag prefix matched against settled origin, status, action facets, or source tags. Matches any descendant in the tag hierarchy, letting one parent row classify an entire family for LivingWorld witnesses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Action Category")
    FGameplayTag Tag;

    /** LivingWorld action category emitted when Tag matches a settled hit or kill. Drives witness moral axis shifts without hardcoded switches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Action Category")
    EMythicActionCategory Category = EMythicActionCategory::Melee;
};

USTRUCT()
struct FMythicImpactEquipment {
    GENERATED_BODY()

    /** Choose one item definition. Players and NPCs gain its rules while at least one intact copy is equipped. */
    UPROPERTY(EditAnywhere, Category = "Equipment")
    TSoftObjectPtr<UItemDefinition> Item;

    /** Restrict these decisions to developer play sessions with the equipment preview enabled. Leave off for normal play. */
    UPROPERTY(EditAnywhere, Category = "Equipment")
    bool bPreviewOnly = false;

    /** Decide results at contact for hits by or against the wearer. Removing a rule restores the normal roll. */
    UPROPERTY(EditAnywhere, Category = "Equipment", meta = (TitleProperty = "{Outcome}  {Decision}"))
    TArray<FMassAbilityOutcome> Outcomes;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Combat"))
class MYTHIC_API UMythicCombatSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicCombatSettings &Get() { return *GetDefault<UMythicCombatSettings>(); }

    /** Default ability tag relationship mapping applied to all AbilitySystemComponents to configure block, cancel, and requirement interactions between ability tags. Preloaded at startup; clear only if components supply overrides directly. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Abilities")
    TSoftObjectPtr<UMythicAbilityTagRelationshipMapping> DefaultAbilityTagRelationshipMapping;

    /** Returns the loaded AbilityTagRelationshipMapping asset for startup AbilitySystemComponent initialization, or nullptr if unset or not yet resident. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Abilities")
    UMythicAbilityTagRelationshipMapping *GetAbilityTagRelationshipMapping() const;

    /** Registry library listing every status effect definition (Burn, Bleed, Stun, and related conditions) indexed by Status.Type tag. Clearing it prevents buildup and abilities from applying status effects. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Status")
    TSoftObjectPtr<UMythicStatusEffectLibrary> StatusEffectLibrary;

    /** Co-op down and revive policy for revivable players taking lethal blows. Enable to enter a bleed-out state teammates can revive; disable for immediate player death. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op")
    bool bCoopDownStateEnabled = false;

    /** World seconds a downed player survives before bleeding out to full death if unrevived, from zero up. Raise for forgiving rescue windows or lower for tighter urgency; zero skips the countdown. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op", meta = (ClampMin = "0.0", Units = "s"))
    float DownedBleedOutSeconds = 30.0f;

    /** Fraction of maximum health restored when a teammate finishes reviving a downed player, from zero to one. Raise for safer recoveries or lower to require immediate healing after revive. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ReviveHealthFraction = 0.5f;

    /** Seconds an ally must hold a revive channel within range to raise a downed player, from zero up. Zero revives immediately on interact; positive values require uninterrupted proximity channel duration. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op", meta = (ClampMin = "0.0", Units = "s"))
    float ReviveChannelSeconds = 0.0f;

    /** Maximum distance in centimetres between reviver and downed ally during an active revive channel, at least one cm. Raise to allow wider positioning or lower to require close cover. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op", meta = (ClampMin = "1.0", Units = "cm"))
    float ReviveChannelRange = 250.0f;

    /** Interrupts an in-progress revive channel whenever the reviver takes damage when ReviveChannelSeconds exceeds zero. Disable to let revivers complete channels under enemy fire. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death|Co-op")
    bool bReviveInterruptOnReviverDamage = true;

    UMythicCombatSettings();

    /** One exact GAS.Hit tag per source. Adding a row defines how Combat feeds Items and hit reactions.
     * Removing it rejects that source in the damage execution. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (Categories = "GAS.Hit"))
    TMap<FGameplayTag, FMythicDamageOriginRules> DamageOrigins;

    /** One row per item. The server applies its rules while an intact copy is equipped. Changes take effect next session. */
    UPROPERTY(Config, EditAnywhere, Category = "Abilities|Equipment", meta = (TitleProperty = "Item"))
    TArray<FMythicImpactEquipment> ImpactEquipment;

    /** Rules shared by all combatants. Filter by source, target, action or world tags to react to talents, effects and conditions.
     * A rule with no conditions applies on every hit. Removing a rule leaves the normal rolls and other grants in place. */
    UPROPERTY(Config, EditAnywhere, Category = "Abilities|Combat", meta = (TitleProperty = "{Outcome}  {Decision}"))
    TArray<FMassAbilityOutcome> ImpactOutcomes;

    /** Ordered tag rules that classify settled hits and kills into EMythicActionCategory for LivingWorld incidents and witnesses. First matching row wins; unmatched combat defaults to Melee. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Action Category", meta = (TitleProperty = "Tag"))
    TArray<FMythicActionCategoryRule> ActionCategories;

    /** Minimum 2D forward dot product from -1 to 1 required for an NPC melee strike to connect. Raising it narrows the frontal hit arc. Lowering it allows more hits from the side. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "NPC Combat", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float NpcStrikeMinFacingDot;

    /** Shortest recovery duration in positive seconds after an NPC strike windup finishes. Raising it slows repeated attacks. Lowering it lets NPCs strike again sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "NPC Combat", meta = (ClampMin = "0.01", Units = "s"))
    float NpcStrikeMinRecoverySeconds;

    static EMythicActionCategory ResolveActionCategory(const FGameplayTag &Origin, const FGameplayTag &Status,
                                                       const FGameplayTagContainer &ActionFacets,
                                                       const FGameplayTagContainer *SourceTags = nullptr);
    static EMythicActionCategory ResolveActionCategory(const struct FMythicGameplayEffectContext *Context,
                                                       const FGameplayTagContainer *SourceTags = nullptr);

    /** Limits for aiming, damage, healing and chained effects. Positive distances in cm and recipient
     * counts set how far and how many targets each cast can reach. Smaller limits reduce server queries. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Ability Queries")
    FMythicAbilityQueryBounds AbilityQueries;

    /** World seconds before Game Mode restarts a dead player's pawn. Raise to extend the wait or lower for
     * faster returns. Zero restarts immediately. NPC deaths never schedule player respawn. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Player Death", meta = (ClampMin = "0", Units = "s"))
    float RespawnDelay;

    /** One scaling row per NPC tier tag. More specific tags override their parent for GAS scaling, kill XP and loot. Removing a row restores the nearest parent or the base values. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "NPC tiers", meta = (Categories = "AI.Tier"))
    TMap<FGameplayTag, FMythicTierScaling> EnemyTierScaling;

    /** Enable to prefer the perceived attacker with most threat. Disable to prefer the nearest hostile NPC or player. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Threat")
    bool bThreatTargetingEnabled;

    /** Threat units per point of damage, from zero up. Raise to give damage more weight in NPC targeting or lower to favour other sources of threat. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Threat", meta = (ClampMin = "0.0"))
    float ThreatPerDamage;

    /** Starting GAS Poise in points above zero. Raise it to withstand stronger blows before stagger or lower it to break a stance sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Poise", meta = (ClampMin = "0", UIMin = "1"))
    float BasePoise;

    /** Reads GAS and Itemization to weigh blows and feeds Decision, status duration and recovery. Larger force breaks earlier, larger stance raises resistance. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Poise")
    FMythicPoiseRules Poise;

    /** Buildup points lost per world second by each status, from zero up. Raise to require closer hits to trigger a status or lower to let buildup persist. Zero prevents decay. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Status", meta = (ClampMin = "0.0"))
    float StatusBuildupDecayPerSecond;

    virtual FName GetCategoryName() const override { return FName("Game"); }

    // Increased-vs-More damage bucket configuration. Empty buckets (default) = the compose layer is inert.
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage Compose")
    FMythicDamageComposeConfig DamageCompose;

    /**
     * Canonical subject-to-viewer combat-pressure boundaries used by every authority nameplate assessment. Keeping
     * these global combat balance values here prevents PlayerState classes and UI assets from drifting by viewer.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combat Presentation",
              meta = (ShowOnlyInnerProperties))
    FMythicCombatThreatThresholds CombatPresentationThreatThresholds;

    /**
     * Authored basic attacks per second used only when a combatant has no exact live weapon montage cycle to rate.
     * It is a fail-closed baseline for NPC/native attacks, not a UI approximation or a client-provided value.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combat Presentation",
              meta = (ClampMin = "0.01", ClampMax = "20.0", Units = "Hz"))
    float CombatRatingFallbackAttacksPerSecond = 1.0f;

    /**
     * Upper endpoint of the uniform basic-weapon damage roll, expressed as a multiplier of DamagePerHit. The shared
     * combat roll and item DPS projection both consume this value, so the displayed range cannot drift from hits.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Weapon Damage",
              meta = (ClampMin = "1.0"))
    float WeaponDamageMaximumMultiplier = 1.5f;

    /**
     * Which primary stat feeds which derived value, and by how much. Empty means primaries contribute nothing,
     * which is inert but honest - the damage path then uses the weapon roll alone rather than a hidden constant.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Primary Stats")
    FMythicStatContributionConfig StatContributions;

    // Weather×combat elemental coupling (J1). Empty Mods (default) = weather never touches damage (byte-identical
    // pipeline). Authored rows couple the live Environment.Weather.* state to damage: e.g. rain smothers fire hits
    // (×0.75) while conducting shock (×1.25 + bonus Slowed buildup) — see MythicWeatherCombatRules.h for the documented
    // sample set. Resolved ONCE per damage application (a cheap subsystem getter — no Tick, no polling).
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Weather Combat")
    FMythicWeatherCombatConfig WeatherCombat;

    /**
     * Slices of the health bar an entity advertises as GAS.State.Health.* tags while inside them. This is the whole
     * mechanism behind "hits harder when the target is nearly dead": the band tag is a normal gameplay tag, so a
     * gameplay effect gates a modifier on it with the tag requirements GAS already has, and no C++ knows which
     * talent is asking. Bands nest deliberately - an entity at 10% carries Critical, Low and Wounded at once, so a
     * two-tier talent is two modifiers rather than a special case.
     *
     * Empty (never, unless deliberately cleared) = no band tags are published and every effect gated on one is inert.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Health Bands")
    FMythicHealthBandConfig HealthBands;

    /**
     * Diminishing returns per stat. Gear stacks additively, so without a curve a deep enough stash makes any one
     * stat unbounded; with one, stacking always pays something and never pays everything.
     *
     * Unnamed stats are uncurved by default, so this is an opt-in list rather than a silent global cap.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Diminishing")
    FMythicStatDiminishingConfig StatDiminishing;

    /**
     * What a status does before anything on the applier touches it. A status definition that authors its own band
     * overrides the base; one that does not falls back to it, so a new status is playable before it is tuned.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0"))
    float StatusBaseDamagePerTick = 3.0f;

    /** Default status lifetime used when a status definition does not author its own duration band. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0"))
    float StatusBaseDurationSeconds = 5.0f;

    /**
     * Global scales applied to every status on top of its own band. These are the one place to answer "statuses
     * last too long" or "damage over time hits too hard" without opening eight assets.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0"))
    float StatusDamageScale = 1.0f;

    /** Global multiplier applied to the resolved lifetime of every status effect. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0"))
    float StatusDurationScale = 1.0f;

    /** Durability points lost by each worn non-weapon on a settled damage hit. Higher values break gear and suppress its GAS bonuses sooner. Lower values delay repairs. Zero disables hit wear. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Equipment Wear", meta = (ClampMin = "0"))
    int32 ArmorWearPerHit;

    /** Durability points spent by the equipped weapon on a settled attack hit, zero or higher. Raise to wear weapons out faster in combat or set to zero to disable hit wear while keeping broken-item checks active. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Equipment Wear", meta = (ClampMin = "0"))
    int32 WeaponWearPerHit;

    /** Maximum concurrent owned shield entries allowed on one Ability System Component, at least one. Raise to permit more simultaneous shield sources or lower to bound per-hit shield consumption cost. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Shields", meta = (ClampMin = "1"))
    int32 MaxOwnedShieldCount;

    /** Longest lifetime in seconds accepted and authored for any single owned shield grant, at least one second. Raise to allow longer barrier durations or lower to cap temporary shield effects. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Shields", meta = (ClampMin = "1.0", Units = "s"))
    float MaxOwnedShieldDurationSeconds;

    /** Positive world seconds without contact before an incident closes. Raising this joins more blows under one law
     * review. Lowering it settles damage in the World Record sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Incidents", meta = (ClampMin = "0", UIMin = "0", Units = "s"))
    double DisengageSeconds;

    /** World seconds from a paid external strike to a credited fall, from zero to DisengageSeconds. A larger window includes later landings. Zero disables shove credit. */
    UPROPERTY(Config, EditAnywhere, Category = "Incidents", meta = (ClampMin = "0", Units = "s"))
    double FallCreditSeconds;

    /** Landing damage for all bodies, ordered by increasing downward speed in cm/s. The first point is safe and the last caps damage. Raise a point to make falls harder between neighbouring speeds. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Landing")
    TArray<FMythicFallPoint> FallCurve;

    /** Instant MythicFixedDamage class for all players and NPCs. It reads downward speed through SetByCaller.Generic. Changing the class changes which effects run when a landing hurts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Landing")
    TSoftClassPtr<UGameplayEffect> FallDamageEffect;

    float LandingDamage(float Speed) const;

    /** Shortest scaled override for a GAS status, in seconds above zero up to MaxStatusDurationSeconds. Raise it to keep brief effects active longer or lower it for shorter effects. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0", Units = "s"))
    float MinStatusDurationSeconds;

    /** Longest scaled override for a GAS status, in seconds at or above MinStatusDurationSeconds. Raise it for longer debuffs or lower it to limit extended effects. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0", Units = "s"))
    float MaxStatusDurationSeconds;

    /** Largest fraction any one control effect can remove from a GAS multiplier, from 0 to 1. Raise it for stronger individual effects or lower it to weaken each stack. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Crowd Control", meta = (ClampMin = "0", ClampMax = "1"))
    float MaxControlReduction;

    /** Smallest multiplier left after GAS combines control effects, from 0 to 1. Raise it to limit stacked penalties or lower it to let them compound further. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Crowd Control", meta = (ClampMin = "0", ClampMax = "1"))
    float MinControlMultiplier;

    /**
     * Buildup a single landed proc contributes, before the source's StatusBuildupMultiplier. Against the
     * threshold below this decides how many procs an unmodified attacker needs to land a status.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0"))
    float StatusBuildupPerProc;

    /**
     * Buildup a target must accumulate before a status lands. Resistance deliberately does not move this: it
     * already gates every proc through 1 - Resist, so at full resistance no buildup accrues at all, and bending
     * the threshold as well would pay the same stat twice.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "1.0"))
    float StatusBuildupThreshold = 100.0f;

    /**
     * Most of the threshold an attacker's StatusThresholdReduction may remove. Without a ceiling a stacked build
     * reaches zero and every status lands on the first proc.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0", ClampMax = "0.95"))
    float MaxStatusThresholdReduction = 0.6f;

    /**
     * Ceiling on any one status resistance, as a [0,1] fraction. Every status proc is gated through 1 - Resist,
     * so at 1.0 a stacked resistance build is permanently and totally immune to that status with no counterplay.
     * Below 1.0 resistance stays a strong defence that a determined attacker can still beat.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Status Baseline", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxStatusResistance;

    /**
     * How hard each enemy tier resists repeat hard crowd control. One row per AI tier (1..5); a tier with no row
     * falls back to the gentlest defaults. This is the retune knob for CC feel, kept beside the stun-duration curve
     * in StatDiminishing so both halves of the mechanic live in one place.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Crowd Control")
    TArray<FMythicCcTierEscalation> CcEscalationByTier;

    /**
     * Base combat level a combat-capable entity spawns at per territory danger tier at its spawn site. The world already computes
     * danger from distance to civilisation and military strength; this is the one table that turns that danger into
     * a number the scaling curves can eat. A tier with no row spawns at level 1.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combatant Level")
    TMap<EMythicDangerTier, int32> CombatantLevelByDangerTier;

    /**
     * Per-level growth applied beyond the last authored key of the combatant scaling curves. Keyed curves terminate
     * and levels do not; past the final key the sampled value keeps compounding at this rate, so the curves stay
     * a readable table while the progression stays open-ended.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combatant Level", meta = (ClampMin = "1.0"))
    float CombatantHealthTailGrowth = 1.05f;

    /** Per-level damage multiplier used beyond the final authored combatant scaling key. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combatant Level", meta = (ClampMin = "1.0"))
    float CombatantDamageTailGrowth = 1.04f;

    /**
     * How NPCs of every kind read a fight and choose to fight, hold or flee. Strength comes from the same combat
     * pressure the nameplates rate, so an NPC weighs a foe by its health pool and its damage.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Encounter")
    FMythicEncounterTuning Encounter;

    /**
     * The authored growth of each primary with character level - the whole "primaries rise with level"
     * model in two curves a designer can read. Consumed by MythicGE_PrimaryGrowth through non-snapshot
     * magnitudes, so a level-up moves the primary and its derived values the same frame.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Primary Stats")
    FCurveTableRowHandle PlayerPowerCurve;

    /** Authored player Strength progression sampled by the primary-stat growth effect. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Primary Stats")
    FCurveTableRowHandle PlayerStrengthCurve;

    /** Per-level multiplier used for player primary stats beyond their final authored curve keys. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Primary Stats", meta = (ClampMin = "1.0"))
    float PlayerPrimaryTailGrowth = 1.01f;

    /**
     * What sprinting is worth, multiplied onto the character's speed attribute while GAS.State.Sprinting is held.
     * Sprint used to be a gear-rolled fraction, which meant a character with no boots sprinted at walking pace;
     * it is a property of the act now, so every character gets the same differential and gear moves the whole
     * speed instead.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "1.0"))
    float SprintSpeedMultiplier = 1.5f;

    /**
     * How often the server samples a player pawn for the moving signal, in seconds. Movement runes read
     * GAS.State.Moving and GAS.Event.Moved instead of ticking, so this one timer is the whole cost of the feature.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0.05", Units = "s"))
    float MovementSampleIntervalSeconds;

    /** Ground speed a pawn must exceed to count as moving, in cm/s. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0.0"))
    float MovingSpeedThresholdCmPerSec;

    /**
     * How long a pawn stays under the threshold before GAS.State.Moving drops and the distance odometer resets.
     * A pause shorter than this is still one journey, so a stutter-step never resets a distance rune.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0.0", Units = "s"))
    float StillGraceSeconds;

    /** How long a rune's callout stays above the pawn, in seconds. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.1", Units = "s"))
    float RuneCalloutLifetimeSeconds;

    /**
     * Multiple of MaxHealth a rune guard raises Shield by while it holds. Sized so no single hit can exceed it; the
     * number is never shown to a player.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "1.0"))
    float RuneGuardShieldMultiple;

    /** Most metres of fall past its threshold a slam rune is paid for, so a cliff dive has a ceiling. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.0"))
    float RuneSlamMaxBonusMetres;

    /** Least time between two plays of the same cue from one rune, in seconds, so a clink can never spam. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.0", Units = "s"))
    float RuneCueThrottleSeconds;

    /** How long a rune's success flash holds its badge lit, in seconds. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.0", Units = "s"))
    float RuneFlashSeconds;

    /** How long a rune's miss readout dims its badge, in seconds. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.0", Units = "s"))
    float RuneWhiffFlashSeconds;

    /** Fraction of MaxHealth a prevented fall must have been worth before Featherfall calls it out. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FeatherfallCalloutFraction;

    /**
     * Duration effect that adds SetByCaller.Generic to MaxShield for SetByCaller.Duration seconds. A rune guard applies
     * it before the Shield effect so the Shield add is not clamped against the old ceiling.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes")
    TSoftClassPtr<UGameplayEffect> RuneGuardMaxShieldEffect;

    /** Duration effect that adds SetByCaller.Generic to Shield for SetByCaller.Duration seconds. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes")
    TSoftClassPtr<UGameplayEffect> RuneGuardShieldEffect;

    /** Instant MythicFixedDamage effect for runes and ability costs. It spends a positive number of health points through GAS.Hit.Self. Changing the effect changes both forms of payment. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Health Costs")
    TSoftClassPtr<UGameplayEffect> RuneSelfDamageEffect;

    /** Fraction of maximum health spent by a new health cost, from zero to one. Higher values leave less health after a cast. Ability parameters may override this value. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Health Costs", meta = (ClampMin = "0", ClampMax = "1"))
    float DefaultHealthCostFraction;

    /** Highest fraction of maximum health an ability may spend, from zero to one. Lower values reduce costly casts. A payment must always leave the caster alive. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Health Costs", meta = (ClampMin = "0", ClampMax = "1"))
    float MaxHealthCostFraction;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    UClass *HealthPaymentEffect() const;

    /** Instant effect that adds SetByCaller.Generic to the Healing meta attribute. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Runes")
    TSoftClassPtr<UGameplayEffect> RuneHealEffect;

    /**
     * The number of hits a normal enemy should take to die: the target every weapon, affix and enemy health number is
     * tuned against, measured for a solo player at world tier 1 with a fresh first-tier weapon and no other gear,
     * against every normal enemy from level 1 to 30. Unit: hits, Min at least 1 and no greater than Max. Raising it
     * makes fights longer and enemies tougher; lowering it makes the player feel stronger. Play never reads it: the
     * hits-to-kill balance test fails when the shipped weapons, affixes or enemy health fall outside it.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "1.0"))
    FFloatInterval HitsToKillTarget;

    /**
     * Post-mitigation floor under any hit that was not negated outright, in damage points. It is what stops a
     * fully-armoured target reading as invulnerable to a weak attacker: the swing always says something.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float MinChipDamage;

    /** Highest fraction of a hit armor can remove, whatever the armor curve reads. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxArmorMitigation;

    /** Pre-mitigation damage the Rage buff adds, as an additive fraction of the hit. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float RageDamageBonus;

    /** Pre-mitigation damage the Weakened debuff removes from its victim's hits, as an additive fraction. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WeakenedDamagePenalty;

    /** Extra pre-mitigation damage a Terrified target takes, as an additive fraction of the hit. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0"))
    float TerrifiedDamageBonus;

    /** Pre-mitigation damage the Fortify buff removes from incoming hits, as an additive fraction. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Damage", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FortifyDamageReduction;

    /**
     * Slowest an attack montage may play, as a unitless rate multiplier. Below this an attack stops reading as a
     * swing and starts reading as a hitch, however far a build sinks its attack speed.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Attack Speed", meta = (ClampMin = "0.01"))
    float MinAttackSpeedPlayRate;

    /**
     * Fastest an attack montage may play, as a unitless rate multiplier. Exactly zero means no ceiling, so attack
     * speed keeps paying however far a build stacks it; any positive value is the reachable ceiling item validation
     * projects attack-speed affix rolls against, so raising it widens what a weapon roll can be worth.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Attack Speed", meta = (ClampMin = "0.0"))
    float MaxAttackSpeedPlayRate;

    /**
     * Ceiling on dodge chance, however much an entity stacks. At 1.0 a build reaching 100% dodge is literally
     * invulnerable, so this must stay below 1 for stacked dodge to remain a trade rather than an exploit.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Probability", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxDodgeChance;

    /**
     * Where on-hit chances stop being worth their face value, as a [0,1] probability. Below this a chance is
     * exactly what it says; above it each further point buys less than the last, approaching certainty without
     * reaching it. Raise it to let gear carry more before the curve bites; lower it to make specialising bite sooner.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Probability", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ProbabilitySoftCap;

    /**
     * Most of a cooldown that stacked cooldown reduction may remove, as a [0,1] fraction. It is the safety ceiling
     * that keeps a deep reduction build off a degenerate zero-duration cooldown.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Cooldown", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxCooldownReduction;

    /**
     * Most of a stamina cost that stacked stamina-cost reduction may remove, as a [0,1] fraction. At 1.0 a
     * specialised build acts for free and stamina stops being a resource, so this is the knob that keeps it one.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Stamina", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxStaminaCostReduction;

    /** How Resolve buys MaxStamina; see the struct for the curve it describes. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Stamina")
    FMythicResolveStaminaConfig ResolveStamina;

    /** Extra proficiency XP the Enlighten buff grants, as an additive fraction of the award. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0.0"))
    float EnlightenProficiencyBonus;

    /** Shared Mass and Chaos combat query tuning used by melee hitboxes, rays, and ability sweeps. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combat Query")
    FMythicCombatQuerySettings CombatQuery;

    /** Viewer-driven pooled physics contact proxy settings for unembodied Mass combatants. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Contact Proxy")
    FMythicContactProxySettings ContactProxy;
};

namespace MythicCombat {
/**
 * Sample a level-keyed curve with an open-ended geometric tail: inside the authored range the curve answers
 * directly; beyond its last key the final value compounds by TailGrowth per level. An unset handle reads 1.0,
 * so an unauthored curve scales nothing rather than zeroing what it multiplies.
 */
MYTHIC_API float SampleOpenEnded(const FCurveTableRowHandle &Handle, float Level, float TailGrowth);

/**
 * The combat level an entity standing here should carry: the authored level for the territory danger tier at
 * the position, lifted by the world tier's ItemLevelBase. Both actor spawn paths (NPC manager, Mass
 * embodiment) resolve through this one function.
 */
MYTHIC_API int32 ResolveCombatLevelAt(const UWorld *World, const FVector &Location);

/**
 * The MaxStamina a given Resolve is worth under the authored curve. Negative or non-finite Resolve reads as zero,
 * so a bad attribute value falls back to the base pool rather than producing a NaN one.
 */
MYTHIC_API float ResolveMaxStamina(float Resolve);

/**
 * The walk-speed scale a character should be moving at: its one speed attribute, the authored sprint multiplier
 * while sprinting, and the situational scales already composed into SituationalScale (slows, haste, encumbrance).
 */
MYTHIC_API float ComposeSpeedScale(float SpeedMultiplier, float SituationalScale, bool bSprinting);

/**
 * Resolves the global uniform basic-weapon damage band and its expected value from one composed DamagePerHit value.
 * Returns false and zeroes every output for invalid input instead of allowing combat and presentation to diverge.
 */
MYTHIC_API bool ResolveWeaponDamageRange(float DamagePerHit,
                                         float &OutMinimumDamage,
                                         float &OutMaximumDamage,
                                         float &OutAverageDamage);
}
