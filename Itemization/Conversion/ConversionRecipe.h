#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "ConversionTypes.h"
#include "Itemization/MythicDataAsset.h"
#include "Math/RandomStream.h"
#include "ConversionRecipe.generated.h"

class UItemDefinition;
class UMythicItemInstance;
class UTexture2D;
class UProficiencyDefinition;
class FMythicParticipant;

/** What an order started with. It decides how good each piece of it turns out. */
struct FMythicConversionProductContext {
    int32 SnapshotInputLevel = 0;

    int32 SnapshotCrafterProficiencyLevel = 0;

    float SnapshotAvgQualityTierValue = -1.0f;

    float SnapshotMinFreshnessFraction = 1.0f;

    FMythicParticipant *Crafter = nullptr;

    /** Decides every chance of one piece, so loading a save cannot change how it turns out. */
    FRandomStream Rolls;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConversionIngredient {
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    EConversionMatchMode MatchMode = EConversionMatchMode::ExactItem;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="MatchMode == EConversionMatchMode::ExactItem", EditConditionHides))
    TSoftObjectPtr<UItemDefinition> ExactItem = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="MatchMode == EConversionMatchMode::TypeQuery", EditConditionHides))
    FGameplayTagQuery TypeQuery;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1", ClampMax="9999"))
    int32 RequiredAmount = 1;

    // FALSE = catalyst/tool: must be in the pack when the order starts, and stays there.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    bool bConsumed = true;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
    int32 MinItemLevel = 0;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    FGameplayTagContainer RequiredItemTags;

    /** What players read where any fitting item will do, such as "Any metal". An exact item shows its own name instead. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="MatchMode == EConversionMatchMode::TypeQuery", EditConditionHides))
    FText Name;

    // Editor-only readable label for array TitleProperty.
    UPROPERTY(VisibleAnywhere, Transient)
    FString DisplayLabel;

    bool MatchesInstance(const UMythicItemInstance *Inst) const;
    /** True when goods of this kind can do, whatever the level and marks of one item are. */
    bool MatchesKind(const UItemDefinition &Definition, const FGameplayTagContainer &Types) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConversionProduct {
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    EConversionProductMode Mode = EConversionProductMode::Create;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0", ClampMax="1.0"))
    float Probability = 1.0f;

    // ---- Create ----
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Create", EditConditionHides))
    TSoftObjectPtr<UItemDefinition> ItemDefinition = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1", EditCondition="Mode == EConversionProductMode::Create", EditConditionHides))
    int32 Quantity = 1;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Create", EditConditionHides))
    EProductLevelMode LevelMode = EProductLevelMode::FixedLevel;

    // FixedLevel: the product level (FixedLevel mode) OR the BASE level that proficiency scaling adds to (ProficiencyScaled mode).
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite,
        meta=(ClampMin="0", EditCondition="Mode == EConversionProductMode::Create && (LevelMode == EProductLevelMode::FixedLevel || LevelMode == EProductLevelMode::ProficiencyScaled)", EditConditionHides))
    int32 FixedLevel = 1;

    // Item-levels added per crafter proficiency level (ProficiencyScaled mode — the skill is the recipe's CraftingProficiency).
    // ClampMax keeps the scaled product well within int32 (the math is overflow-hardened regardless, but a sane editor
    // range avoids absurd configs).
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite,
        meta=(ClampMin="0", ClampMax="10000", EditCondition="Mode == EConversionProductMode::Create && LevelMode == EProductLevelMode::ProficiencyScaled", EditConditionHides))
    int32 ProficiencyLevelBonus = 1;

    // Upper cap on the proficiency-scaled product level (0 = uncapped).
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite,
        meta=(ClampMin="0", EditCondition="Mode == EConversionProductMode::Create && LevelMode == EProductLevelMode::ProficiencyScaled", EditConditionHides))
    int32 MaxProductLevel = 0;

    // ---- Transform (mutates the consumed input instance in place) ----
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite,
        meta=(Categories="Itemization.Type", EditCondition="Mode == EConversionProductMode::Transform", EditConditionHides))
    FGameplayTag NewItemType;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Transform", EditConditionHides))
    FGameplayTagContainer TagsToAdd;

    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Transform", EditConditionHides))
    FGameplayTagContainer TagsToRemove;

    // Optional def swap. If set AND it changes ItemType, IsDataValid requires NewItemType == TransformToDefinition->ItemType.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Transform", EditConditionHides))
    TSoftObjectPtr<UItemDefinition> TransformToDefinition = nullptr;

    // After the transform applies, fully restore the transformed instance's UDurabilityFragment (clears the broken
    // latch). This lets a Transform product double as a REPAIR job — pair a durable item (the transformed input)
    // with a consumed repair-material ingredient and leave the type/tag fields empty for a pure repair. No-op if the
    // instance has no durability fragment. Transform mode only (repair operates on the held input instance).
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="Mode == EConversionProductMode::Transform", EditConditionHides))
    bool bRepairToFull = false;

    UPROPERTY(VisibleAnywhere, Transient)
    FString DisplayLabel;

    /** What it is, or null for a changed item that keeps its kind. */
    const UItemDefinition *GetDefinition() const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConversionRequirements {
    GENERATED_BODY()

    // Matched against the instigator's GetSchematicsASC() owned tags. Empty => no instigator gate.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    FGameplayTagQuery InstigatorTagQuery;

    // Matched against the station's owned StationTags. Empty => any station.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    FGameplayTagQuery StationTagQuery;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FFuelDefinition {
    GENERATED_BODY()

    /** The item that burns. Its amount comes from the time the order takes, so Required Amount has no effect here. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ShowOnlyInnerProperties))
    FConversionIngredient FuelMatch;

    /** Seconds of work one unit lasts. Higher values make an order need less fuel. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.1", Units="s"))
    float BurnSecondsPerUnit = 4.0f;

    UPROPERTY(VisibleAnywhere, Transient)
    FString DisplayLabel;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConversionProcess {
    GENERATED_BODY()

    /** World seconds one piece takes. The work goes on while the crafter is away or asleep. Zero makes the piece at once. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0", Units="s"))
    float Duration = 3.0f;

    /** Turn on for work over a fire. The crafter's pack then also has to hold one of the Accepted Fuels when the order starts. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    bool bRequiresFuel = false;

    /** What may burn. An order takes the first fuel in this list that the pack has enough of. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(EditCondition="bRequiresFuel", EditConditionHides, TitleProperty="DisplayLabel"))
    TArray<FFuelDefinition> AcceptedFuels;

    // Tie-break among recipes matching the same inputs at a station: higher wins.
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
    int32 Priority = 0;
};

UCLASS(BlueprintType, Blueprintable)
class MYTHIC_API UConversionRecipe : public UMythicDataAsset {
    GENERATED_BODY()

public:
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Display")
    FText DisplayName;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Display", meta=(MultiLine=true))
    FText Description;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Display")
    TSoftObjectPtr<UTexture2D> Icon;

    // Stable identity for this recipe (also the key used by the job queue on the wire). Mod recipes use a Mod.* tag.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Display", meta=(Categories="Itemization.Recipe"))
    FGameplayTag RecipeId;

    // Optional categorization for UI grouping.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Display", meta=(Categories="Itemization.Process"))
    FGameplayTag ProcessCategory;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Inputs", meta=(TitleProperty="DisplayLabel"))
    TArray<FConversionIngredient> Inputs;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Outputs", meta=(TitleProperty="DisplayLabel"))
    TArray<FConversionProduct> Products;

    // ---- Proficiency / progression (the ONE skill this recipe trains) ----
    // Which proficiency this recipe trains. Drives BOTH the ProficiencyScaled product level (crafter's level → output
    // quality) AND the XP awarded on completion. Null = this recipe trains no skill (no scaling, no XP).
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Proficiency")
    TObjectPtr<UProficiencyDefinition> CraftingProficiency = nullptr;

    // XP granted to the crafter's CraftingProficiency on each completed produce cycle. 0 = no XP (conservative default —
    // a recipe opts into training). Requires CraftingProficiency set.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Proficiency", meta=(ClampMin="0"))
    float CraftingXpReward = 0.0f;

    // Anti-grind: once the crafter's level in CraftingProficiency is at or above this, the recipe grants no more XP
    // (you don't master smithing by forging nails forever). 0 = no cap (always grants while CraftingXpReward > 0).
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Proficiency", meta=(ClampMin="0"))
    int32 XpNoGainAtOrAboveLevel = 0;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Requirements", meta=(ShowOnlyInnerProperties))
    FConversionRequirements Requirements;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Recipe|Process", meta=(ShowOnlyInnerProperties))
    FConversionProcess Process;

    bool MatchesStation(const FGameplayTagContainer &StationOwnedTags) const;

    bool MatchesInputs(TConstArrayView<UMythicItemInstance *> InInputs) const;

    /** True when somebody who knows these things may make it at a station with these tags. Why says what they lack. It ignores their materials. */
    bool IsAvailableTo(const FGameplayTagContainer &Known, const UWorld &World, const FGameplayTagContainer &StationTags, FText &Why) const;

    /** The input that each product changes, or no index for a product that is made new. */
    TArray<int32, TInlineAllocator<4>> FindTransformedInputs() const;

    /** Item level of a new product. Proficiency-scaled products are leveled by ComputeProficiencyScaledLevel. */
    static int32 ResolveProductLevel(EProductLevelMode LevelMode, int32 InputLevel, int32 StationLevel, int32 FixedLevel);
    static int32 ComputeProficiencyScaledLevel(int32 CrafterLevel, int32 BaseLevel, int32 PerLevelBonus, int32 MaxLevel);
    static float ComputeCraftingXpReward(float BaseXpPerCraft, int32 Pieces, int32 CrafterLevel, int32 NoGainAtOrAboveLevel);

    virtual void PostProcessProduct(UMythicItemInstance *ProductInstance, const FMythicConversionProductContext &Context) const {}

    virtual bool IsVisibleTo(const FGameplayTagContainer &InstigatorOwnedTags) const { return true; }

    virtual bool PassesDynamicGates(const UWorld &World, FText &OutReason) const { return true; }

#if WITH_EDITOR
    virtual void PostLoad() override;
    virtual void PostEditChangeProperty(struct FPropertyChangedEvent &PropertyChangedEvent) override;
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;

    void RebuildDisplayLabels();
#endif
};
