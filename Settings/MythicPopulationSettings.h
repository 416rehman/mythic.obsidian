#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/DeveloperSettings.h"
#include "Mass/MythicNpcTemplates.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "MythicPopulationSettings.generated.h"

class AMythicNPCCharacter;
class UAnimSequenceTransformProviderData;
class UDataTable;
class UMaterialInterface;
class UMassEntityConfigAsset;
class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;
class USkeletalMesh;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAgentRotationConfig {
    GENERATED_BODY()

    /** Enabled turns NPCs during movement without a second transform write. Disable to compare controller-driven facing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation")
    bool bRotateInMovementComponent = false;

    /** NPC turn speed in degrees per second, from zero to the yaw limit. Raise for quicker turns or lower for wider turns. Zero prevents turning. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation", meta = (ClampMin = "0"))
    float YawRateDegreesPerSecond = 0.f;

    /** Upper bound on NPC yaw in degrees per second, zero or more. Raise to permit faster turns or lower to limit abrupt changes in facing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rotation", meta = (ClampMin = "0"))
    float MaxYawRateDegreesPerSecond = 0.f;

    FRotator RotationRate() const {
        const float Speed = FMath::Clamp(YawRateDegreesPerSecond, 0.f, FMath::Max(0.f, MaxYawRateDegreesPerSecond));
        return FRotator(0.f, Speed, 0.f);
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAgentFloorConfig {
    GENERATED_BODY()

    /** Enabled sweeps every frame under stationary NPCs. Disable to reuse the floor until movement, a teleport or a changed base requires another sweep. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Floor")
    bool bAlwaysCheckFloor = false;
};

struct FMythicPopulationPreparation {
    float Minimum;
    float LookaheadSeconds;
    float Maximum;

    bool IsValid() const {
        return FMath::IsFinite(Minimum) && Minimum >= 0.f && FMath::IsFinite(LookaheadSeconds)
            && LookaheadSeconds >= 0.f && FMath::IsFinite(Maximum) && Maximum >= Minimum;
    }

    float ForSpeed(double Speed) const {
        const double Lead = Speed > 0. && FMath::IsFinite(Speed) ? Speed * LookaheadSeconds : 0.;
        return static_cast<float>(FMath::Min<double>(Minimum + Lead, Maximum));
    }
};

struct FMythicPopulationView {
    float EnterSquared;
    float ExitSquared;
    float MaxSquared;
    int32 Limit;

    float NearestSquared(bool bAlreadyVisible) const {
        return bAlreadyVisible ? ExitSquared : EnterSquared;
    }
};

/** Timing, batching and locomotion blending parameters for modular Mass crowd presentation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicModularPresentationTuning {
    GENERATED_BODY()

    /** Seconds between viewer interest refreshes and Mass presentation passes, above zero. Lower to track fast movement sooner or raise to cut tick overhead. Affects UMythicMassHumanoidInterestSubsystem and Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float RefreshIntervalSeconds = 0.f;

    /** Seconds a client waits before renewing an unchanged visible acknowledgement heartbeat, above zero. Raise to send fewer server RPCs or lower to tighten idle validation. Read by UMythicMassHumanoidView on owning clients. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    double HeartbeatSeconds = 0.;

    /** Seconds the server keeps a client visibility acknowledgement lease alive without renewal, at least HeartbeatSeconds. Raising tolerates hitching connections longer; lowering restores real bodies faster on drop. Read by UMythicMassHumanoidView. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    double LeaseSeconds = 0.;

    /** Planar distance in centimetres beyond which a replicated movement or body-to-proxy drift counts as a teleport, above zero. Raising allows noisier smoothing; lowering forces immediate snaps. Read by UMythicMassHumanoidView. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1.0", Units = "cm"))
    double TeleportDistanceCm = 0.;

    /** Maximum modular mesh asset load requests started per presentation refresh, at least one. Raise to populate new outfits faster or lower to bound streaming spikes. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxPartLoadsPerRefresh = 0;

    /** Maximum newly admitted modular Mass presentation batches created per refresh, at least one. Raise to reveal dense crowds faster or lower to smooth draw-batch creation cost. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxNewBatchesPerRefresh = 0;

    /** Window size of overflow candidates inspected past the visible cap per refresh, at least one. Raise to swap queued candidates sooner or lower to cap per-frame work. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxCandidateAttempts = 0;

    /** Sampling interval in seconds for Mass trajectory stride prediction, above zero. Lower for finer path prediction or raise to thin trajectory samples. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float StridePredictionSeconds = 0.f;

    /** Duration in seconds to cross-fade skeletal poses when swapping between real body and Mass proxy, above zero. Raise for softer visual handoffs or lower for tighter pose locking. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float PoseHandoffSeconds = 0.f;

    /** Maximum seconds to keep an active proxy alive while waiting for a returning body pose match, above zero. Lower to snap faster; raise to preserve smooth return blends under load. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.05", Units = "s"))
    float MaxBodyReturnSeconds = 0.f;

    /** Minimum vertical settle speed in cm/s while returning pelvis offsets during handoff, above zero. Raise to correct vertical pop quickly or lower for gentler settles. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1.0"))
    float MinReturnHeightSpeedCmS = 0.f;

    /** Initial playback offset in seconds for landing/hard-stop brace overlays, zero or more. Shift forward to skip windup frames or lower toward zero for full reaction. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float BraceStartSeconds = 0.f;

    /** Total playback duration in seconds before a landing brace overlay ends, above zero. Raise for longer settle reactions or lower to return to locomotion sooner. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.05", Units = "s"))
    float BraceLengthSeconds = 0.f;

    /** Tail window in seconds over which the brace overlay fades back to zero weight, above zero. Raise for smoother fade-outs or lower for crisper cutoffs. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float BraceBlendOutSeconds = 0.f;

    /** Sequence/blend-space cross-fade time in seconds during steady modular Mass playback, zero or more. Raise to damp frame-to-frame changes or lower for snappy transitions. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float LocomotionBlendSeconds = 0.f;

    bool IsValid() const {
        return FMath::IsFinite(RefreshIntervalSeconds) && RefreshIntervalSeconds > 0.f
            && FMath::IsFinite(HeartbeatSeconds) && HeartbeatSeconds > 0.
            && FMath::IsFinite(LeaseSeconds) && LeaseSeconds > 0.
            && FMath::IsFinite(TeleportDistanceCm) && TeleportDistanceCm > 0.
            && MaxPartLoadsPerRefresh > 0 && MaxNewBatchesPerRefresh > 0 && MaxCandidateAttempts > 0
            && FMath::IsFinite(StridePredictionSeconds) && StridePredictionSeconds > 0.f
            && FMath::IsFinite(PoseHandoffSeconds) && PoseHandoffSeconds > 0.f
            && FMath::IsFinite(MaxBodyReturnSeconds) && MaxBodyReturnSeconds > 0.f
            && FMath::IsFinite(MinReturnHeightSpeedCmS) && MinReturnHeightSpeedCmS > 0.f
            && FMath::IsFinite(BraceStartSeconds) && BraceStartSeconds >= 0.f
            && FMath::IsFinite(BraceLengthSeconds) && BraceLengthSeconds > 0.f
            && FMath::IsFinite(BraceBlendOutSeconds) && BraceBlendOutSeconds > 0.f
            && FMath::IsFinite(LocomotionBlendSeconds) && LocomotionBlendSeconds >= 0.f;
    }
};

/** Refresh cadence and asset streaming limits for non-modular species Mass presentation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSpeciesPresentationTuning {
    GENERATED_BODY()

    /** Seconds between local Mass view updates for single meshes, above zero. Lower for faster appearances or raise to reduce CPU cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float RefreshIntervalSeconds = 0.f;

    /** Cooldown in seconds before retrying a species transform provider asset load after failure or miss, above zero. Raise to reduce repeated async load checks on missing assets. Read by species Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    double ProviderRetrySeconds = 0.;

    /** Maximum species transform provider async loads started during one presentation refresh, at least one. Raise to load varied herds faster or lower to smooth IO spikes. Read by species Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxProviderRequestsPerRefresh = 0;

    /** Fraction of the NPC's walk speed where Mass starts blending out of idle, from zero to below Walk Full. Raise to ignore small movements. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0", ClampMax = "1"))
    float WalkStart = 0.f;

    /** Fraction of the NPC's walk speed that fully replaces idle in Mass, above Walk Start and at most one. Raise for a longer transition. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0", ClampMax = "1"))
    float WalkFull = 0.f;

    /** Fraction between this NPC's walk and run speeds where Mass reaches a full run, above zero to one. Raise to keep a walk at higher speeds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0", ClampMax = "1"))
    float RunFull = 0.f;

    /** Mass idle to walk blend response in inverse seconds, above zero. Raise to follow changes faster or lower for smoother steps. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    float WalkResponse = 0.f;

    /** Mass walk to run blend response in inverse seconds, above zero. Raise for faster transitions or lower for smoother changes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    float RunResponse = 0.f;

    bool IsValid() const {
        return FMath::IsFinite(RefreshIntervalSeconds) && RefreshIntervalSeconds > 0.f
            && FMath::IsFinite(ProviderRetrySeconds) && ProviderRetrySeconds > 0.
            && MaxProviderRequestsPerRefresh > 0
            && WalkStart >= 0.f && WalkFull > WalkStart && WalkFull <= 1.f
            && RunFull > 0.f && RunFull <= 1.f
            && FMath::IsFinite(WalkResponse) && WalkResponse > 0.f
            && FMath::IsFinite(RunResponse) && RunResponse > 0.f;
    }
};

/** Layer, sequence, timing, and blending configuration for a single Mass row event playback clip. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicMassRowEventClipTuning {
    GENERATED_BODY()

    /** Preferred transform provider layer index played by this event, zero or higher. Layer 0 replaces base pose; higher indices use manual layers. Read by Mass row event evaluation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 LayerIndex = 0;

    /** Preferred sequence slot index in the transform provider sequence table, zero or higher. Change to select another authored sequence on multi-clip providers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 SequenceIndex = 0;

    /** Number of consecutive sequences starting at SequenceIndex, from one to 256. Increase to match additional strike montage sections in authored order. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1", ClampMax = "256"))
    int32 VariantCount = 1;

    /** Initial playback offset into the event sequence in seconds, zero or higher. Raise to skip windup frames or lower toward zero for full clip playback. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float StartSeconds = 0.f;

    /** Default active playback duration for this event in seconds, above zero, when the producer supplies no override length. Raise for longer animations or lower to blend out sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.05", Units = "s"))
    float LengthSeconds = 0.f;

    /** Tail crossfade duration in seconds over which manual layer weight ramps down to zero, zero or higher. Raise for softer exits or zero for hard holds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float BlendOutSeconds = 0.f;

    /** Peak manual layer blend weight applied while this event is active, from zero to one. Raise for stronger overlays or lower to let locomotion show through. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PeakWeight = 0.f;

    /** Tie-break priority when multiple row events target the same layer, zero or higher. Higher numbers take precedence over lower numbers during simultaneous triggers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 Priority = 0;

    /** When enabled, active playback of this event zeros locomotion blend weights so base movement does not fight full-body reactions. Read by Mass animation processors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    bool bSuppressLocomotion = false;

    /** When enabled, elapsed playback clamps at the end of the clip instead of expiring until the row itself retires. Used for distant death presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    bool bHoldEndPose = false;

    bool IsValid() const {
        return LayerIndex >= 0 && SequenceIndex >= 0 && VariantCount > 0 && VariantCount <= MAX_uint8 + 1
            && FMath::IsFinite(StartSeconds) && StartSeconds >= 0.f
            && FMath::IsFinite(LengthSeconds) && LengthSeconds > 0.f
            && FMath::IsFinite(BlendOutSeconds) && BlendOutSeconds >= 0.f
            && FMath::IsFinite(PeakWeight) && PeakWeight >= 0.f && PeakWeight <= 1.f
            && Priority >= 0;
    }
};

/** Bounded event channel retention and per-kind clip configuration for replicated Mass presentation rows. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicMassRowEventTuning {
    GENERATED_BODY()

    /** Maximum number of replicated events retained on one Mass viewer row at once, at least one. Raise for rapid bursts or lower to bound per-row replication bandwidth. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxEventsPerRow = 0;

    /** Seconds an ordinary replicated row event remains in the authority channel buffer before pruning, above zero. Raise for lossy networks or lower to trim idle rows faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    float EventRetentionSeconds = 0.f;

    /** Seconds a distant Mass row lingers after death before withdrawal so remote viewers see the death event, above zero. Raise for slower dissolves or lower to reclaim slots sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    float DeathLingerSeconds = 0.f;

    /** Maximum future server-clock offset in seconds accepted immediately by a client before holding an event until the replicated clock catches up, zero or higher. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float ClockSkewToleranceSeconds = 0.f;

    /** Playback layer and clip parameters used when an NPC starts a contextual activity on a distant Mass row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Activity;

    /** Playback layer and clip parameters used when an NPC starts a melee or natural attack swing on a distant Mass row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Swing;

    /** Playback layer and clip parameters used when a non-breaking blow triggers a sub-break poise flinch on a distant Mass row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Flinch;

    /** Playback layer and clip parameters used when poise breaks and forces a stagger reaction on a distant Mass row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Stagger;

    /** Playback layer and clip parameters used when an NPC dies while visible only as a distant Mass row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Death;

    bool IsValid() const {
        return MaxEventsPerRow > 0
            && FMath::IsFinite(EventRetentionSeconds) && EventRetentionSeconds > 0.f
            && FMath::IsFinite(DeathLingerSeconds) && DeathLingerSeconds > 0.f
            && FMath::IsFinite(ClockSkewToleranceSeconds) && ClockSkewToleranceSeconds >= 0.f
            && Activity.IsValid() && Swing.IsValid() && Flinch.IsValid() && Stagger.IsValid() && Death.IsValid();
    }
};

/** Significance scoring weights, hysteresis, and tier promotion bounds for Mass NPC admission and embodiment. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcSignificanceConfig {
    GENERATED_BODY()

    /** Score threshold from 0 to 1 to promote an NPC from Tier 0 to Tier 1. Raise to keep more NPCs abstract or lower to simulate finer state earlier. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PromotionThreshold = 0.7f;

    /** Score threshold from 0 to 1 to demote an NPC to a lower tier. Keep below PromotionThreshold to maintain hysteresis and prevent oscillation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DemotionThreshold = 0.3f;

    /** Score threshold from 0.5 to 1 required for Tier 1 to Tier 2 actor embodiment. Raise to spawn actors only for highly urgent or nearby NPCs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.5", ClampMax = "1.0"))
    float Tier2PromotionThreshold = 0.9f;

    /** Extra significance margin from 0 to 0.5 required beyond thresholds before switching tiers. Raise to stop rapid promotion and demotion cycling near boundaries. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0", ClampMax = "0.5"))
    float SignificanceHysteresisMargin = 0.1f;

    /** Weight multiplier on normalized player distance when computing NPC significance, 0 or higher. Raise to favor nearby NPCs over distant narrative actors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0"))
    float ProximityWeight = 0.4f;

    /** Weight multiplier on causal event exposure when computing NPC significance, 0 or higher. Raise to elevate NPCs involved in frequent world events. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0"))
    float EventCountWeight = 0.3f;

    /** Weight multiplier on accumulated emotional pressure when computing NPC significance, 0 or higher. Raise to spotlight distressed or agitated actors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.0"))
    float EmotionalIntensityWeight = 0.3f;

    /** Event count at which the event contribution to significance saturates to 1.0, at least 1. Lower to saturate quickly or raise to differentiate busy actors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "1.0"))
    float EventCountFullScore = 16.0f;

    /** Total accumulated pressure at which emotional intensity contribution saturates to 1.0, at least 0.01. Lower to react sooner or raise to reserve peaks for extreme turmoil. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance", meta = (ClampMin = "0.01"))
    float EmotionalPressureFullScore = 3.0f;

    /** Allow nearby ambient NPCs within spawn distance to request actor embodiment regardless of low narrative score. Disable to embody strictly by score. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance")
    bool bProximityForcesEmbodiment = true;
};

/** Pooling controls for reusing parked embodied NPC actors without repeated SpawnActor and Destroy churn. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEmbodimentPoolConfig {
    GENERATED_BODY()

    /** Reuse parked NPC actors from a per-class free list when released back to Mass. Disable only for debugging cold spawn initialization paths. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool")
    bool bEnableEmbodimentPooling = true;

    /** Maximum pooled actors retained per concrete NPC actor class from 0 to 200. Raise to absorb large crowd swings or set 0 to destroy released actors immediately. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool", meta = (ClampMin = "0", ClampMax = "200"))
    int32 EmbodimentPoolMaxPerClass = 32;

    /** Idle GAS hosts per distinct attack at world start. Higher counts trade memory for faster first use. Zero waits for demand. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool", meta = (ClampMin = "0"))
    int32 WarmHusksPerAttack = 0;

    /** Maximum active GAS husks per player, at least one. Raise for larger fights or lower to reserve time for other players. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool", meta = (ClampMin = "1"))
    int32 HusksPerPlayer = 0;

    /** Total GAS husks on solo and listen hosts, including idle bodies. Raise to support more parties or lower to save memory. Must cover a single player. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool", meta = (ClampMin = "1"))
    int32 HostHuskLimit = 0;

    /** Total GAS husks on a dedicated server, including idle bodies. Raise to support larger groups or lower to save memory. Must cover a single player. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool", meta = (ClampMin = "1"))
    int32 ServerHuskLimit = 0;

    int32 HuskLimit(ENetMode Mode) const {
        if (Mode == NM_Client) return 0;
        return Mode == NM_DedicatedServer ? ServerHuskLimit : HostHuskLimit;
    }
};

/** Ambient settlement Mass entity population radius and per-tick spawn or despawn caps. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPopulationSpawnerConfig {
    GENERATED_BODY()

    /** Cell radius from 1 to 20 used by ambient significance scoring around observers. Settlement residents also respect their dedicated roster and preparation ranges. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float PopulationSpawnRadius = 3.0f;

    /** Hard ceiling on Mass entities permitted per territory cell from 1 to 200. Lower to cap dense towns or raise to accommodate crowded hubs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxEntitiesPerCell = 20;

    /** Maximum lightweight residents tracked inside a single settlement roster from 1 to 512. Raise for metropolis hubs or lower to bound settlement memory. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "512"))
    int32 MaxSettlementResidents = 96;

    /** Maximum new Mass entities created per spawner pass from 1 to 200. Lower to smooth frame spikes during fast player traversal or raise to populate cells sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxSpawnsPerTick = 50;

    /** Maximum distant Mass entities destroyed per spawner pass from 1 to 200. Lower to amortize teardown cost or raise to reclaim slots faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxDespawnsPerTick = 50;
};

/** Wilderness non-civilian spawn budgets, ecology cadence, pack pressure sharing, and herd threat contagion. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcEcologyConfig {
    GENERATED_BODY()

    /** Cell radius from 1 to 20 around each player where wilderness ecology species spawn. Raise for earlier distant spawning or lower to focus near cameras. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float CreatureSpawnRadius = 4.0f;

    /** Cell distance from 1 to 30 beyond any player where wilderness ecology species despawn. Keep above spawn radius to prevent boundary churn. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1.0", ClampMax = "30.0"))
    float CreatureDespawnDistance = 6.0f;

    /** Maximum wilderness ecology spawns executed per tick from 1 to 200. Lower to guard frame time when entering fresh biomes or raise for faster repopulation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxCreatureSpawnsPerTick = 20;

    /** Target wilderness ecology count per biome cell before density scaling from 0 to 50. Set 0 to suppress wilderness spawning or raise for denser wilds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0", ClampMax = "50"))
    int32 MaxCreaturesPerBiomeCell = 6;

    /** Global multiplier from 0 to 4 applied to target biome cell density. Lower to thin encounters or raise to multiply wild pack sizes uniformly. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "4.0"))
    float CreatureSpawnDensityScale = 1.0f;

    /** Seconds between wilderness ecology processor runs, 0.1 to 5. Raise to cut ecology tick CPU cost or lower for faster herd and pack reactions. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.1", ClampMax = "5.0", Units = "s"))
    float CreatureEcologyIntervalSeconds = 0.5f;

    /** Territory cell radius from 0 to 10 within which pack members share pressure state. Raise for coordinated pack aggression or set 0 to keep pressure individual. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "10.0"))
    float PackPressureShareRadius = 2.0f;

    /** Seconds from 1 to 60 for a herd threat state to fade back to calm. Raise for wary lingering herds or lower for short alert windows. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1.0", ClampMax = "60.0", Units = "s"))
    float HerdThreatRecoverySeconds = 8.0f;

    /** Aggression bonus from 0 to 2 applied within territorial den distance. Raise for fierce nest defense or set 0 to ignore den proximity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "2.0"))
    float TerritorialAggressionBoost = 0.3f;

    /** Maximum herd flee contagion propagations processed per ecology run from 1 to 100. Raise to stampede entire herds together or lower to cap tick work. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1", ClampMax = "100"))
    int32 MaxHerdContagionPerTick = 10;
};

/** Faction territory garrison densities, border war multipliers, and patrol role assignments. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTerritoryPatrolConfig {
    GENERATED_BODY()

    /** Cell radius from 1 to 20 around each player populated with faction territory patrols. Raise to populate wider borders or lower for closer skirmish rings. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float TerritoryPatrolSpawnRadius = 3.0f;

    /** Maximum soldiers per controlled territory cell at peak strength from 0 to 50. Raise for heavy military occupation or lower for lighter border patrols. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "0", ClampMax = "50"))
    int32 MaxSoldiersPerControlledCell = 4;

    /** Per-cell probability from 0 to 1 to also spawn a roaming traveler in faction territory. Raise for busier roads or set 0 to reserve patrols strictly for soldiers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float TravelerSpawnChancePerCell = 0.1f;

    /** Gameplay role tag assigned to faction garrison soldiers spawned inside controlled cells. Determines uniform, combat loadout, and AI behavior weights. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (Categories = "NPC.Role"))
    FGameplayTag SoldierRoleTag;

    /** Gameplay role tag assigned to ambient territory travelers spawned inside controlled cells. Guides peaceful road routines and encounter flavor. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (Categories = "NPC.Role"))
    FGameplayTag TravelerRoleTag;

    /** Seconds between territory patrol spawner passes from 0.1 to 5. Raise to space out garrison refills or lower for tighter border responsiveness. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "0.1", ClampMax = "5.0", Units = "s"))
    float TerritoryPatrolSpawnIntervalSeconds = 0.5f;

    /** Maximum territory patrol entities spawned per processor tick from 1 to 200. Raise to stand up armies swiftly or lower to avoid frame hitches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxPatrolSpawnsPerTick = 30;

    /** Garrison multiplier from 1 to 5 for cells bordering a hostile faction territory. Raise to mass defenders along active front lines within per-cell caps. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "1.0", ClampMax = "5.0"))
    float ContestedBorderSoldierMultiplier = 2.0f;
};

/** Inter-settlement caravan and road patrol limits, dead-reckon travel speeds, and role tags. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTravelerConfig {
    GENERATED_BODY()

    /** Maximum new inter-settlement travelers seeded per tick from 1 to 20. Lower to stagger departures or raise to populate trade routes sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "1", ClampMax = "20"))
    int32 MaxTravelersPerTick = 2;

    /** World cap on simultaneous active inter-settlement travelers from 0 to 100. Raise for lively highways or set 0 to pause caravan and patrol departures. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "0", ClampMax = "100"))
    int32 MaxActiveTravelers = 12;

    /** Maximum distance in cells from 1 to 64 between a player and settlement before seeding travelers. Raise for distant route pre-population or lower for local hubs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "1.0", ClampMax = "64.0"))
    float TravelerSpawnPlayerRadiusCells = 8.0f;

    /** Off-screen travel speed in cm/s from 10 to 5000 used to pace unembodied travelers across cells. Match embodied walk speed to prevent handoff speed jumps. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "10.0", ClampMax = "5000.0", Units = "cm/s"))
    float TravelerSpeedCmPerSec = 350.0f;

    /** Maximum route span in cells from 1 to 256 allowed between origin and destination settlements. Lower to favor short hops or raise for continental trade lines. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "1", ClampMax = "256"))
    int32 MaxRouteCellLength = 40;

    /** Fraction from 0 to 1 of seeded travelers generated as merchant caravans instead of armed patrols. Raise for richer commerce or lower for heavier road security. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CaravanPatrolRatio = 0.5f;

    /** Gameplay role tag assigned to merchant caravan travelers seeded between settlements. Drives trade inventory and merchant appearance presets. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (Categories = "NPC.Role"))
    FGameplayTag CaravanRoleTag;

    /** Gameplay role tag assigned to security patrol travelers seeded along inter-settlement roads. Drives armed escort loadouts and patrol postures. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (Categories = "NPC.Role"))
    FGameplayTag PatrolRoleTag;
};

/** Clustered social group spawning radius, chance, and global cap parameters. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicGroupSpawnerConfig {
    GENERATED_BODY()

    /** Territory cell radius from 1 to 20 around each player considered for seeding social groups. Raise for wider ambient groups or lower for tighter proximity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group Spawning", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float GroupSpawnRadius = 3.0f;

    /** Deterministic per-cell chance from 0 to 1 that a settlement cell spawns a social group each cycle. Raise for denser retinues or set 0 to spawn individuals. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group Spawning", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float GroupSpawnChancePerCell = 0.04f;

    /** Maximum new social groups spawned per processor tick from 0 to 50. Lower to spread cluster instantiation across frames or set 0 to block group creation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group Spawning", meta = (ClampMin = "0", ClampMax = "50"))
    int32 MaxGroupSpawnsPerTick = 2;

    /** Global ceiling on simultaneous active social groups from 0 to 200. Raise to keep larger retinue networks active or lower to reserve crowd slots. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group Spawning", meta = (ClampMin = "0", ClampMax = "200"))
    int32 MaxActiveGroups = 16;

    /** Maximum group member Mass entities spawned per tick across all new groups from 0 to 200. Caps burst entity allocation when large retinues initialize. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group Spawning", meta = (ClampMin = "0", ClampMax = "200"))
    int32 MaxGroupMemberSpawnsPerTick = 12;
};

USTRUCT()
struct MYTHIC_API FMythicNpcAgentSettings {
    GENERATED_BODY()

    /** One Mass config adds movement to a record of any kind. Replacing it changes navigation and simulation LOD for all server NPCs. */
    UPROPERTY(EditAnywhere, Category = "Agents")
    TSoftObjectPtr<UMassEntityConfigAsset> Template;

