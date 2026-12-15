#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicReplicationSettings.generated.h"

class UNiagaraDataChannelAsset;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcReplicationConfig {
    GENERATED_BODY()

    /** Net replication frequency in Hz for embodied NPC bodies without an engaged target, at least 1. Lower to cut ambient bandwidth or raise for smoother distant updates. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC Replication", meta = (ClampMin = "1.0", Units = "Hz"))
    float AmbientNetUpdateFrequency = 15.0f;

    /** Net replication frequency in Hz for embodied NPC bodies actively engaged in combat, at least 1. Keep aligned with the server tick rate to avoid redundant packets. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC Replication", meta = (ClampMin = "1.0", Units = "Hz"))
    float EngagedNetUpdateFrequency = 30.0f;

    /** Iris and replication priority weight assigned to unengaged embodied NPC bodies, at least 0.1. Player pawns prioritize at 3.0; raise to favor ambient synchronization. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC Replication", meta = (ClampMin = "0.1"))
    float AmbientNetPriority = 1.5f;

    /** Iris and replication priority weight assigned to embodied NPC bodies engaged with a target, at least 0.1. Raise to keep active combatant updates ahead of ambient entities. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "NPC Replication", meta = (ClampMin = "0.1"))
    float EngagedNetPriority = 3.0f;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Replication"))
class MYTHIC_API UMythicReplicationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicReplicationSettings &Get() { return *GetDefault<UMythicReplicationSettings>(); }

    /** Minimum camera half angle in degrees, above zero and below the maximum. Raise to protect more of the view at high zoom or lower for tighter culling. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (Units = "deg", ClampMin = "0", ClampMax = "90"))
    float MinimumViewHalfAngle;

    /** Maximum camera half angle in degrees, below 90. Raise to protect wider views or lower to limit the cost of placement visibility checks. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (Units = "deg", ClampMin = "0", ClampMax = "90"))
    float MaximumViewHalfAngle;

    /** Lowest width to height ratio for projection, above zero. Lower for taller views or raise to narrow vertical coverage. Also protects remote viewers with unknown resolution. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (ClampMin = "0"))
    float MinimumViewAspect;

    /** Highest width to height ratio, at least the minimum. Raise for wider screens or lower for more conservative vertical visibility at the edge of a view. */
    UPROPERTY(Config, EditAnywhere, Category = "Viewers", meta = (ClampMin = "0"))
    float MaximumViewAspect;

    /** Maximum resolved combat-text events queued per player controller before flushing immediately over the unreliable client RPC, at least one. Raise to fold larger area hits into one RPC or lower to flush feedback earlier. */
    UPROPERTY(Config, EditAnywhere, Category = "Combat Feedback", meta = (ClampMin = "1"))
    int32 MaxResolvedCombatTextBatchSize = 32;

    /** Niagara Data Channel written by UMythicFXChannelSubsystem to batch queued world hit and item effects. Leave unset to keep individual per-effect cues active without channel batching. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "World FX")
    TSoftObjectPtr<UNiagaraDataChannelAsset> WorldFXDataChannel;

    /** Distance in centimetres beyond which queued world FX events are culled before reaching Niagara, zero or higher. Set zero to disable distance culling. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "World FX", meta = (ClampMin = "0.0", Units = "cm"))
    float WorldFXCullDistance = 8000.0f;

    /** Maximum batched world FX events pushed to the Niagara Data Channel per frame, at least 1. Excess events drop cleanly to bound frame cost. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "World FX", meta = (ClampMin = "1"))
    int32 WorldFXMaxEventsPerFrame = 256;

    /** Replication frequency and priority profiles switched dynamically when embodied NPCs enter or leave combat engagement. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "NPC Replication")
    FMythicNpcReplicationConfig NpcReplication;
};
