#pragma once

#include "Character/Appearance/MythicBodyShape.h"
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/DeveloperSettings.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicNpcTemplates.h"
#include "Curves/CurveFloat.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "MythicPopulationSettings.generated.h"

class UAnimSequenceTransformProviderData;
class UDataTable;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMassEntityConfigAsset;
class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;
class USkeletalMesh;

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

/** How far the people of one catalog body frame hold their arms from their clothes.
 * Time is the body mass index and value is the weight of the arms-out pose, from zero to one. A weight of 0.06 holds the arms about 5 degrees further out and 0.17 about 16 degrees. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicArmClearance {
    GENERATED_BODY()

    /** Clearance of a standing person. Raise where hands press into the hips, lower where the arms stick out. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FRuntimeFloatCurve Standing;

    /** Clearance of a person who walks, runs or strikes. Raise where swinging arms pass through the belly or the hips. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FRuntimeFloatCurve Moving;

    bool IsValid() const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcPresentationTuning {
    GENERATED_BODY()

    /** Seconds between local visibility checks, above zero. Lower to reveal newly relevant NPCs sooner at higher CPU cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float RefreshIntervalSeconds = 0.f;

    /** Distance in cm above zero that interrupts interpolation. Lower to snap to the latest pose after shorter jumps. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1.0", Units = "cm"))
    double TeleportDistanceCm = 0.;

    /** Asynchronous mesh, material and animation requests started per refresh, at least one. Raise to stream more appearances at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxLoadsPerRefresh = 0;

    /** New instanced mesh batches per refresh, at least one. Raise to show a wider variety of bodies sooner at higher setup cost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "1"))
    int32 MaxNewBatchesPerRefresh = 0;

    /** Upper bound on interpolation in seconds, above zero. Raise to smooth variable packet timing at the cost of a longer delay. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.01", Units = "s"))
    float MaxInterpolationSeconds = 0.f;

    /** Seconds to blend into a different locomotion clip, zero or more. Raise to smooth pose transitions or use zero to switch immediately. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", Units = "s"))
    float LocomotionBlendSeconds = 0.f;

    /** Position of the seated clip in the animation provider of every outfit part, counted from zero. NPCs on a mount play it. A part
     * without that clip keeps standing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    int32 SeatedSequence = 0;

    /** Seconds to wait before retrying a failed animation provider, above zero. Raise to reduce repeated loading attempts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.1", Units = "s"))
    double ProviderRetrySeconds = 0.;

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

    /** Arm clearance for each catalog body frame, standing and moving. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    TMap<FName, FMythicArmClearance> ArmClearance;

    /** Mass arm clearance response in inverse seconds, above zero. Raise to clear a swing sooner or lower for a softer change. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0"))
    float ArmResponse = 0.f;

    /** A frame without curves keeps its arms as animated. */
    FMythicArmWeights ArmClearanceFor(FName Frame, float BodyMassIndex) const;

    bool IsValid() const {
        return FMath::IsFinite(RefreshIntervalSeconds) && RefreshIntervalSeconds > 0.f
            && FMath::IsFinite(TeleportDistanceCm) && TeleportDistanceCm > 0.
            && MaxLoadsPerRefresh > 0 && MaxNewBatchesPerRefresh > 0
            && FMath::IsFinite(MaxInterpolationSeconds) && MaxInterpolationSeconds > 0.f
            && FMath::IsFinite(LocomotionBlendSeconds) && LocomotionBlendSeconds >= 0.f
            && FMath::IsFinite(ProviderRetrySeconds) && ProviderRetrySeconds > 0.
            && WalkStart >= 0.f && WalkFull > WalkStart && WalkFull <= 1.f
            && RunFull > 0.f && RunFull <= 1.f
            && FMath::IsFinite(WalkResponse) && WalkResponse > 0.f
            && FMath::IsFinite(RunResponse) && RunResponse > 0.f
            && FMath::IsFinite(ArmResponse) && ArmResponse > 0.f
            && HasValidArmClearance();
    }

private:
    bool HasValidArmClearance() const;
};

/** Where the character material reads a body. The names match parameters of M_CharacterAdvanced. */
USTRUCT(BlueprintType)
struct FMythicBodyMaterialParameters {
    GENERATED_BODY()

