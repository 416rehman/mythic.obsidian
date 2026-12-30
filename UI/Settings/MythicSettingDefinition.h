
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Styling/SlateBrush.h"
#include "MythicSettingDefinition.generated.h"

/** Units are formatted by the active locale. Unit placement can change with the language. */
UENUM(BlueprintType)
enum class EMythicSettingUnit : uint8 {
    Number,
    Percent,
    Centimetres,
    Degrees,
    /** A whole-number limit. The far right removes the cap, stored by Unreal as zero. */
    FramesPerSecond,
};

/** What the player manipulates. Decides which widget the row uses, nothing else. */
UENUM(BlueprintType)
enum class EMythicSettingControl : uint8 {
    Toggle,
    Select,
    Slider,
    Action,
    Keybind,
};

/**
 * Where the value actually lives. This is what makes a setting authorable: the row does not need code to
 * know how to read or write it, only which of these four doors to knock on.
 */
UENUM(BlueprintType)
enum class EMythicSettingSource : uint8 {
    // A console variable, by name. Covers nearly every graphics setting with no code at all.
    CVar,
    // A UPROPERTY on UMythicUserSettings, by name, reached through reflection.
    Property,
    // An engine scalability group: ViewDistance, Shadows, GlobalIllumination, Reflections, Textures,
    // Effects, PostProcess, Foliage, Shading.
    Scalability,
    // Resolution, window mode, key rebinding - the handful that genuinely cannot be expressed generically.
    Special,
    // A host-set rule on AMythicGameState, by tag name. Read through the GameState resolver, written through the
    // owning controller's server RPC; never touches UMythicUserSettings.
    SessionRule,
};

