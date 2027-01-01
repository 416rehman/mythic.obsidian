// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Stats/MythicStat.h"
#include "Engine/DeveloperSettings.h"
#include "GAS/MythicEffectContext.h"
#include "GameplayTagContainer.h"
#include "MassAbilityProfile.h"
#include "Stats/MythicStatTypes.h"
#include "MythicStatDisplay.generated.h"

class UMythicEffect;
class UMythicStatDefinition;
class UMythicStatSummaryLibrary;
class UTexture2D;
struct FMythicAttributeBreakdown;
struct FMythicAttributeTerm;

enum class EMythicStatTrend : uint8 { Neutral, Better, Worse };

/** Display-ready state for one canonical StatDefinition and the ASC values it addresses. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStatLine {
    GENERATED_BODY()

    /** Canonical gameplay tag identity of the stat represented by this row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayTag StatTag;

    /** Canonical category tag used to group and style this row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayTag CategoryTag;

    /** Localized player-facing stat name. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Label;

    /** Localized explanation of what the stat does. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Description;

    /** Display-ready current value, including pair-aware composition where applicable. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Value;

    /** Display-ready total difference between current and base values for the rendered row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText BonusText;

    /** Bonus text for the row's primary/current attribute before pair-aware composition. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText PrimaryBonusText;

    /** Canonical identity and presentation for a capacity folded into this current-stat row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayTag PairedStatTag;

    /** Gameplay Ability System attribute addressed by PairedStatTag. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStat PairedAttribute;

    /** Canonical formatting rules for the paired capacity value. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStatNumberPresentation PairedNumberPresentation;

    /** Which direction improves the paired capacity, independent of the current balance. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    EMythicStatComparisonDirection PairedComparisonDirection = EMythicStatComparisonDirection::Neutral;

    /** Display-ready current-minus-base delta for the paired capacity stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText PairedBonusText;

    /** Unmodified base value of the row's primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float BaseValue = 0.0f;

    /** Base after permanent equipment affixes and before temporary effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float EquipmentBaseValue = 0.0f;

    /** Live final value of the row's primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float CurrentValue = 0.0f;

    /** CurrentValue minus BaseValue for the row's primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float BonusValue = 0.0f;

    /** EquipmentBaseValue minus BaseValue for the row's primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float EquipmentBonusValue = 0.0f;

    /** CurrentValue minus EquipmentBaseValue for temporary effects on the row's primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float TemporaryBonusValue = 0.0f;

    /** Unmodified base value of the paired capacity stat, or zero when no pair is rendered. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedBaseValue = 0.0f;

    /** Base with equipment of the paired capacity stat, or zero when no pair is rendered. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedEquipmentBaseValue = 0.0f;

    /** Live final value of the paired capacity stat, or zero when no pair is rendered. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedCurrentValue = 0.0f;

    /** PairedCurrentValue minus PairedBaseValue. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedBonusValue = 0.0f;

    /** Equipment-only delta for the paired capacity stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedEquipmentBonusValue = 0.0f;

    /** Temporary-effect delta for the paired capacity stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PairedTemporaryBonusValue = 0.0f;

    /** True when permanent equipment changes either stat represented by this row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bHasEquipmentBonus = false;

    /** True when temporary effects change either stat represented by this row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bHasTemporaryBonus = false;

    /** True when either the primary stat or its rendered pair differs meaningfully from its base value. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bHasBonus = false;

    /** True when the row's primary stat differs meaningfully from its base value. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bPrimaryStatHasBonus = false;

    /** True when the paired capacity stat differs meaningfully from its base value. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bPairedStatHasBonus = false;

    /** Current divided by capacity in the range 0..1, or -1 when this row has no rendered capacity pair. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float BarPercent = -1.0f;

    /** True when the category style requests the primary/high-emphasis row treatment. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bEmphasizeRow = false;

    /** True when the category permits a breakdown of this stat's downstream contributions. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bEnableContributionDrilldown = false;

    /** Canonical formatting rules copied from the stat definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStatNumberPresentation NumberPresentation;

    /** Indicates which numeric direction should be presented as beneficial. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    EMythicStatComparisonDirection ComparisonDirection = EMythicStatComparisonDirection::HigherIsBetter;

    /** A standalone stat granted entirely by gear already shows its bonus in the total. */
    bool IsAllBonus() const;

    /** Mixed gains and losses on a paired resource keep a neutral reading. */
    EMythicStatTrend BonusTrend() const;

    /** Ascending authored order of this row within its category. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    int32 SortOrder = 0;

    /** Gameplay Ability System attribute addressed by this row. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStat Attribute;
};

/** One headline card computed by its authored summary calculation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStatSummaryLine {
    GENERATED_BODY()

    /** Stable gameplay tag identity of the authored headline summary calculation. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayTag SummaryId;

    /** Localized player-facing summary-card heading. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Label;

    /** Display-ready result of the summary calculation. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Value;

    /** Localized explanation of what the summary measures. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Description;

    /** Optional soft icon supplied by the authored summary definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TSoftObjectPtr<UTexture2D> Icon;

    /** Unformatted numeric result of the summary calculation. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float RawValue = 0.0f;
};

/** Project setting for optional data-driven headline summaries; canonical stat identity stays in Stat Definitions. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Stat Sheet"))
class MYTHIC_API UMythicStatDisplaySettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    virtual FName GetCategoryName() const override {
        return FName(TEXT("Game"));
    }

    /** Optional data-driven library that defines the stat sheet's headline summary cards. */
    UPROPERTY(EditAnywhere, Config, Category = "Stat Sheet")
    TSoftObjectPtr<UMythicStatSummaryLibrary> SummaryLibrary;
};

