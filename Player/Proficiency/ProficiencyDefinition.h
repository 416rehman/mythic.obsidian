#pragma once

#include "CoreMinimal.h"
#include "Stats/MythicStat.h"
#include "GAS/MythicEffectContext.h"
#include "Engine/DataAsset.h"
#include "MassAbilityProfile.h"
#include "Rewards/RewardBase.h"
#include "Stats/MythicStatTypes.h"
#include "ProficiencyDefinition.generated.h"
class URewardBase;

const float STARTING_XP = 100.0f;

/** Typed permanent-stat target and end-of-track tuning goal for generated proficiency rewards. */
USTRUCT(BlueprintType, Blueprintable)
struct FAttributeGoal {
    GENERATED_BODY()

    FAttributeGoal();

    FAttributeGoal(FMythicStatDefinitionHandle InStatDefinition,
                   float InGoal,
                   EMassAbilityOperation InModifier);

    /** Canonical Stat Definition improved by the generated permanent milestone rewards. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Goal")
    FMythicStatDefinitionHandle TargetStat;

    /**
     * Total this track adds to the stat by its last level, shared evenly between its rewards. Use the stat's own unit: points
     * for Armor or Max Health, a fraction for a chance or percentage. 0.5 on Critical Hit Chance adds 50%.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Goal")
    float Goal = 0.0f;

    /** Permanent-stat operation applied by each generated reward. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attribute Goal")
    EMassAbilityOperation Modifier = EMassAbilityOperation::AddBase;
};

/** Authored milestone presentation and reward templates placed onto the compiled proficiency track. */
USTRUCT(BlueprintType, Blueprintable)
struct FMilestone {
    GENERATED_BODY()

    /** Level that earns this mark. Zero places it automatically. Higher levels delay both the seal and the grant.
     * Keep the levels in rising order through Max Level. Level one is a starting title only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Milestone", meta = (ClampMin = "0"))
    int32 Level = 0;

    /** Player-facing milestone icon shown in track previews and reward callouts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Milestone")
    TSoftObjectPtr<UTexture2D> Icon;

    /** Localized player-facing milestone name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Milestone")
    FText Name;

    /**
     * Reward templates cloned into transient runtime instances when this milestone is compiled. Attribute reward
     * identity derives from this authored milestone index and reward slot, so balance-driven level placement can move.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Milestone")
    TArray<URewardBase *> Rewards;
};

/** Primary Data Asset that owns the complete semantic, progression, presentation, and reward design for one track. */
UCLASS(BlueprintType, Blueprintable)
class MYTHIC_API UProficiencyDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    UProficiencyDefinition();

    /** Returns the registered typed identity used by persistence and data-driven proficiency discovery. */
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

    /** Localized player-facing name of this proficiency track. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track")
    FText Name;

    /** Localized explanation of what advances this track and what mastery provides. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track")
    FText Description;

    /**
     * The track's own mark -- the pick for Mining, the sickle for Harvesting. Shown on the track's row and at the
     * head of its rail, so a player finds a trade by its tool rather than by reading twelve names.
     *
     * Soft, and loaded by the page when it opens rather than per row: a TryLoad on a recycled row is a synchronous
     * disk hitch mid-scroll.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track")
    TSoftObjectPtr<UTexture2D> Icon;

    /** Unique gameplay tag for this trade. Use it to group the road and match its painting and announcements.
     * Talents use this same tag to recognise the work that paid XP. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track")
    FGameplayTag TrackTag;

    /**
     * The stat definition that holds this track's XP. Its paired capacity holds the most XP the track can have. Levels,
     * saves, the overall level and stats that grow with level all read these two.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Rewards")
    FMythicStatDefinitionHandle ProgressStat;

    /** Optional marks in level order. Leave empty for ordinary gains only. Assign at most one mark per level. A mark can have several rewards. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Rewards")
    TArray<FMilestone> KeyMilestones;

    /** Permanent stat shares in repeating order. Each goal is divided among its levels. The opening level never pays a reward. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Rewards")
    TArray<FAttributeGoal> AttributeGoals;

    /** Highest attainable level, at least one. Raising this spreads the same goals and automatic milestones over more levels. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Balancing")
    int32 MaxLevel = 30;

    /** Positive multiplier for successive XP costs. One keeps costs flat. Higher rates make later levels
     * more expensive. For long tracks check the last XP threshold before publishing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Balancing")
    float GrowthRate = 1.2f;

    /** Baseline XP for one representative action before reward percentage, level, and player bonuses are applied. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Balancing")
    float BaseXPPerAction = 10.0f;

    /**
     * How much this track counts towards the overall level, zero or higher. The overall XP is the weighted average of every
     * track, so 2 counts twice as much as 1. Raising it makes this work level the character faster and the other tracks slower.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proficiency Track | Balancing", meta = (ClampMin = "0"))
    float OverallWeight = 1.0f;

    /** The track whose XP this stat holds. Null for every other stat. */
    static const UProficiencyDefinition *FindByProgressAttribute(const FMythicStat &Attribute);

    /** The stat definition that holds this track's XP, or null when the asset names none. */
    const UMythicStatDefinition *GetProgressStatDefinition() const;

    /** The stat that holds this track's XP. Invalid when Progress Stat is empty. */
    FMythicStat GetProgressAttribute() const;

    /** The stat that holds the most XP this track can have. */
    FMythicStat GetProgressCapacityAttribute() const;

    /** Returns the chosen level or the automatic position counted back from mastery. Zero for an invalid index. */
    int32 GetMilestoneLevel(int32 KeyMilestone) const;

    /** Both the editor and the grant path check the same sequence before using its levels. */
    bool HasOrderedMilestones() const;
    bool HasReachableMastery() const;

    /** First milestone at or after a level. Returns the array length beyond the final mark. */
    int32 FirstMarkAt(int32 Level) const;

    /** Returns the XP cost to advance from Level to Level + 1 using the definition's progression curve. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track")
    static float CalcXPCostForLevelUp(int32 Level, const UProficiencyDefinition *ProficiencyDefinition);

    /** Returns total lifetime XP required to reach Level; level one always starts at zero XP. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track")
    static float CalcCumulativeXPForLevel(int32 Level, const UProficiencyDefinition *ProficiencyDefinition);

    /** Converts lifetime XP into the clamped level reached on the supplied proficiency definition. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track")
    static int32 CalcLevelAtXP(float XP, const UProficiencyDefinition *ProficiencyDefinition);

    /** Returns non-negative XP still required to reach TargetLevel from the supplied lifetime XP. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track")
    static float CalcXPRemainingForLevel(float CurrentXP, int32 TargetLevel, const UProficiencyDefinition *ProficiencyDefinition);

#if WITH_EDITOR

public:
    /** Validates progression tuning and every typed permanent-stat reward target. */
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;

    /** Builds a designer-facing level and cumulative-XP table for auditing this asset's progression curve. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track | Debug")
    FString GetProgressionBreakdown() const;

    /** Estimates real time to maximum level at a constant positive action rate for balance review. */
    UFUNCTION(BlueprintCallable, Category = "Proficiency Track | Debug")
    FString GetTimeToMaxLevelEstimate(float ActionsPerMinute = 1.0f) const;

    virtual void PostEditChangeProperty(FPropertyChangedEvent &PropertyChangedEvent) override;
#endif
};