    /** Texture parameter that receives the shape texture of each mesh. Change it only together with the character material. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Material")
    FName Shapes;

    /** Vector parameter that tells the material how the shape texture is divided. Change it only together with the character material. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Material")
    FName Layout;

    /** Vector parameters for one person's values in order: weight and build, then the packed covers, figure and face. Change them only together with the character material. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Material")
    TArray<FName> Values;

    bool IsValid() const;
};

/** How one person's height divides over legs, back and head. */
struct FMythicStature {
    /** Size of the whole body next to the average of its kind. */
    float Scale = 1.f;
    /** Leg and head sliders that belong to this height. */
    float Legs = 0.f;
    float HeadSize = 0.f;
};

/** How far a person's own tone lightens or darkens the color they were given. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicToneTuning {
    GENERATED_BODY()

    /** Material parameter that holds the brightness: a number, or the blue channel of a color. A wrong name gives everybody the plain color. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone")
    FName Parameter;

    /** Change at the limit of the tone slider, as a share from zero to one. At 0.15 a color gets up to 15 percent lighter or darker. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone", meta = (ClampMin = "0", ClampMax = "1"))
    float Reach = 0.f;
};

/** The neutral cloth worn before gear covers a body part. Hands and feet share the material and use the same mask for nails. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicBaseCloth {
    GENERATED_BODY()

    /** Base part IDs with a garment mask. Leave out bare limbs and every equipped piece. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly) TArray<FName> Parts;
    /** Slot containing the cloth mask on these parts. Other slots retain their original colours. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Slot;
    /** Material vector controlling the garment mask. Must exist on the base and instanced materials. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Parameter;
    /** Packed dye. Red shifts hue by turns, green and blue multiply saturation and value, alpha adds contrast.
     * Raise blue to lighten the cloth on players, previews and NPCs without changing skin. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly) FLinearColor Dye = FLinearColor(0.f, 1.f, 1.f, 0.f);

    void Apply(UMaterialInstanceDynamic& Material, FName PartId, FName MaterialSlot) const;
};

/** How builds spread over a population, and how far each slider may go at a given weight. Every person draws their own values from their seed. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicBodyTuning {
    GENERATED_BODY()

    /** Body mass index in the middle of a population, inside Weight Range. Raise for heavier crowds. Gear and arm poses follow each weight. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weight", meta = (ClampMin = "15", ClampMax = "50"))
    float TypicalWeight = 0.f;

    /** How far weights spread around Typical Weight, as a share of it, zero or more. At 0.17 two in three people are within 17 percent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weight", meta = (ClampMin = "0", ClampMax = "1"))
    float WeightSpread = 0.f;

    /** Share of people drawn evenly from the whole Weight Range, from zero to one. Raise to meet more starved and very heavy people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weight", meta = (ClampMin = "0", ClampMax = "1"))
    float UnusualShare = 0.f;

    /** Lightest and heaviest body mass index in the world. The fitted shapes cover 15, starved, to 50, extremely heavy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weight")
    FVector2f WeightRange = FVector2f::ZeroVector;

    /** Parameter names that hand each body to the character material. A wrong name leaves everybody with the sculpted body. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Material")
    FMythicBodyMaterialParameters Material;

    /** Muscle in the middle of a population, from minus one to one. Raise for a stronger people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build", meta = (ClampMin = "-1", ClampMax = "1"))
    float TypicalMuscle = 0.f;

    /** How far muscle spreads around Typical Muscle, zero or more. Raise for more very weak and very strong people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build", meta = (ClampMin = "0", ClampMax = "1"))
    float MuscleSpread = 0.f;

    /** Weakest and strongest build in the world, within minus one to one. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build")
    FVector2f MuscleRange = FVector2f::ZeroVector;

    /** How far belly, hips, chest, waist, shoulders and seat spread around the average figure, zero or more. Raise for more distinct builds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build", meta = (ClampMin = "0", ClampMax = "1"))
    float FigureSpread = 0.f;

    /** How far every face and hair slider spreads around the average face, zero or more. Raise for more distinct faces. Above 0.6 many sliders sit at their limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build", meta = (ClampMin = "0", ClampMax = "1"))
    float FaceSpread = 0.f;

    /** How far height spreads, as a share of the average, zero or more. At 0.045 two in three people are within 8 cm. Reach, stride and collision follow it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build", meta = (ClampMin = "0", ClampMax = "0.1"))
    float HeightSpread = 0.f;

    /** How far leg length spreads among people of the same height, zero or more. Raise for more people with clearly long or short legs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0", ClampMax = "1"))
    float LegSpread = 0.f;

    /** Leg slider that a difference in height adds, zero or more. At 6.3 a person 10 cm taller has legs about 6 cm longer. Raise to put more of the height into the legs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0"))
    float LegsByHeight = 0.f;

    /** Share of the body height that full legs take from the back. The whole body grows by the same share, so the height stays right. Match it to the leg clips. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0", ClampMax = "0.2"))
    float LegReach = 0.f;

    /** How far head size spreads among people of the same height, zero or more. Raise for more large and small heads. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0", ClampMax = "1"))
    float HeadSpread = 0.f;

    /** Share of a height difference that the head follows, from zero to one. Lower it to keep heads the same size on short and tall people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0", ClampMax = "1"))
    float HeadByHeight = 0.f;

    /** Change in head size at the limit of the head slider, as a share above zero. Match it to the fitted head shape. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stature", meta = (ClampMin = "0.01", ClampMax = "0.5"))
    float HeadReach = 0.f;

    /** How far the brightness of skin, hair and eyes spreads around the given color, zero or more. Raise for more people between the named colors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone", meta = (ClampMin = "0", ClampMax = "1"))
    float ToneSpread = 0.f;

    /** Where the skin slider of a person goes and how far it reaches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone")
    FMythicToneTuning SkinTone;

    /** Where the hair slider of a person goes and how far it reaches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone")
    FMythicToneTuning HairTone;

    /** Where the eye slider of a person goes and how far it reaches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tone")
    FMythicToneTuning EyeTone;

    /** How many spreads a value may lie from the middle, above zero. At 2.2 about one value in forty is drawn again. Raise for rarer, more extreme people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Limits", meta = (ClampMin = "0.5", ClampMax = "4"))
    float SpreadLimit = 0.f;

    /** Share of the muscle, chest, waist, shoulder and seat sliders that shows at each body mass index. Time is the index and value is the share. Keep it low for starved people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Limits")
    FRuntimeFloatCurve MuscleByWeight;

    /** Share of the belly and hips sliders that shows at each body mass index. Time is the index and value is the share. Keep it low for thin people. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Limits")
    FRuntimeFloatCurve FigureByWeight;

    /** Body mass index that full muscle adds when the arms are held clear of the body, zero or more. Raise where strong arms sink into the chest. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Limits", meta = (ClampMin = "0"))
    float MuscleArmWeight = 0.f;

    /** A person always gets the same build. */
    FMythicBodyShape Sample(uint32 Person) const;
    /** The size of the whole body and the sliders that Sample gives this person for it. */
    FMythicStature SampleStature(uint32 Person) const;
    /** Factor for a material parameter that a person's own tone changes. One for all others. */
    float Brightness(const FMythicBodyShape& Body, FName Parameter) const;
    float ShareAt(const FRuntimeFloatCurve& Curve, float BodyMassIndex) const;
    /** The weight that decides how far this person holds their arms out. */
    float ArmWeight(const FMythicBodyShape& Body) const;
    bool IsValid() const;

private:
    float Draw(FRandomStream& Random, float Spread) const;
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