/** One effect listed beneath its source stat on the character sheet. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStatContributionLine {
    GENERATED_BODY()

    /** Localized name of a downstream stat affected by the inspected primary stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Label;

    /** Display-ready amount currently contributed to the downstream stat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FText Value;

    /** Normalized share of the source stat that contributes to this downstream result. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Fraction = 0.0f;

    /** True when diminishing returns reduced this contribution below its undiminished amount. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bDiminished = false;
};

/** Attribute terms that differ only in effect instance and time left, read as one line. */
struct FMythicAttributeTermGroup {
    /** Index of the group's first term in the grouped array; the line prints that term's values. */
    int32 First = INDEX_NONE;

    /** Terms in the group. */
    int32 Count = 0;

    /** Shortest seconds left across the group, or -1 when its effects are infinite. */
    float MinTimeRemaining = -1.0f;

    /** Longest seconds left across the group, or -1 when its effects are infinite. */
    float MaxTimeRemaining = -1.0f;
};

namespace MythicStatDisplay {
    /** Relative benefit in the target stat's units. Zero and unordered stats carry no verdict. */
    MYTHIC_API EMythicStatTrend Trend(float Delta, EMythicStatComparisonDirection Direction);

    /** Rounds a source-unit value into the exact numeric bucket rendered by FormatValue. */
    MYTHIC_API float QuantizeValueToDisplayPrecision(
        float Value,
        const FMythicStatNumberPresentation& Presentation);

    /** Formats a final/base stat value using its canonical StatDefinition presentation. */
    MYTHIC_API FText FormatValue(float Value, const FMythicStatNumberPresentation& Presentation);

    /** Inclusive roll limits in the units of the displayed value. Print the unit once. */
    MYTHIC_API FText FormatRollRange(float Lower, float Upper, bool bBonus,
                                    const FMythicStatNumberPresentation& Presentation);

    /** Formats a signed current-minus-base delta. */
    MYTHIC_API FText FormatBonus(float Delta, const FMythicStatNumberPresentation& Presentation);

    /** A real grant smaller than a comparison increment still has a value. */
    MYTHIC_API FText FormatAward(float Delta, const FMythicStatNumberPresentation& Presentation);

    /** Format-only overloads for summary calculations that do not represent a canonical stat. */
    MYTHIC_API FText FormatValue(float Value, EMythicStatFormat Format);
    MYTHIC_API FText FormatBonus(float Delta, EMythicStatFormat Format);

    /** Derives modifier presentation from a canonical stat, never from an attribute-name heuristic. */
    MYTHIC_API FMythicStatNumberPresentation ResolveModifierPresentation(
        const UMythicStatDefinition& Definition,
        EMassAbilityOperation ModifierOp);

    /** Identity used when folding item-local modifier contributions; distinct from the final stat's baseline. */
    MYTHIC_API float GetModifierContributionIdentity(
        EMassAbilityOperation ModifierOp,
        float FinalStatNeutralValue);

    /** Exact visibility rule for WhenModifiedOrNonNeutral. */
    MYTHIC_API bool ShouldRender(const UMythicStatDefinition& Definition, float BaseValue, float CurrentValue);

    /**
     * Finds the one already-resident Stat Definition for an attribute without loading or inventing semantics.
     * Systems that own a game-instance registry should query that registry directly.
     */
    MYTHIC_API const UMythicStatDefinition* FindResidentDefinition(const FMythicStat& Attribute);

    /** Non-shipping diagnostic only. Shipping presentation defers instead of inventing a stat identity. */
    MYTHIC_API FText GetUnknownStatDiagnostic();

    /** The stat's player-facing name, or the attribute's property name when no Stat Definition is resident. */
    MYTHIC_API FString GetAttributeName(const FMythicStat& Attribute);

    /** An effect's short name: its Blueprint class without the _C suffix, or the object's own name. */
    MYTHIC_API FString DescribeEffectName(const UMythicEffect* Definition);

    /**
     * Who applied an effect, most specific first: a talent and the item carrying it, an ability and its item, an
     * item, an ability and its source object, then the source object. Empty when the context names none of them.
     */
    MYTHIC_API FString DescribeEffectSource(const FMythicEffectContextHandle& Context);

    /** What a modifier reads its magnitude from: a SetByCaller tag leaf or name, or a calculation class. */
    MYTHIC_API FString DescribeModifierFactor(const UMythicEffect* Definition, int32 ModifierIndex);

    /** "permanent" when the shortest time is infinite, otherwise the seconds left as one value or a range. */
    MYTHIC_API FString DescribeTimeRemaining(float MinSeconds, float MaxSeconds);

    /** Groups terms from the same modifier, ability, source object and stacks that count the same way. */
    MYTHIC_API void GroupAttributeTerms(const TArray<FMythicAttributeTerm>& Terms,
                                        TArray<FMythicAttributeTermGroup>& OutGroups);

    /** One ASCII line: the stored value, then the evaluated value, clamp, base and live value where they matter. */
    MYTHIC_API FString DescribeBreakdownSummary(const FMythicAttributeBreakdown& Breakdown, float LiveValue);

    /** ASCII lines in engine order: base, add, increased, divide, more, add final, override, evaluated, clamp. */
    MYTHIC_API void AppendBreakdownLines(const FMythicAttributeBreakdown& Breakdown, float LiveValue,
                                        TArray<FString>& OutLines);
}