/** One entry in a Select control. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSettingOption {
    GENERATED_BODY()

    /** Localized text shown for this option in the setting row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FText Label;

    // The value written to the source when this option is chosen.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float Value = 0.0f;

    /**
     * Extra console variables set alongside the main one when this option is chosen. This is how a profile
     * rides an option - picking GTAO also sets its angle count and filter - without a line of code.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    TMap<FName, float> ExtraCVars;

    /** Named requirement this option needs. Unmet, the option is not offered at all. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (Categories = "Settings.Requires"))
    FGameplayTag Requires;

    /**
     * Marks the canonical default when multiple options share a primary value and differ by companion cvars.
     * Unique-value option lists may omit this; catalog validation rejects ambiguous defaults.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    bool bIsDefault = false;
};

/**
 * One authored setting. Adding a setting to the game is adding one of these to the catalog: no C++, no
 * hand-written row, and nothing that can silently fail to appear.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSettingDefinition {
    GENERATED_BODY()

    /** Localized player-facing name shown in the setting row. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FText Label;

    /** Shown for the focused row. Say what it does and what it costs, in plain English. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (MultiLine = true))
    FText Description;

    /** The tab this belongs to. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (Categories = "Settings.Category"))
    FGameplayTag Category;

    /** The sub-heading within the tab, so a tab reads as sections rather than a list. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FText Group;

    /** Presentation control used to edit the value; it does not decide where the value is stored. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    EMythicSettingControl Control = EMythicSettingControl::Select;

    /** Data backend read and written by the generic settings access layer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    EMythicSettingSource Source = EMythicSettingSource::CVar;

    /** The cvar name, property name, scalability group, or special key - whichever Source names. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FName SourceName;

    /** Options in display order. Toggles with no authored options use Off and On. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    TArray<FMythicSettingOption> Options;

    /** Slider only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float MinValue = 0.0f;

    /** Highest value a slider can author. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float MaxValue = 1.0f;

    /** Smallest controller/keyboard nudge applied to a slider. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (ClampMin = "0.001"))
    float StepSize = 0.05f;

    /** Unit shown and accepted by the number field. FPS also reserves a stop for zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    EMythicSettingUnit DisplayUnit = EMythicSettingUnit::Number;

    /** Text at the zero end stop. Explain what happens when this frame cap is removed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (EditCondition = "DisplayUnit == EMythicSettingUnit::FramesPerSecond", EditConditionHides))
    FText UncappedLabel;

    /** Fraction of slider travel between the fastest finite rate and zero. Increasing it makes the last stop easier to hit. */
    UPROPERTY(EditAnywhere, Category = "Setting", meta = (ClampMin = "0.01", ClampMax = "0.25", EditCondition = "DisplayUnit == EMythicSettingUnit::FramesPerSecond", EditConditionHides))
    float EndStopWidth = .06f;

    /** Number of directional repeats before moving in bursts of this many frames. Higher values give more time for single steps. */
    UPROPERTY(EditAnywhere, Category = "Setting", meta = (ClampMin = "1", EditCondition = "DisplayUnit == EMythicSettingUnit::FramesPerSecond", EditConditionHides))
    int32 QuickStep = 5;

    /** Repeats before the fastest stride, in frames per press. Keep this above QuickStep for faster long adjustments. */
    UPROPERTY(EditAnywhere, Category = "Setting", meta = (ClampMin = "1", EditCondition = "DisplayUnit == EMythicSettingUnit::FramesPerSecond", EditConditionHides))
    int32 LongStep = 20;

    /** Number of fractional digits printed for a numeric setting. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (ClampMin = "0", ClampMax = "3"))
    int32 DisplayDecimals = 0;

    /** Multiplies the stored value for display only, so a 0..1 stored value can read as 0..100. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float DisplayScale = 1.0f;

    /**
     * Added to the stored value BEFORE DisplayScale, so a range that does not start at zero can still read
     * as a percentage: display gamma 1.8..2.6 with Bias -1.8 and Scale 125 reads 0..100%.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float DisplayBias = 0.0f;



    /** Named requirement for the whole row. Unmet, the row is shown disabled rather than hidden. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (Categories = "Settings.Requires"))
    FGameplayTag Requires;

    /** The value Restore Defaults returns this to. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    float DefaultValue = 0.0f;

    /** Optional in-game mark printed next to the control it identifies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FSlateBrush Symbol;

    float EffectiveDisplayScale() const { return DisplayScale != 0.f ? DisplayScale : 1.f; }
    float SliderPosition(float Value) const;
    float SliderValue(float Position) const;
    float StepValue(float Value, int32 Steps, int32 Repeats = 0) const;
    TArray<FMythicSettingOption> GetOptions() const;
};

/** A tab, and the order its groups appear in. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSettingCategory {
    GENERATED_BODY()

    /** Gameplay-tag identity used by setting definitions to join this category. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting", meta = (Categories = "Settings.Category"))
    FGameplayTag Id;

    /** Localized label shown on the category rail. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    FText Label;

    /** Print beside this category on the title and in play. Use the same mark for the same destination. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    TObjectPtr<class UMaterialInterface> Print;

    /** Group order within this tab. A group not listed here falls to the end in authoring order. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Setting")
    TArray<FText> GroupOrder;
};

/**
 * Every setting in the game, as data. The settings screen renders whatever this holds, so adding a setting
 * is an edit here and nothing else - which is the whole point: a setting that exists cannot fail to appear.
 */
UCLASS(BlueprintType)
class MYTHIC_API UMythicSettingsCatalog : public UDataAsset {
    GENERATED_BODY()

public:
    /** Ordered category rail authored for this settings catalog. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings")
    TArray<FMythicSettingCategory> Categories;

    /** Complete data-driven setting set rendered by the settings screen. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings")
    TArray<FMythicSettingDefinition> Settings;

    /** Settings in this category, in authored order. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    TArray<FMythicSettingDefinition> GetSettingsInCategory(FGameplayTag CategoryId) const;

    UMythicSettingsCatalog *CreatePersonalView(UObject *Owner) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;
#endif
};