    /** Share of the body's arm clearance kept while this event plays, from zero to one. Lower where the path of the hands matters or raise to keep them out of wide bodies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ArmClearance = 1.f;

    bool IsValid() const {
        return LayerIndex >= 0 && SequenceIndex >= 0 && VariantCount > 0 && VariantCount <= MAX_uint8 + 1
            && FMath::IsFinite(StartSeconds) && StartSeconds >= 0.f
            && FMath::IsFinite(LengthSeconds) && LengthSeconds > 0.f
            && FMath::IsFinite(BlendOutSeconds) && BlendOutSeconds >= 0.f
            && FMath::IsFinite(PeakWeight) && PeakWeight >= 0.f && PeakWeight <= 1.f
            && ArmClearance >= 0.f && ArmClearance <= 1.f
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

    /** Landing response at first ground contact. Leave the length at zero on rigs without a landing clip. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicMassRowEventClipTuning Landing;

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
            && (Landing.LengthSeconds == 0.f || Landing.IsValid())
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

    /** Enable detailed simulation near a viewer even for a low significance score. Disable to rely on the score alone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Significance")
    bool bHydrateNearbyNpcs = true;
};

/** Settlement catchment and admission work per pass. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPopulationSpawnerConfig {
    GENERATED_BODY()

    /** Cell radius from 1 to 20 used by ambient significance scoring around observers. Settlement residents also respect their dedicated roster and preparation ranges. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float PopulationSpawnRadius = 3.0f;

    /** Maximum new Mass entities created per spawner pass from 1 to 200. Lower to smooth frame spikes during fast player traversal or raise to populate cells sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxSpawnsPerTick = 50;

    /** Retirements per population or death pass, from 1 to 200. Lower to smooth frame times or raise to release distant or dead records sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population Spawner", meta = (ClampMin = "1", ClampMax = "200"))
    int32 MaxDespawnsPerTick = 50;
};

/** Population work and group responses for NPCs with a habitat. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcEcologyConfig {
    GENERATED_BODY()

    /** Admissions and retirements per simulation frame, at least one for each. Raise to prepare new regions faster or lower to spread work over more frames. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1"))
    int32 HabitatWorkPerFrame = 20;

    /** Radius in territory cells, 0 to 10. A larger radius spreads alarm farther through a pack. Zero restricts sharing to the same cell. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "10.0"))
    float PackPressureShareRadius = 2.0f;

    /** Seconds from 1 to 60 for a herd threat state to fade back to calm. Raise for wary lingering herds or lower for short alert windows. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "1.0", ClampMax = "60.0", Units = "s"))
    float HerdThreatRecoverySeconds = 8.0f;

    /** Aggression bonus from 0 to 2 applied within territorial den distance. Raise for fierce nest defense or set 0 to ignore den proximity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "2.0"))
    float TerritorialAggressionBoost = 0.3f;
};

/** Faction territory garrison densities, border war multipliers, and patrol role assignments. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTerritoryPatrolConfig {
    GENERATED_BODY()

    /** Cell radius from 1 to 20 around each player populated with faction territory patrols. Raise to populate wider borders or lower for closer skirmish rings. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "1.0", ClampMax = "20.0"))
    float TerritoryPatrolSpawnRadius = 3.0f;

    /** Soldiers at full influence and military strength, zero or more per controlled cell. Higher values increase patrol density before terrain and border pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "0"))
    int32 SoldiersPerControlledCell = 4;

    /** Local garrison scale by biome. Zero prevents patrols, one keeps normal numbers and higher values call for more soldiers. Omitted biomes use one. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "0"))
    TMap<EMythicBiome, float> GarrisonByBiome;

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

    /** Hostile border multiplier from one upward. Larger values call for more soldiers where the frontier is contested. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory Population", meta = (ClampMin = "1.0"))
    float ContestedBorderSoldierMultiplier = 2.0f;

    int32 Garrison(float Strength, float Influence, EMythicBiome Biome, bool bContested) const;
};

/** Route selection, off-screen travel speeds and traveler roles. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTravelerConfig {
    GENERATED_BODY()

    /** Maximum new inter-settlement travelers seeded per tick from 1 to 20. Lower to stagger departures or raise to populate trade routes sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Travelers", meta = (ClampMin = "1", ClampMax = "20"))
    int32 MaxTravelersPerTick = 2;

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

/** Settlement group draws and the work allocated to them each pass. */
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