    /** Maximum record projections each frame, above zero. Increase to populate a newly streamed area sooner at higher server cost. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 ProjectionsPerFrame = 0;

    /** Travel in cm between floor samples. Shorter distances fit uneven ground more closely and increase navigation work. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1", Units = "cm"))
    float FloorStride = 0.f;

    /** Maximum nearby surface checks per frame. Raise to match more body slopes to collision instead of the navigation surface. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 FloorChecksPerFrame = 0;

    /** Height difference in cm allowed between a walkable polygon and its collision surface. Keep below the height of a second floor. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1", Units = "cm"))
    float FloorTolerance = 0.f;

    /** Seconds without forward progress before choosing a way around a blockage. Lower values respond faster but request more paths. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "0", Units = "s"))
    float BlockedSeconds = 0.f;

    /** Maximum path starts each server frame, above zero. Raise to shorten queues at a settlement or lower to protect navigation time. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 PathsPerFrame = 0;

    /** Maximum outstanding routes across players, at least one frame of path starts. Lower to limit worker load or raise to tolerate longer queries. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 PathsInFlight = 0;

    /** Seconds before retrying an unavailable route, above zero. Raise to spare blocked tiles work or lower to resume travel sooner after streaming. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "0", Units = "s"))
    float RetrySeconds = 0.f;

    /** Seconds of rest between local walks, zero or more. Longer pauses reduce navigation demand. Scheduled trips take priority. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "0", Units = "s"))
    float RestSeconds = 0.f;

    /** Local walking radius in territory cells, above zero. Raise for longer outings or lower to keep idle NPCs close to their anchor. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "0"))
    float RoamCells = 0.f;

    bool IsValid() const {
        return !Template.IsNull() && ProjectionsPerFrame > 0 && PathsPerFrame > 0 && PathsInFlight >= PathsPerFrame
            && FloorStride >= 1.f && FloorChecksPerFrame > 0 && FloorTolerance >= 1.f && BlockedSeconds > 0.f
            && RetrySeconds > 0.f && RestSeconds >= 0.f && RoamCells > 0.f;
    }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Population"))
class MYTHIC_API UMythicPopulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicPopulationSettings &Get() { return *GetDefault<UMythicPopulationSettings>(); }

    /** Server NPC movement and per-frame navigation limits. Larger budgets reduce waiting and spend more server time. */
    UPROPERTY(Config, EditAnywhere, Category = "Agents")
    FMythicNpcAgentSettings Agents;

