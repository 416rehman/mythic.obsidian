// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Itemization/MythicDataAsset.h"
#include "Stats/MythicStat.h"
#include "Stats/MythicStatTypes.h"
#include "MythicStatDefinition.generated.h"

/** One stat: how it starts, what limits it and how players see it. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicStatDefinition : public UMythicDataAsset {
    GENERATED_BODY()

public:
    /** Stable, non-localized name used by designers, validation logs, and content tooling. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
    FName DeveloperName;

    /** Internal explanation of what the stat represents and where it is expected to be used. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity", meta = (MultiLine = true))
    FString DesignerPurpose;

    /** Version of gameplay-relevant stat semantics, incremented when those semantics change. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Identity")
    int32 Revision = 1;

    /** Version of player-facing stat presentation, incremented when display data changes. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Identity")
    int32 PresentationRevision = 1;

    /** Names the stat everywhere: in gear, effects, saves and code. One stat has one definition. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat", meta = (Categories = "Stat.Attribute"))
    FGameplayTag StatTag;

    /** Who decides the value. A balance is spent and regained by the body, and is paired with its capacity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value")
    EMythicStatSource Source = EMythicStatSource::Built;

    /** Every character starts with this, in the stat's own units. Default effects, rewards and gear change it from there. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value", meta = (EditCondition = "Source != EMythicStatSource::Balance", EditConditionHides))
    float DefaultValue = 0.0f;

    /** Turn on to stop the stat from falling below Minimum. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value", meta = (InlineEditConditionToggle))
    bool bHasMinimum = false;

    /** The lowest value anyone reads, in the stat's own units. Raising it protects characters from strong penalties. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value", meta = (EditCondition = "bHasMinimum"))
    float Minimum = 0.0f;

    /** Turn on to stop the stat from rising above Maximum. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value", meta = (InlineEditConditionToggle))
    bool bHasMaximum = false;

    /** The highest value anyone reads, in the stat's own units. A chance ends at 1. Lowering it caps every build. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value", meta = (EditCondition = "bHasMaximum"))
    float Maximum = 1.0f;

    /** Another stat this one can never exceed, such as Max Cooldown Reduction. Leave it empty for no such limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value")
    FMythicStat LimitedBy;

    /** On, anything outside the limits is lost. Off, gear above a limit is kept, so a later penalty uses up the excess first. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Value")
    bool bLimitBase = false;

    /** Localized player-facing name used on stat sheets, affixes, and tooltips. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FText DisplayName;

    /** What the stat does, in the player's words. The stat sheet and tooltips show it under the name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation", meta = (MultiLine = true))
    FText Description;

    /** Category definition that controls this stat's grouping, order, and category-level presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat")
    FMythicStatCategoryDefinitionHandle Category;

    /** Ascending order of this stat within its category on the stat sheet. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    int32 SheetOrder = 0;

    /** How to write the numbers of this stat and affix values that target it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    FMythicStatNumberPresentation NumberPresentation;

    /** Defines whether increases, decreases, or neither direction should be presented as beneficial. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat")
    EMythicStatComparisonDirection ComparisonDirection = EMythicStatComparisonDirection::HigherIsBetter;

    /** Baseline value treated as unmodified for visibility and comparison presentation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat")
    float NeutralValue = 0.0f;

    /** Rule controlling whether this stat is included in the data-driven stat sheet. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    EMythicStatSheetVisibility SheetVisibility = EMythicStatSheetVisibility::Always;

    /** Optional role used to render a current value and capacity definition as one paired stat row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat")
    EMythicStatPairRole PairRole = EMythicStatPairRole::None;

    /** Other stat definition in this current/capacity pair; both definitions must reference each other. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat",
              meta = (EditCondition = "PairRole != EMythicStatPairRole::None", EditConditionHides))
    FMythicStatDefinitionHandle PairedStat;

    /** Allows affix definitions to target this stat; disable it for a stat the game writes itself. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stat")
    bool bCanBeAffixTarget = false;

    bool IsResourceBalance() const { return Source == EMythicStatSource::Balance; }
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

    EMythicStatFormat GetNumberFormat() const {
        return NumberPresentation.Format;
    }

    /** Runtime-safe local validation used by both editor validation and the compiled registry. */
    bool AppendValidationErrors(TArray<FText>& OutErrors) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
};