    /** New group members to process per pass. Zero pauses creation. A larger budget admits more groups. A group larger than the budget arrives together on a fresh pass. */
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

    /** Armed NPCs to prepare each server frame, at least one. Raise to show their equipment sooner at higher CPU cost. Attacks can use any NPC immediately. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 EquipmentPerFrame = 0;

    /** Maximum NPCs that a thread steers or moves before it takes the next ones, above zero. Lower it to share a crowd more evenly between
     * threads. Every part costs a little extra, so very small ones make the server slower. */
    UPROPERTY(EditAnywhere, Category = "Agents", meta = (ClampMin = "1"))
    int32 BlockSize = 0;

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
        return !Template.IsNull() && ProjectionsPerFrame > 0 && EquipmentPerFrame > 0 && BlockSize > 0
            && PathsPerFrame > 0 && PathsInFlight >= PathsPerFrame
            && FloorStride >= 1.f && FloorChecksPerFrame > 0 && FloorTolerance >= 1.f && BlockedSeconds > 0.f
            && RetrySeconds > 0.f && RestSeconds >= 0.f && RoamCells > 0.f;
    }
};

USTRUCT()
struct MYTHIC_API FMythicNpcInspectionSettings {
    GENERATED_BODY()

    static constexpr int32 MarkersPerPacket = MAX_uint8;

