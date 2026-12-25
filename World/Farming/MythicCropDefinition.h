#pragma once

#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Rewards/RewardBase.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "MythicCropDefinition.generated.h"

class UProficiencyDefinition;
class UStaticMesh;

/** How one crop grows, looks and pays. The Seed part of an item names the crop that the item plants. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicCropDefinition : public UDataAsset {
    GENERATED_BODY()

public:
    /** The name of the crop for players and designers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop")
    FText DisplayName;

    /** How long each stage of growth lasts, in world seconds on wet soil. One game day is 2,880. The crop is ripe after the last one. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Growth", meta = (ClampMin = "0"))
    TArray<float> StageDurations;

    /**
     * The mesh for each stage and one more for the ripe crop. Its origin stands on the soil. A stage without a mesh shows the one before.
     * The base material needs Used with Instanced Static Meshes.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Growth")
    TArray<TSoftObjectPtr<UStaticMesh>> StageMeshes;

    /** The mesh of a crop that died of drought. Leave it empty to keep the mesh of its last stage. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Growth")
    TSoftObjectPtr<UStaticMesh> WitheredMesh;

    /** Given once for each unit of produce of common quality. Better produce without rewards of its own gives this too. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest")
    FRewardsToGive HarvestRewards;

    /** Given instead when the harvest is Fine. Leave it empty to give the common rewards. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest|Quality")
    FRewardsToGive HarvestRewardsFine;

    /** Given instead when the harvest is Pristine. Leave it empty to give the Fine rewards, or the common ones. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest|Quality")
    FRewardsToGive HarvestRewardsPristine;

    /** Given once when a player clears a crop that died of drought, such as compost. Crops die only when Wither After Dry Seconds is set. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest|Quality")
    FRewardsToGive WitheredHarvestRewards;

    /** The proficiency that this crop trains. Its level also raises the yield and the quality. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest")
    TObjectPtr<UProficiencyDefinition> FarmingProficiency;

    /** Experience for each harvest, zero or more. Raise it for crops that take longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0"))
    float FarmingXPOnHarvest = 10.0f;

    /** Players at this level or above learn nothing more from this crop. Zero lets everybody learn. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0"))
    int32 XpNoGainAtOrAboveFarmingLevel = 0;

    /** Least units of produce from one harvest, before the level of the player adds to it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0"))
    int32 YieldMin = 1;

    /** Most units of produce from one harvest, before the level of the player adds to it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0"))
    int32 YieldMax = 1;

    /** Added share of the yield for each proficiency level. 0.05 gives five percent more produce for each level. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0"))
    float YieldBonusPerFarmingLevel = 0.05f;

    /** The proficiency level a player needs to plant it. Zero lets anyone plant it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Plant", meta = (ClampMin = "0"))
    int32 MinFarmingLevelToPlant = 0;

    /** What kind of crop it is. Beehives count the different kinds around them for better honey. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Plant", meta = (Categories = "Crop.Type"))
    FGameplayTag CropTypeTag;

    /** The seasons in which it can be planted. Empty means all year. A crop that grows already survives the change of season. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Plant", meta = (Categories = "Environment.Season"))
    FGameplayTagContainer AllowedSeasonTags;

    /** A harvest in this season has a better chance of Fine and Pristine produce. Empty means that no season helps. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Plant", meta = (Categories = "Environment.Season"))
    FGameplayTag PreferredSeasonTag;

    /** On lets the same plant grow again after a harvest. Off leaves bare soil. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest")
    bool bRegrowable = false;

    /** The stage a plant goes back to after a harvest. Zero is the first. A higher one ripens sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Crop|Harvest", meta = (ClampMin = "0", EditCondition = "bRegrowable"))
    int32 RegrowToStage = 1;

    /** The stage in which the crop is ripe. */
    UFUNCTION(BlueprintPure, Category = "Crop")
    int32 GetMatureStageIndex() const { return StageDurations.Num(); }

    /** What stands on the soil in a stage. */
    TSoftObjectPtr<UStaticMesh> FindMesh(int32 Stage, bool bWithered) const;
    const FRewardsToGive& FindRewards(EMythicYieldQuality Quality) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
