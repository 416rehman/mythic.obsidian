#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "Rewards/LootReward.h"
#include "World/Farming/MythicHusbandryProfile.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcAssignment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcLevelBand.h"
#include "Mass/MythicMassRowEvents.h"
#include "MythicNpcKindDefinition.generated.h"

class UMythicEffect;
class USkeletalMesh;
struct FMythicNpcCombatSpec;
struct FMythicNPCData;
struct FMythicPlacementParams;
class UAnimSequence;
class UBlendSpace;
class UMythicContextActionDefinition;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicRideProfile {
    GENERATED_BODY()

    /** Action offered at an available seat. Leave empty for a kind that cannot carry a rider. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    TObjectPtr<UMythicContextActionDefinition> Action;

    /** Animated bone carrying the rider. Select a bone on the back of the animal. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    FName SeatBone;

    /** Rider capsule relative to the seat bone. Position in centimetres and rotation in degrees before body scaling. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    FTransform Seat = FTransform::Identity;

    /** Seated motion on the shared gameplay skeleton. The modular body and equipment follow this pose. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    TSoftObjectPtr<UAnimSequence> RiderMotion;

    /** Locomotion on the same mesh as the Mass provider, driven by unscaled speed in centimetres per second. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    TSoftObjectPtr<UBlendSpace> Locomotion;

    /** Size of a trained adult relative to the base mesh. Raises the seat, body dimensions and stride together. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding", meta = (ClampMin = "0.01"))
    float Scale = 1.f;

    /** Coat slot on a trained animal. Zero keeps the supplied materials. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding")
    uint8 Coat = 0;

    /** Radius in centimetres around the last stop. Higher values let the animal graze farther afield. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding", meta = (ClampMin = "1", Units = "cm"))
    float RoamRadius = 0.f;

    /** Maximum call distance in centimetres. Keep it within the active navigation radius. */
    UPROPERTY(EditDefaultsOnly, Category = "Riding", meta = (ClampMin = "1", Units = "cm"))
    float CallDistance = 0.f;