    /** NPCs per detail list, at least one. More rows show more neighbours and lengthen the debugger page. */
    UPROPERTY(EditAnywhere, Category = "Inspection", meta = (ClampMin = "1"))
    int32 DetailRows = 0;

    /** Matches to keep when browsing nearby NPCs, at least one. Higher values let the debugger cycle through more matches. */
    UPROPERTY(EditAnywhere, Category = "Inspection", meta = (ClampMin = "1"))
    int32 BrowseRows = 0;

    /** NPC markers per page in keyboard cycle order, 1 to 255. Larger pages send more data to the debugger. */
    UPROPERTY(EditAnywhere, Category = "Inspection", meta = (ClampMin = "1"))
    TArray<int32> MarkerCounts;

    /** Extra filter for NPC markers, browsing and details. Leave empty to use the keyboard filters alone. */
    UPROPERTY(EditAnywhere, Category = "Inspection")
    FGameplayTagQuery Query;

    int32 LargestPage() const { return FMath::Clamp(FMath::Max(MarkerCounts), 1, MarkersPerPacket); }

    bool IsValid() const {
        return DetailRows > 0 && BrowseRows > 0 && !MarkerCounts.IsEmpty()
            && !MarkerCounts.ContainsByPredicate([](int32 Count) { return Count <= 0 || Count > MarkersPerPacket; });
    }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Population"))
class MYTHIC_API UMythicPopulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicPopulationSettings &Get() { return *GetDefault<UMythicPopulationSettings>(); }

    /** Gameplay Debugger filters and page sizes. These change only what the observer sees. */
    UPROPERTY(Config, EditAnywhere, Category = "Inspection", meta = (ShowOnlyInnerProperties))
    FMythicNpcInspectionSettings Inspection;

    /** Server NPC movement and per-frame navigation limits. Larger budgets reduce waiting and spend more server time. */
    UPROPERTY(Config, EditAnywhere, Category = "Agents")
    FMythicNpcAgentSettings Agents;

    /** Base Mass records for NPCs, contact, presentation and sites. Population adds the parts each NPC needs. Missing or incompatible records stop the affected spawns. */
    UPROPERTY(Config, EditAnywhere, Category = "Population Spawner")
    TMap<EMythicNpcTemplate, TSoftObjectPtr<UMassEntityConfigAsset>> NpcTemplates;

    /** One animation provider per modular skeletal mesh. Add a compatible track to let Mass animate that part or remove it to keep the full appearance. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<USkeletalMesh>, TSoftObjectPtr<UAnimSequenceTransformProviderData>> PartProviders;

    /** One instanced palette material per source material. Add a match to batch that surface with its colours intact or remove it to retain the original body. */
    UPROPERTY(Config, EditAnywhere, Category = "Presentation")
    TMap<TSoftObjectPtr<UMaterialInterface>, TSoftObjectPtr<UMaterialInterface>> PaletteMaterials;

    /** Furthest camera distance in cm for relevant NPCs, above zero. Raise for longer visibility at higher rendering cost. */
    UPROPERTY(Config, EditAnywhere, Category = "Distance", meta = (Units = "cm", ClampMin = "0"))
    float MaxDistance;

