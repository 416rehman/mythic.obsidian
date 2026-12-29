
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "MythicSettingAccess.generated.h"

class APlayerController;
class ULocalPlayer;

/**
 * Reads and writes an authored setting without knowing what it is.
 *
 * This is what makes the catalog work: four generic doors - console variable, reflected property,
 * scalability group, and a short list of genuine specials - cover every setting in the game. Adding a
 * setting becomes a data edit, and a setting that exists in the catalog cannot fail to reach the screen.
 * Hand-written rows could: the ambient occlusion setting had working backing and no row for hours,
 * and nothing could detect it.
 */
UCLASS()
class MYTHIC_API UMythicSettingAccess : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /** Current raw value in the units the source stores. Falls back to DefaultValue when the source is missing. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static float ReadValue(const FMythicSettingDefinition &Def);

    /** Preview a buffered value without committing it to the player's preferences. */
    static float ReadPreview(FName Name, float Saved);

    /** Stages a raw value for Apply; writing the committed value again removes that setting from the dirty set. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    static void WriteValue(const FMythicSettingDefinition &Def, float Value);

    /** The option index a Select currently sits on, or INDEX_NONE when it has no options. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static int32 ReadOptionIndex(const FMythicSettingDefinition &Def);

    /** Chooses an option by index, applying the extra cvars that ride with it. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    static void WriteOptionIndex(const FMythicSettingDefinition &Def, int32 Index);

    /** Options this machine can actually use, in order. Unmet requirements are dropped, not offered greyed. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static TArray<FMythicSettingOption> GetAvailableOptions(const FMythicSettingDefinition &Def);

    /** Whether a named requirement is met. An unknown tag is MET, so a typo shows a working row. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static bool IsRequirementMet(FGameplayTag Requirement);

    /** True when this setting's hardware or platform requirement is currently satisfied. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static bool IsSettingAvailable(const FMythicSettingDefinition &Def);

    /** The player-facing string for the current value, honouring DisplayFormat and DisplayScale. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static FText GetDisplayText(const FMythicSettingDefinition &Def);

    /** The same units for the track preview, saved value and optional suffix on keyboard input. */
    static FText FormatNumber(const FMythicSettingDefinition &Def, float Raw);
    static TOptional<float> ParseNumber(const FMythicSettingDefinition &Def, FString Input);

    /** True when the value is its authored default, so a row can mark itself as changed. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static bool IsAtDefault(const FMythicSettingDefinition &Def);

    /** Stages this setting's authored default, including a select option's companion cvar profile. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    static void StageDefault(const FMythicSettingDefinition &Def);

    /** Stages every authored default; Apply commits them and Cancel can still discard them. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    static void RestoreDefaults(const UMythicSettingsCatalog *Catalog);

    /** True when at least one catalog entry currently differs from its authored default, including staged values. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    static bool HasNonDefaultValues(const UMythicSettingsCatalog *Catalog);

    /** Whether the source this setting names actually resolves. Validation uses this to catch dead settings. */
    static bool ResolvesSource(const FMythicSettingDefinition &Def, FString &OutWhy);

    /**
     * The controller whose session a SessionRule row reads and writes: its world's GameState for the value, its
     * PlayerState for the admin bit. Kept per local player, so two screens in one process never overwrite each
     * other; the most recently set entry answers reads. The settings screen sets it on activation and clears its own
     * entry on deactivation; with no context the admin requirement fails closed and values fall back to the
     * authored defaults.
     */
    static void SetSessionContext(APlayerController *Controller);

    /** Drops the entry this controller registered. Another local player's open screen keeps its own. */
    static void ClearSessionContext(const APlayerController *Controller);

    /** Drops every entry. */
    static void ClearSessionContext();

    static APlayerController *GetSessionContext();

    /** The rule tag a SessionRule row names, or an invalid tag for any other source. */
    static FGameplayTag GetSessionRuleTag(const FMythicSettingDefinition &Def);

    /** True for Settings.Requires.SessionAdmin, the one requirement answered by the session rather than the machine. */
    static bool IsSessionAdminRequirement(FGameplayTag Requirement);

    /**
     * Staging, so a settings screen is a proposal and NOTHING reaches the game until Apply.
     *
     * A change is buffered: the row shows the value you picked, the renderer never hears about it. Apply
     * replays every buffered change for real and saves; leaving discards them. That is what makes the
     * screen safe to explore - and it is also why changing a heavy setting no longer hitches, because
     * stepping through five quality levels now costs five map writes rather than five scalability
     * rebuilds.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    static void BeginStaging();

    /** True once anything has been changed and not yet committed. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool HasStagedChanges();

    static bool OnlyCameraAndScaleChanged();
    static bool HasLocalChanges();
    static bool IsPartySuspended(const FMythicSettingDefinition &Def);

    /** Keep everything currently previewing. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    static void CommitStaged();

    /** Put every previewed setting back to the value it had when the screen opened. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    static void RevertStaged();

    /** The value a row should display: the buffered one if the player changed it, else the live one. */
    static float ReadCommittedValue(const FMythicSettingDefinition &Def);

private:
    /** The live value, ignoring anything buffered. */
    static float ReadValueUncached(const FMythicSettingDefinition &Def);

public:

private:
    /** One buffered change, holding enough to replay it for real on Apply. */
    struct FPending {
        FMythicSettingDefinition Def;
        float Value = 0.0f;
        FMythicSettingOption Option;
        bool bHasOption = false;
    };

    /** Source name -> what the player asked for. Nothing here has touched the game yet. */
    static TMap<FName, FPending> PendingChanges;

    static TMap<TWeakObjectPtr<ULocalPlayer>, TWeakObjectPtr<APlayerController>> SessionContexts;

    /** The entry reads resolve through: the local player whose screen was set most recently. */
    static TWeakObjectPtr<ULocalPlayer> ActiveSessionPlayer;

    /** The real write. Only Apply calls this. */
    static void ApplyValueForReal(const FMythicSettingDefinition &Def, float Value);

public:
};
