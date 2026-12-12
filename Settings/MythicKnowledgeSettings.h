#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicKnowledgeSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Knowledge"))
class MYTHIC_API UMythicKnowledgeSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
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
