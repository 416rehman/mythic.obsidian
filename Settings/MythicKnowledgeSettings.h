#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/LivingWorld/Social/MythicTieRules.h"
#include "MythicKnowledgeSettings.generated.h"

class UMythicCodexLibrary;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcPerceptionConfig {
    GENERATED_BODY()

    /** Territory grid cell radius within which entities hear action events and register as witnesses, 0 to 5 cells. Raise for wider rumor spread or set zero for same-cell hearing only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0", ClampMax = "5"))
    int32 WitnessHearingRadius = 2;

    /** Target NPC evaluations per frame, at least one. Each incident finishes as a unit. Raise to reduce witness delays or lower to spread busy town reports over more frames. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "1"))
    int32 MaxWitnessEvalsPerFrame = 64;

    /** Sight and hearing range multiplier applied during night hours, from 0.1 to 1.0, stacking with weather modifiers. Lower to make nighttime stealth stronger or set 1.0 to disable. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0.1", ClampMax = "1.0"))
    float NightPerceptionMultiplier = 0.5f;

    /** Sight and hearing range multiplier applied during rain, snow, or storm weather, from 0.1 to 1.0, stacking with night modifiers. Lower to strengthen weather cover or set 1.0 to disable. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0.1", ClampMax = "1.0"))
    float WeatherPerceptionMultiplier = 0.6f;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicBeliefMemoryConfig {
    GENERATED_BODY()

    /** Maximum causal fabric events queried per NPC think pass, 1 to 20. Raise to notice more recent incidents at once or lower to cap brain query cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "1", ClampMax = "20"))
    int32 MaxFabricQueriesPerThink = 8;

    /** World seconds after which people are half as sure of news about strangers, above zero. Raise it so that a town talks about things for longer. NPCs then hold more memories at a time. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "1", Units = "s"))
    float HalfLifeSeconds = 1.f;

    /** World seconds after which people are half as sure of what happened to themselves or to somebody they know, above zero. Raise it for longer grudges and for relatives who remember a killer for more days. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "1", Units = "s"))
    float PersonalHalfLifeSeconds = 1.f;

    /** How sure somebody has to be to remember something at all, from 0 to 1. Keep it below the confidence of fresh news. Raise it to forget sooner and save memory. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BeliefPruneThreshold = 0.05f;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Knowledge"))
class MYTHIC_API UMythicKnowledgeSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicKnowledgeSettings &Get() { return *GetDefault<UMythicKnowledgeSettings>(); }

    /** Codex content library containing bestiary and glossary entries indexed by UMythicCodexRegistry. Preloaded at startup; clearing leaves progress saved while UI shows unknown entries. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Codex")
    TSoftObjectPtr<UMythicCodexLibrary> DefaultCodexLibrary;

    /** Enable discovery volume and secret examination reveals across the world. Disable to suppress story, codex, and item rewards from secrets while keeping saved discovery records intact. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Secrets")
    bool bSecretsEnabled = true;

    /** The line a player reads on screen when they find a secret that has no Found Text of its own. Keep it short. It stays for a few seconds. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Secrets")
    FText SecretFoundText;

    /** Authority witness hearing radius, per-frame evaluation cap, and night or weather perception multipliers used by witness and AI perception checks. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Perception")
    FMythicNpcPerceptionConfig Perception;

    /** Read budget per decision and confidence decay for NPCs. Larger reads reduce delays. Slower decay keeps evidence in circulation longer. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Beliefs")
    FMythicBeliefMemoryConfig BeliefMemory;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    /** Whom a new resident knows from the start. A settlement can have rules of its own, and a role can too, which count for everybody with that role. Raise the numbers for closer towns, where news, grief and grudges reach more people. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships")
    FMythicTieRules BirthTies;

    /** People that one NPC can know at a time, from 1 to 32. The weakest acquaintance makes room for a new one, and family always stays. Raise it for more varied relationships or lower it to save memory and decision work. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "1", ClampMax = "32"))
    int32 SocialMaxEdgesPerEntity;

    /** World seconds between sweeps, from 1 to 30. Raise to retain weak bonds longer or lower to remove them sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "1", ClampMax = "30"))
    float SocialPruneIntervalSeconds;

    /** Minimum bond strength to keep, from 0.001 to 0.5. Raise to drop more weak contacts or lower to keep them available to gossip. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "0.001", ClampMax = "0.5"))
    float SocialPruneStrengthThreshold;

    /** Exponential decay per world second, from 0 to 0.01. Raise to forget contacts faster, lower for longer memories or set to zero to stop decay. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "0", ClampMax = "0.01"))
    float SocialEdgeDecayRate;

    /** NPCs whose faded ties and memories are cleared away per step, from 1 to 50. Raise it to finish sweeps sooner or lower it to spread the work over more frames. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "1", ClampMax = "50"))
    int32 SocialPruneEntitiesPerTick;

    /** Bond strength above which an NPC resists fleeing, from 0.5 to 1. Raise to protect fewer contacts or lower to protect more. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "0.5", ClampMax = "1"))
    float SacrificeThreshold;

    /** Fraction of confidence lost per hop, from 0 to 0.9. Raise to weaken rumours or lower for more persistent reports in parties and crowds. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0", ClampMax = "0.9"))
    float BeliefPropagationDecay;

    /** How often a piece of news can be passed on, from 1 to 10. Raise it to carry news farther from where it happened or lower it to keep it among the witnesses and their friends. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "1", ClampMax = "10"))
    int32 MaxBeliefPropagationHops;

    /** How sure somebody has to be of news before they pass it on, from 0 to 1. Raise it for fewer rumours or lower it to let people repeat what they hardly remember. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0", ClampMax = "1"))
    float MinConfidenceToTell;

    /** World seconds for which somebody remembers a useful place that they came across, such as a chest or goods on the ground, above zero. Raise it to send people back to places they saw longer ago, where more has changed since. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "1", Units = "s"))
    float PlaceMemorySeconds;

    virtual FName GetCategoryName() const override { return FName("Game"); }
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
