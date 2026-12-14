#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/DeveloperSettings.h"
#include "MythicPopulationSettings.generated.h"

class UAnimSequenceTransformProviderData;
class UMaterialInterface;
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

    /** Speed in cm/s above which Mass proxies blend from idle to locomotion, zero or more. Raise to ignore tiny drift or lower to animate slow creeps. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0"))
    float IdleSpeedThresholdCmS = 0.f;

    /** Reference movement speed in cm/s mapping to normalized 1.0 locomotion blend-space speed and base play rate, above zero. Adjust to match authored walk/run blend space scale. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1.0"))
    float BlendSpaceMaxSpeedCmS = 0.f;

    /** Maximum locomotion play-rate multiplier when ground speed exceeds BlendSpaceMaxSpeedCmS, at least 1.0. Raise to avoid foot-sliding on sprints or lower to avoid manic animation speed. Read by Mass modular presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1.0"))
    float MaxPlayRate = 0.f;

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
            && FMath::IsFinite(IdleSpeedThresholdCmS) && IdleSpeedThresholdCmS >= 0.f
            && FMath::IsFinite(BlendSpaceMaxSpeedCmS) && BlendSpaceMaxSpeedCmS > 0.f
            && FMath::IsFinite(MaxPlayRate) && MaxPlayRate >= 1.f
            && FMath::IsFinite(LocomotionBlendSeconds) && LocomotionBlendSeconds >= 0.f;
    }
};

/** Refresh cadence and asset streaming limits for non-modular species Mass presentation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSpeciesPresentationTuning {
    GENERATED_BODY()

    /** Seconds between server interest sweeps and local Mass presentation refreshes for species proxies, above zero. Lower for more responsive swaps or raise to reduce CPU cost. Read by species Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float RefreshIntervalSeconds = 0.f;

    /** Cooldown in seconds before retrying a species transform provider asset load after failure or miss, above zero. Raise to reduce repeated async load checks on missing assets. Read by species Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    double ProviderRetrySeconds = 0.;

    /** Maximum species transform provider async loads started during one presentation refresh, at least one. Raise to load varied herds faster or lower to smooth IO spikes. Read by species Mass presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxProviderRequestsPerRefresh = 0;

    bool IsValid() const {
        return FMath::IsFinite(RefreshIntervalSeconds) && RefreshIntervalSeconds > 0.f
            && FMath::IsFinite(ProviderRetrySeconds) && ProviderRetrySeconds > 0.
            && MaxProviderRequestsPerRefresh > 0;
    }
};

/** Layer, sequence, timing, and blending configuration for a single Mass row event playback clip. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicMassRowEventClipTuning {
    GENERATED_BODY()

    /** Preferred transform provider layer index played by this event, zero or higher. Layer 0 replaces base pose; higher indices use manual layers. Read by Mass row event evaluation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 LayerIndex = 0;

    /** Fallback transform provider layer index used when the active provider exposes fewer layers than LayerIndex, zero or higher. Ensures partial providers still animate events. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 FallbackLayerIndex = 0;

    /** Preferred sequence slot index in the transform provider sequence table, zero or higher. Change to select another authored sequence on multi-clip providers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 SequenceIndex = 0;

    /** Fallback sequence slot index used when SequenceIndex is outside the provider sequence array, zero or higher. Keeps events playable on compact providers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 FallbackSequenceIndex = 0;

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
        return LayerIndex >= 0 && FallbackLayerIndex >= 0 && SequenceIndex >= 0 && FallbackSequenceIndex >= 0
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

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Population"))
class MYTHIC_API UMythicPopulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicPopulationSettings &Get() { return *GetDefault<UMythicPopulationSettings>(); }

    /** One animation provider per modular skeletal mesh. Add a compatible track to let Mass animate that part or remove it to keep the full appearance. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<USkeletalMesh>, TSoftObjectPtr<UAnimSequenceTransformProviderData>> PartProviders;

    /** One instanced palette material per source material. Add a match to batch that surface with its colours intact or remove it to retain the original body. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<UMaterialInterface>, TSoftObjectPtr<UMaterialInterface>> PaletteMaterials;

    /** One animation provider per authored species id. Add a compatible track for Mass presentation or remove it to exclude that id from the view. The spawn catalog checks each id. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<uint8, TSoftObjectPtr<UAnimSequenceTransformProviderData>> SpeciesProviders;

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

    /** Species bodies per viewer, zero to the view row limit. Raise to batch more tracked species or lower to reduce instance uploads. Zero disables this view. */
    UPROPERTY(Config, EditAnywhere, Category = "Budgets", meta = (ClampMin = "0"))
    int32 MaxSpeciesInstancesPerView;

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

    /** World seconds between resident exchanges, above zero. Raise to reduce churn or lower to admit nearby residents sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double ResidentExchangeInterval;

    /** Residents checked for visibility per exchange, at least one. Raise to find an unseen replacement faster or lower to limit traces. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MaxResidentVisibilityChecks;

    /** Modular NPC bodies per player, at least one. Raise for fuller crowds or lower to reduce authority movement and combat work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 ModularBodiesPerPlayer;

    /** Species NPC bodies per player, zero or more. Raise for denser herds or lower to reduce authority movement and combat work. */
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

    FMythicPopulationPreparation Preparation() const {
        return { MinPreparationDistance, PreparationLookaheadSeconds, MaxPreparationDistance };
    }

    FMythicPopulationView ModularView() const { return View(MaxModularInstancesPerView); }
    FMythicPopulationView SpeciesView() const { return View(MaxSpeciesInstancesPerView); }
    int32 RetainedLimit() const { return FMath::Clamp(MaxRetainedPerView, 0, FMath::Max(0, MaxRetentionRows)); }
    bool AcceptsViewRows(int32 Count) const { return Count >= 0 && Count <= MaxViewRows; }

private:
    FMythicPopulationView View(int32 Requested) const {
        return {FMath::Square(EnterDistance), FMath::Square(ExitDistance), FMath::Square(MaxDistance),
            FMath::Clamp(Requested, 0, FMath::Max(0, MaxViewRows))};
    }
};
