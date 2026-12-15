#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicKnowledgeSettings.generated.h"

class UMythicCodexLibrary;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcPerceptionConfig {
    GENERATED_BODY()

    /** Territory grid cell radius within which entities hear action events and register as witnesses, 0 to 5 cells. Raise for wider rumor spread or set zero for same-cell hearing only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "0", ClampMax = "5"))
    int32 WitnessHearingRadius = 2;

    /** Maximum pending witness evaluations processed per game frame, 1 to 500. Raise to clear large combat or town event spikes faster or lower to cap per-frame witness CPU work. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Perception", meta = (ClampMin = "1", ClampMax = "500"))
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

    /** Maximum beliefs retained per NPC cognitive brain, 4 to 32; weakest entries evict on overflow. Raise for deeper social memory or lower to bound per-agent memory and evaluation work. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "4", ClampMax = "32"))
    int32 MaxBeliefsPerBrain = 16;

    /** Maximum causal fabric events queried per NPC think pass, 1 to 20. Raise to notice more recent incidents at once or lower to cap brain query cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "1", ClampMax = "20"))
    int32 MaxFabricQueriesPerThink = 8;

    /** Per-second exponential decay rate for NPC belief confidence, 0 to 1. Raise so NPCs forget rumors sooner or lower to keep past grievances and events in mind longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beliefs", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BeliefConfidenceDecayRate = 0.005f;

    /** Confidence threshold below which decayed beliefs are pruned from an NPC brain, 0 to 1. Must stay below initial belief seed confidence so new memories survive to propagate. */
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

    /** Authority witness hearing radius, per-frame evaluation cap, and night or weather perception multipliers used by witness and AI perception checks. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Perception")
    FMythicNpcPerceptionConfig Perception;

    /** Per-NPC belief capacity, causal fabric query budget, and exponential confidence decay and pruning thresholds used by cognitive brains. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Beliefs")
    FMythicBeliefMemoryConfig BeliefMemory;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    /** Outgoing contacts per NPC, from 1 to 32. Raise for more varied relationships or lower to reduce memory and decision work. */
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

    /** NPC rows per pruning step, from 1 to 50. Raise to finish sweeps sooner or lower to spread work over more frames. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "1", ClampMax = "50"))
    int32 SocialPruneEntitiesPerTick;

    /** Bond strength above which an NPC resists fleeing, from 0.5 to 1. Raise to protect fewer contacts or lower to protect more. */
    UPROPERTY(Config, EditAnywhere, Category = "Relationships", meta = (ClampMin = "0.5", ClampMax = "1"))
    float SacrificeThreshold;

    /** Fraction of confidence lost per hop, from 0 to 0.9. Raise to weaken rumours or lower for more persistent reports in parties and crowds. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0", ClampMax = "0.9"))
    float BeliefPropagationDecay;

    /** Reports shared per simulation step, from 1 to 64. Raise for faster crowd reactions or lower to limit frame cost. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "1", ClampMax = "64"))
    int32 MaxBeliefPropagationsPerTick;

    /** Maximum retellings of a party belief, from 1 to 10. Raise for farther reach or lower to favour first-hand accounts. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "1", ClampMax = "10"))
    int32 MaxBeliefPropagationHops;

    /** Minimum total pressure to share a witnessed event, zero or higher. Raise for fewer reports or lower to let calmer NPCs speak. */
    UPROPERTY(Config, EditAnywhere, Category = "Beliefs", meta = (ClampMin = "0"))
    float BeliefPropagationPressureThreshold;

    virtual FName GetCategoryName() const override { return FName("Game"); }
};