    /** One Mass config per NPC spawn or visual purpose. Each entry selects the fragments and tags used by Population. Missing or incompatible entries prevent that template from spawning. */
    UPROPERTY(Config, EditAnywhere, Category = "Population Spawner")
    TMap<EMythicNpcTemplate, TSoftObjectPtr<UMassEntityConfigAsset>> NpcTemplates;

    /** One animation provider per modular skeletal mesh. Add a compatible track to let Mass animate that part or remove it to keep the full appearance. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<USkeletalMesh>, TSoftObjectPtr<UAnimSequenceTransformProviderData>> PartProviders;

    /** One instanced palette material per source material. Add a match to batch that surface with its colours intact or remove it to retain the original body. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<UMaterialInterface>, TSoftObjectPtr<UMaterialInterface>> PaletteMaterials;

    /** Camera distance in cm at which Mass can take over a new body, between exit and maximum distance. Raise to keep detailed bodies longer or lower to batch sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float EnterDistance;

    /** Camera distance in cm for returning a visible instance to its near body, from zero to enter distance. Raise for earlier handoff or lower to avoid repeated swaps. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float ExitDistance;

    /** Furthest camera distance in cm for Mass bodies, at least the enter distance. Raise for longer visibility or lower to reduce rendering and replication work. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float MaxDistance;

    /** Modular bodies per viewer, zero to the view row limit. Raise to batch more equipped NPCs or lower to leave more in their detailed representation. Zero disables this view. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxModularInstancesPerView;

    /** Rows per connection and representation, zero or more. Raise to allow larger view budgets and client acknowledgements or lower to cap server processing per update. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxViewRows;

    /** Idle NPCs the server may retain per representation, zero to the retention row limit. Raise to avoid rebuilding bodies or lower to conserve memory. Zero stops retention. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxRetainedPerView;

    /** Server retention ceiling in rows per representation, zero or more. Raise for larger memory budgets or lower to restrict how many idle NPCs each view can hold. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxRetentionRows;

    /** Stationary preparation radius in cm, from zero to the maximum distance. Raise for earlier server preparation or lower to prepare fewer NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MinPreparationDistance;

    /** Horizontal travel time to anticipate in seconds, zero or more. Raise to prepare NPCs earlier for fast riders or lower to reduce work in transit. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "s"))
    float PreparationLookaheadSeconds;

    /** Preparation ceiling in cm, at least the minimum distance. Raise to anticipate faster travel or lower to cap work during movement. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MaxPreparationDistance;

    /** Maximum preparation time in world seconds, above zero. Raise to allow slower streaming or lower to release stalled NPC requests sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double BodyPreparationTimeout;

    /** World seconds between visibility checks on retiring NPCs, above zero. Raise to trace less often or lower to reclaim unseen bodies sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double BodyVisibilityCheckInterval;

    /** World seconds between resident exchanges and retries at full capacity, above zero. Raise to reduce checks or lower to admit waiting NPCs sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double ResidentExchangeInterval;

    /** Residents checked for visibility per exchange, at least one. Raise to find an unseen replacement faster or lower to limit traces. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MaxResidentVisibilityChecks;

    /** Modular bodies per player, at least one. Nearby players share a crowd. Raise for more bodies or lower to reduce movement and combat work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 ModularBodiesPerPlayer;

    /** Species bodies per player, zero or more. Nearby players share a herd. Raise for denser herds or lower to reduce movement and combat work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0"))
    int32 SpeciesBodiesPerPlayer;

    /** Reactive minds per player, at least one. Raise to score more offscreen NPCs or lower to reduce Decision work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MindsPerPlayer;

    /** Total bodies on a solo or listen host, at least one. Raise to support more separate groups or lower to reserve rendering time. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 HostBodyLimit;

    /** Total bodies on a dedicated server, at least one. Raise for more separate groups or lower to reserve simulation time. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 ServerBodyLimit;

    /** Pending bodies per player, at least one. Raise to overlap more streaming or lower to conserve memory during admission. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 PendingPerPlayer;

    /** Tier promotions and releases per player per frame, at least one. Raise to populate a new area faster or lower to reduce Mass composition work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 PromotionsPerPlayer;

    /** Significance scores per player per census, at least one. Raise for more responsive distant activation or lower to reduce scoring work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 RescoresPerPlayer;

    /** Extra retention radius in territory cells added around active observers before an embodied or releasing NPC body is demoted. Raise to prevent border thrashing or lower to reclaim bodies sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0"))
    float BodyRetentionMarginCells;

    static int32 CrowdLimit();
    bool HasValidAdmission() const;

    /** Placement queries per authority tick, from one to 200. Raise to admit more NPCs in crowded cells or lower to limit navigation and overlap work. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxPlacementValidationsPerTick;

    /** Bodies prepared or made active per player per authority frame, one or more. Raise to admit more NPCs at once or lower for steadier frame times. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "1"))
    int32 MaxBodyWorkPerTick;

    /** NPC facing during movement. Enable movement-driven turning to save transform writes and raise or lower the yaw rate to adjust response speed. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Movement")
    FMythicAgentRotationConfig NPCRotation;

    /** NPC floor queries. Enable continuous checks for immediate stationary updates or disable to save idle sweeps. Player movement is independent. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Movement")
    FMythicAgentFloorConfig NPCFloor;

    /** Timing, streaming budgets, and locomotion blending rules for modular crowd Mass proxies and client acknowledgement views. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicModularPresentationTuning ModularPresentation;

    /** Refresh cadence and asset streaming budgets for species Mass proxies. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicSpeciesPresentationTuning SpeciesPresentation;

    /** Replicated activity, swing, flinch, stagger, and death layer playback configuration for modular Mass viewer rows. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventTuning RowEvents;

    /** Replicated activity, swing, flinch, stagger, and death layer playback configuration for species Mass viewer rows. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventTuning SpeciesRowEvents;

    /** Grazing radius measured forward from the gate. Match the authored footprint. Allow room for the largest animal and a route to the centre. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "1", Units = "cm"))
    float PenRadius = 0.f;

    /** Ground checks in centimetres from the gate, forward and right. Include each fence post and the pasture centre. Extra samples catch smaller ledges and cost one trace each. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TArray<FVector2D> PenSupports;

    /** Vertical ground allowance above and below the gate. Keep it within the buried length of a fence post. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry", meta = (ClampMin = "1", Units = "cm"))
    float PenGroundTolerance = 0.f;

    /** Maximum stock per paddock. Leave room for each species to turn and for newborns to arrive. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "1"))
    int32 PenCapacity = 0;

    /** Gate label and instanced mesh. The public identity contains no keeper or production data. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> PenIdentity;

    /** Interaction height at the gate in centimetres. Place the prompt over the painted board. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry", meta = (ClampMin = "0", Units = "cm"))
    uint16 GateHeight = 0;

    /** Accept a stock item when there is a free place. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TSoftObjectPtr<UMythicContextActionDefinition> StockAction;

    /** Add one feed serving to the least-fed member. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TSoftObjectPtr<UMythicContextActionDefinition> FeedAction;

    /** Breed a pair of the same kind. Both must still be fed. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TSoftObjectPtr<UMythicContextActionDefinition> BreedAction;

    /** Collect the stored produce that fits in the keeper’s inventory. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TSoftObjectPtr<UMythicContextActionDefinition> CollectAction;

    /** Significance scoring weights, hysteresis, and tier promotion bounds for Mass NPC admission and embodiment cycles. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Significance")
    FMythicNpcSignificanceConfig Significance;

    /** Pooling toggles and bounded per-class free-list sizes for reusing parked embodied NPC actors without spawn churn. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Embodiment Pool")
    FMythicEmbodimentPoolConfig EmbodimentPool;

    /** Settlement Mass entity spawn radius, per-cell limits, resident caps, and tick spawn budgets. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Population Spawner")
    FMythicPopulationSpawnerConfig Spawner;

    /** Wilderness ecology spawn budgets, tick intervals, pack pressure sharing, and herd threat recovery parameters. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ecology")
    FMythicNpcEcologyConfig Ecology;

    /** Faction territory garrison densities, border war multipliers, and soldier or traveler role assignments. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Territory Population")
    FMythicTerritoryPatrolConfig Patrol;

    /** Inter-settlement caravan and patrol spawn limits, off-screen travel speeds, and role tag configuration. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Travelers")
    FMythicTravelerConfig Traveler;

    /** Clustered social group spawning radius, chance per cell, and simultaneous group or member allocation caps. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Group Spawning")
    FMythicGroupSpawnerConfig GroupSpawner;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif

    FMythicPopulationPreparation Preparation() const {
        return { MinPreparationDistance, PreparationLookaheadSeconds, MaxPreparationDistance };
    }

    FMythicPopulationView ModularView() const { return View(MaxModularInstancesPerView); }
    int32 RetainedLimit() const { return FMath::Clamp(MaxRetainedPerView, 0, FMath::Max(0, MaxRetentionRows)); }
    bool AcceptsViewRows(int32 Count) const { return Count >= 0 && Count <= MaxViewRows; }

private:
    FMythicPopulationView View(int32 Requested) const {
        return {FMath::Square(EnterDistance), FMath::Square(ExitDistance), FMath::Square(MaxDistance),
            FMath::Clamp(Requested, 0, FMath::Max(0, MaxViewRows))};
    }
};
