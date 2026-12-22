
#pragma once

#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Inventory/MythicConsumableRoll.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "ConsumableEffectFragment.generated.h"

UENUM(BlueprintType)
enum class EMythicMagnitudeSource : uint8 {
    Static,
    SetByCaller,
    AttributeBased,
    Custom
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectModifierDisplayData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FGameplayAttribute Attribute;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    TEnumAsByte<EGameplayModOp::Type> ModifierOp = EGameplayModOp::Additive;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    float Magnitude = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    EMythicMagnitudeSource MagnitudeSource = EMythicMagnitudeSource::Static;

    // For SetByCaller
    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FGameplayTag SetByCallerTag;

    // For AttributeBased
    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FGameplayAttribute BackingAttribute;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    float BackingCoefficient = 1.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    bool bIsPercentage = false;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    bool bIsPositive = true;

    FText GetAttributeDisplayName() const;
    FText GetMagnitudeText() const;
    FText GetFormattedText() const;
    FText GetRichText() const;
    FText GetMagnitudeText(UAbilitySystemComponent *ASC, bool bShowContext = false) const;
    FText GetRichText(UAbilitySystemComponent *ASC, bool bShowContext = false) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectDurationDisplayData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    EGameplayEffectDurationType DurationType = EGameplayEffectDurationType::Instant;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    float Duration = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    EMythicMagnitudeSource DurationSource = EMythicMagnitudeSource::Static;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FGameplayAttribute DurationBackingAttribute;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    float DurationBackingCoefficient = 1.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    float Period = 0.0f;

    bool IsPeriodic() const { return Period > 0.0f && DurationType != EGameplayEffectDurationType::Instant; }
    FText GetFormattedText() const;
    FText GetRichText() const;
    FText GetFormattedText(UAbilitySystemComponent *ASC, bool bShowContext = false) const;
    FText GetRichText(UAbilitySystemComponent *ASC, bool bShowContext = false) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectStackingDisplayData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    EGameplayEffectStackingType StackingType = EGameplayEffectStackingType::None;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    int32 StackLimitCount = 0;

    bool CanStack() const { return StackingType != EGameplayEffectStackingType::None && StackLimitCount != 1; }
    FText GetFormattedText() const;
    FText GetRichText() const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEffectDisplayData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    TArray<FMythicEffectModifierDisplayData> Modifiers;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FMythicEffectDurationDisplayData Duration;

    UPROPERTY(BlueprintReadOnly, Category = "Effect")
    FMythicEffectStackingDisplayData Stacking;

    FText GetRichText() const;
    FText GetRichText(UAbilitySystemComponent *ASC, bool bShowContext = false) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConsumableEffectEntry {
    GENERATED_BODY()

    /** Effect applied to the user. Each entry runs in order when the item is used. It can heal, feed, or change stats and grant tags for a set time. A timed effect ends early if the user dies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effect")
    TSubclassOf<UGameplayEffect> GameplayEffectClass;

    /** Positive effect level. Higher levels use higher entries on the effect's scaling curves. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effect", meta = (UIMin = "1"))
    float EffectLevel = 1.0f;

    /** Base amounts in each effect's own units. A recipe can override the same tag for one batch. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effect", meta = (Categories = "SetByCaller"))
    TMap<FGameplayTag, float> SetByCallerMagnitudes;

    /** Optional tooltip for effects whose outcome depends on the player or target. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effect")
    FText DisplayTextOverride;

    const float *FindMagnitude(FGameplayTag Tag, TConstArrayView<FMythicConsumableRoll> Rolls) const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FConsumableEffectConfig {
    GENERATED_BODY()

    /** Show on the healing wheel. Healing alone cannot spend an item at full health. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quick Use")
    bool bHealing = false;

    /** Show on the utility wheel. A meal can also restore food at full health. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quick Use")
    bool bUtility = false;

    /** Stable identity for the saved wheel selection. Change it when the item changes purpose. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quick Use")
    FName QuickUseVariant = NAME_None;

    /** Lower numbers appear first on both wheels. Equal priorities sort by item name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quick Use")
    int32 QuickUsePriority = 0;

    /** One or more effects. The same list drives use and the tooltip. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects")
    TArray<FConsumableEffectEntry> Effects;

    bool IsValid() const;
};

UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UConsumableEffectFragment : public UItemFragment {
    GENERATED_BODY()

public:
    DECLARE_FRAGMENT(ConsumableEffect)

    /** Effect list and wheel settings shared by every item made from this definition. */
    UPROPERTY(EditDefaultsOnly, Category = "Consumable", meta = (ShowOnlyInnerProperties))
    FConsumableEffectConfig ConsumableEffectConfig;

    const FConsumableEffectConfig *GetDefinitionConfig() const;
    const TArray<FMythicConsumableRoll> &GetRolls() const { return Rolls; }
    bool SetRolledMagnitude(FGameplayTag Tag, float Magnitude);
    bool HasValidInstanceData() const;
    virtual bool CanBeStackedWith(const UItemFragment *Other) const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
#if WITH_EDITOR
    virtual bool IsValidFragment(FText &OutErrorMessage) const override;
#endif

    UFUNCTION(BlueprintPure, Category = "Mythic|Consumable")
    static FMythicEffectDisplayData GetEffectDisplayDataFromEntry(const FConsumableEffectEntry &Entry);

    UFUNCTION(BlueprintPure, Category = "Mythic|Consumable")
    static FMythicEffectDisplayData GetEffectDisplayData(TSubclassOf<UGameplayEffect> EffectClass);

    UFUNCTION(BlueprintPure, Category = "Mythic|Consumable")
    FMythicEffectDisplayData GetPrimaryEffectDisplayData() const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Consumable")
    TArray<FMythicEffectDisplayData> GetAllEffectDisplayData() const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Consumable")
    FText GetCombinedRichText() const;

private:
    // The order is part of stack equality and the saved wheel selection.
    UPROPERTY(ReplicatedUsing = OnRep_Rolls, SaveGame)
    TArray<FMythicConsumableRoll> Rolls;

    UFUNCTION() void OnRep_Rolls() { OnRep_ParentItemInstance(); }
};