    bool IsRideable() const {
        return Action && !SeatBone.IsNone() && Seat.IsValid() && Seat.GetScale3D().Equals(FVector::OneVector)
            && !RiderMotion.IsNull() && !Locomotion.IsNull() && FMath::IsFinite(Scale) && Scale > 0.f
            && FMath::IsFinite(RoamRadius) && RoamRadius > 0.f && FMath::IsFinite(CallDistance) && CallDistance > 0.f;
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcBody {
    GENERATED_BODY()

    double GetViewCosine() const { return FMath::Cos(FMath::DegreesToRadians(PeripheralVisionAngleDegrees)); }

    /** Bind rig for the single mesh or modular outfit. A single mesh must match the animation provider. */
    UPROPERTY(EditDefaultsOnly, Category = "Body")
    TObjectPtr<USkeletalMesh> Rig;

    /** Adult size relative to the supplied rig. Larger bodies have longer strides, reach and collision bounds. */
    UPROPERTY(EditDefaultsOnly, Category = "Body", meta = (ClampMin = "0.01"))
    float Scale = 1.f;

    /** Horizontal collision radius in centimetres at rig scale. Wider bodies need more room on paths and in pens. */
    UPROPERTY(EditDefaultsOnly, Category = "Body", meta = (ClampMin = "1", Units = "cm"))
    float Radius = 0.f;

    /** Vertical half extent at rig scale in centimetres, at least the radius. Used by navigation and hit queries. */
    UPROPERTY(EditDefaultsOnly, Category = "Body", meta = (ClampMin = "1", Units = "cm"))
    float HalfHeight = 0.f;

    /** Rig offset from the ground anchor in centimetres at rig scale. Positive Z lifts a hovering body. */
    UPROPERTY(EditDefaultsOnly, Category = "Body", meta = (Units = "cm"))
    FVector Offset = FVector::ZeroVector;

    /** Speed in cm/s below which braking comes to rest. Raise it to stop creeping sooner. Zero disables the stop threshold. */
    UPROPERTY(EditDefaultsOnly, Category = "Movement", meta = (ClampMin = "0", Units = "cm/s"))
    float StopSpeed = 0.f;

    /** Minimum speed in cm/s when starting a stride. Raise it for quicker starts. Zero disables the start threshold. */
    UPROPERTY(EditDefaultsOnly, Category = "Movement", meta = (ClampMin = "0", Units = "cm/s"))
    float StartSpeed = 0.f;

    /** Maximum rise in cm at rig scale for a jump over a low obstruction. Zero keeps this kind on foot. */
    UPROPERTY(EditDefaultsOnly, Category = "Movement", meta = (ClampMin = "0", Units = "cm"))
    float JumpHeight = 0.f;

    /** Seconds from rest to a full run. Longer times give heavier movement and require more space for avoidance. */
    UPROPERTY(EditDefaultsOnly, Category = "Movement", meta = (ClampMin = "0", Units = "s"))
    float AccelerationSeconds = 0.f;

    /** Fraction of ground slope followed by the mesh. Use zero for upright or airborne movement and one to follow the terrain. */
    UPROPERTY(EditDefaultsOnly, Category = "Movement", meta = (ClampMin = "0", ClampMax = "1"))
    float GroundAlignment = 0.f;

    /** Distance in centimetres at which this kind can notice another NPC. Higher values allow earlier reactions. */
    UPROPERTY(EditDefaultsOnly, Category = "Perception", meta = (ClampMin = "0", Units = "cm"))
    float Sight = 0.f;

    /** Distance in centimetres before contact is lost. Must be at least Sight. */
    UPROPERTY(EditDefaultsOnly, Category = "Perception", meta = (ClampMin = "0", Units = "cm"))
    float LoseSight = 0.f;

    /** Half of the horizontal sight cone, from 0 to 180 degrees, for everybody of this kind without a job that sets its own.
     * Hunters look ahead at about 100, and prey sees almost all around at 160. A wider cone makes it harder to sneak up from behind. */
    UPROPERTY(EditDefaultsOnly, Category = "Perception", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
    float PeripheralVisionAngleDegrees = 90.f;

    /** How this kind sees in the dark and in bad weather, and how well it hears. Curves left empty follow Ordinary in Mythic Knowledge. */
    UPROPERTY(EditDefaultsOnly, Category = "Perception")
    FMythicSenses Senses;

    /** Base threat tier before encounter and world scaling. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (Categories = "AI.Tier"))
    FGameplayTag Tier;

    /** Codex page that receives progress when this kind is discovered or defeated. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (Categories = "Codex.Bestiary"))
    FGameplayTag Bestiary;

    /**
     * This kind's starting stats and the stats that follow from others, read in order.
     * An instant effect overrides stats with fixed starting values, in each stat's own unit. An infinite effect keeps a
     * stat in step with others. Level, tier, assignment and worn gear are added on top.
     * Raising a value here makes every NPC of this kind stronger in every fight, seen or not.
     */
    UPROPERTY(EditDefaultsOnly, Category = "Combat")
    TArray<TSubclassOf<UMythicEffect>> Effects;

    /** Optional affix selection pool. Empty uses the shared default. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat")
    TObjectPtr<UMythicNpcAffixPool> Affixes;

    /** Fraction of base health added for each extra party member. Zero disables this scaling. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (ClampMin = "0"))
    float PartyHealth = 0.f;

    /** Fraction of base damage added for each extra party member. Zero disables this scaling. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (ClampMin = "0"))
    float PartyDamage = 0.f;

    /** Enable for weapon users. Their role must permit combat and their equipped weapon supplies the strike.
     * Leave off for a natural strike or for a kind that cannot attack. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat")
    bool bUseEquippedWeapon = false;

    /** Tags for natural strike bonuses. Include the reach used by combat decisions, such as Ability.Action.Reach.Melee.
     * Leave empty for a kind without a natural strike. Weapons supply their own tags. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (Categories = "Ability.Action"))
    FGameplayTagContainer StrikeTags;

    /** Natural attack distance in centimetres at rig scale. Raise it for longer contact reach. Zero without a strike. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (ClampMin = "0", Units = "cm"))
    float Reach = 0.f;

    /** First contact time in seconds from the start of the natural attack. Must lie inside its clip. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat", meta = (ClampMin = "0", Units = "s"))
    float Windup = 0.f;

    /** Natural attack clip. Its length sets the minimum time before the next attack. */
    UPROPERTY(EditDefaultsOnly, Category = "Combat")
    TObjectPtr<UAnimSequence> Strike;

    /** Death clip from the same rig. Modular outfits use their fitted death response instead. */
    UPROPERTY(EditDefaultsOnly, Category = "Death")
    TObjectPtr<UAnimSequence> Death;

    /** Experience before combat scaling. Zero gives no base award. */
    UPROPERTY(EditDefaultsOnly, Category = "Death", meta = (ClampMin = "0"))
    float Reward = 0.f;

    /** Party credit radius in centimetres. Zero disables shared credit. */
    UPROPERTY(EditDefaultsOnly, Category = "Death", meta = (ClampMin = "0", Units = "cm"))
    float CreditRange = 0.f;

    /** Loot roll for a kill, separate from the materials available through harvesting. */
    UPROPERTY(EditDefaultsOnly, Category = "Death")
    FLootTableOverride Loot;

    void SetDimensions(FMythicPlacementParams& Params) const;
    bool HasAttack() const { return bUseEquippedWeapon || Strike != nullptr; }
    float StrikeDuration() const;
    bool IsValid(bool bModular) const;
};

UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcKindDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** The permanent kind tag, public identity, body and habitat. Population draws from these weights and ranges. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (ShowOnlyInnerProperties))
    FMythicNpcProfile Profile;

    /** Traits shared by every member. Add tags to include this kind in more decision rules and debugger queries. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (Categories = "Npc.Trait"))
    FGameplayTagContainer Traits;

    /** Jobs available to the Director and level designers. Each entry binds a role, faction and public identity to this kind. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (TitleProperty = "Name"))
    TArray<FMythicNpcAssignment> Assignments;

    /** Goods, feeding times and Farming rewards for this kind at a player pen. Wild spawns use none of these. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ShowOnlyInnerProperties))
    FMythicHusbandryProfile Husbandry;

    /** Riding applies to trained members of this kind. Wild members keep their normal behaviour and appearance. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Riding", meta = (ShowOnlyInnerProperties))
    FMythicRideProfile Riding;

    /** Conversation action for this kind. Leave empty for NPCs that cannot talk. Combat suspends conversation. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    TObjectPtr<UMythicContextActionDefinition> TalkAction;

    /** Allowed starting combat levels for this kind across all regions and world tiers. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
    FMythicNpcLevelBand Levels;

    /** Physical dimensions, perception, combat and rewards shared by all individuals of this kind. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Body", meta = (ShowOnlyInnerProperties))
    FMythicNpcBody Body;

    FTransform MeshAtFeet(float Scale) const;
    /** Where the middle of a rider sits on a standing mount, in centimeters from its feet. */
    FVector FindSeat() const;
    FGameplayTag ResolveTier(const FMythicNpcAssignment* Job) const { return Job ? Job->Tier : Body.Tier; }
    FMythicNpcCombatSpec MakeCombatSpec(const FMythicNPCData& Data, bool bUnarmed) const;

    /** Movement and visible variation for a single-mesh body. The role kind uses the modular appearance catalog. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
    FMythicNpcPresentation Presentation;

    EMythicNpcRig Rig() const {
        return Presentation.Provider.IsNull() ? EMythicNpcRig::Modular : EMythicNpcRig::SingleMesh;
    }

    /** True for a kind that can turn a handle and hold a tool. */
    bool HasHands() const { return Rig() == EMythicNpcRig::Modular; }

    static const FPrimaryAssetType PrimaryAssetType;
    virtual void PostLoad() override;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;
    void Validate(FGameplayTag RoleKind, TArray<FString>& Errors) const;

#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