    /** Stationary preparation radius in cm, from zero to the maximum distance. Raise for earlier server preparation or lower to prepare fewer NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MinPreparationDistance;

    /** Horizontal travel time to anticipate in seconds, zero or more. Raise to prepare NPCs earlier for fast riders or lower to reduce work in transit. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "s"))
    float PreparationLookaheadSeconds;

    /** Preparation ceiling in cm, at least the minimum distance. Raise to anticipate faster travel or lower to cap work during movement. */
    UPROPERTY(Config, EditAnywhere, Category = "Preparation", meta = (ClampMin = "0", Units = "cm"))
    float MaxPreparationDistance;

    /** World seconds between visibility checks on retiring encounter members, above zero. Raise to trace less often or lower to retire unseen NPCs sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0", Units = "s"))
    double BodyVisibilityCheckInterval;

    /** NPC decisions per player per pass, at least one. Raise for faster reactions or lower to reduce work on the game thread. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 MindsPerPlayer;

    /** NPCs per player to promote each frame, at least one. Raise to start detailed simulation sooner or lower to reduce Mass work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 PromotionsPerPlayer;

    /** Distant NPCs per player to recheck for return to ambient simulation each frame, at least one. Raise to release detail faster or lower to reduce Mass work. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "1"))
    int32 DemotionsPerPlayer;

    /** Extra territory cells around viewers for active Mass movement, zero or more. Raise to keep routes active farther away or lower to return to cell travel sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Admission", meta = (ClampMin = "0"))
    float BodyRetentionMarginCells;

    bool HasValidAdmission() const;

    /** Shared client visibility, streaming and gait settings for all NPCs. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicNpcPresentationTuning Presentation;

    /** How the builds of people vary. Each person keeps their own build, and their clothes follow it. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicBodyTuning BodyShapes;

    /** Undyed cloth shared by the fitting room, players and NPCs. Only the named base parts have this colour. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicBaseCloth BaseCloth;

    /** Animation channels by rig layout. Each layout maps the same actions to its provider's clips and layers. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    TMap<EMythicNpcRig, FMythicMassRowEventTuning> AnimationLayers;

    /** Grazing radius measured forward from the gate. Match the authored footprint. Allow room for the largest animal and a route to the centre. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "1", Units = "cm"))
    float PenRadius = 0.f;

    /** Ground checks in centimetres from the gate, forward and right. Include each fence post and the pasture centre. Extra samples catch smaller ledges and cost one trace each. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry")
    TArray<FVector2D> PenSupports;

    /** Vertical ground allowance above and below the gate. Keep it within the buried length of a fence post. */
    UPROPERTY(Config, EditAnywhere, Category = "Husbandry", meta = (ClampMin = "1", Units = "cm"))
    float PenGroundTolerance = 0.f;

    /** Maximum stock per paddock. Leave room for each kind to turn and for newborns to arrive. */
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

    /** Lets players take back what they put down, such as a crafting bench. Its hold time decides how easily that happens by accident. */
    UPROPERTY(Config, EditAnywhere, Category = "Placed Props")
    TSoftObjectPtr<UMythicContextActionDefinition> PackUpAction;

    /** Significance scoring weights, hysteresis, and tier promotion bounds for Mass NPC admission and embodiment cycles. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Significance")
    FMythicNpcSignificanceConfig Significance;

    /** Settlement catchment and work per pass. Settlement density and faction population determine demand. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Population Spawner")
    FMythicPopulationSpawnerConfig Spawner;

    /** Wilderness ecology spawn budgets, tick intervals, pack pressure sharing, and herd threat recovery parameters. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ecology")
    FMythicNpcEcologyConfig Ecology;

    /** Faction territory garrison densities, border war multipliers, and soldier or traveler role assignments. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Territory Population")
    FMythicTerritoryPatrolConfig Patrol;

    /** Eligible trade and patrol routes. Longer routes let an origin reach more destinations. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Travelers")
    FMythicTravelerConfig Traveler;

    /** Draws near settlements. More work per pass admits complete groups sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Group Spawning")
    FMythicGroupSpawnerConfig GroupSpawner;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif

    FMythicPopulationPreparation Preparation() const {
        return { MinPreparationDistance, PreparationLookaheadSeconds, MaxPreparationDistance };
    }

    const FMythicMassRowEventTuning& LayersFor(EMythicNpcRig Rig) const { return AnimationLayers.FindChecked(Rig); }
};
