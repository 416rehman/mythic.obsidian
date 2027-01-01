
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicDisplayMode.h"
#include "MythicSettingAccess.generated.h"

class APlayerController;

UENUM(BlueprintType)
enum class EMythicDefaultScope : uint8 { Field, Section, Page };

/** One local player's edits, including the controller allowed to submit world rules. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicSettingAccess : public ULocalPlayerSubsystem {
    GENERATED_BODY()

public:
    virtual void PlayerControllerChanged(APlayerController *NewController) override;

    /** A named preview changed, or all staged values were discarded. */
    DECLARE_MULTICAST_DELEGATE_OneParam(FPreviewChanged, FName);
    FPreviewChanged OnPreviewChanged;

    void PreviewDrag(FName Setting, float Value);
    void FinishDrag(FName Setting);

    /** The staged value in source units, or the committed value before an edit. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    float ReadValue(const FMythicSettingDefinition &Def);

    /** Preview a buffered value without committing it to the player's preferences. */
    float ReadPreview(FName Name, float Saved) const;

    /** Stages a raw value for Apply; writing the committed value again removes that setting from the dirty set. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    void WriteValue(const FMythicSettingDefinition &Def, float Value);

    /** The option index a Select currently sits on, or INDEX_NONE when it has no options. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    int32 ReadOptionIndex(const FMythicSettingDefinition &Def);

    /** Chooses an option by index, applying the extra cvars that ride with it. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    void WriteOptionIndex(const FMythicSettingDefinition &Def, int32 Index);

    /** Options this machine can actually use, in order. Unmet requirements are dropped, not offered greyed. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    TArray<FMythicSettingOption> GetAvailableOptions(const FMythicSettingDefinition &Def);

    /** Whether a named requirement is met. An unknown tag is MET, so a typo shows a working row. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    bool IsRequirementMet(FGameplayTag Requirement);

    /** True when this setting's hardware or platform requirement is currently satisfied. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    bool IsSettingAvailable(const FMythicSettingDefinition &Def);

    /** The localized readout for the selected option or scaled value. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    FText GetDisplayText(const FMythicSettingDefinition &Def);

    /** The same units for the track preview, saved value and optional suffix on keyboard input. */
    static FText FormatNumber(const FMythicSettingDefinition &Def, float Raw);
    static int32 ResolveDefaultOptionIndex(TConstArrayView<FMythicSettingOption> Options, float Default);
    static TOptional<float> ParseNumber(const FMythicSettingDefinition &Def, FString Input);

    /** True when the value is its authored default, so a row can mark itself as changed. */
    UFUNCTION(BlueprintPure, Category = "Settings")
    bool IsAtDefault(const FMythicSettingDefinition &Def);

    /** Stages this setting's authored default, including a select option's companion cvar profile. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    void StageDefault(const FMythicSettingDefinition &Def);

    /** Use the authored option label, including companion settings, or format a number in the player's locale. */
    FText DefaultText(const FMythicSettingDefinition &Def);

    /** A page reset never crosses the boundary between personal settings and host rules. */
    UFUNCTION(BlueprintCallable, Category = "Settings")
    void RestoreDefaults(const UMythicSettingsCatalog *Catalog, const FMythicSettingDefinition &Selection,
                         EMythicDefaultScope Scope = EMythicDefaultScope::Section);

    UFUNCTION(BlueprintPure, Category = "Settings")
    bool HasNonDefaultValues(const UMythicSettingsCatalog *Catalog, const FMythicSettingDefinition &Selection,
                         EMythicDefaultScope Scope = EMythicDefaultScope::Section);

    TArray<FMythicSettingDefinition> ChangedDefaults(const UMythicSettingsCatalog *Catalog,
                                                    const FMythicSettingDefinition &Selection,
                                                    EMythicDefaultScope Scope);

    /** Resolves the authored source without applying a change. */
    static bool ResolvesSource(const FMythicSettingDefinition &Def, FString &OutWhy);

    /** The rule tag a SessionRule row names, or an invalid tag for any other source. */
    static FGameplayTag GetSessionRuleTag(const FMythicSettingDefinition &Def);

    /** True for Settings.Requires.SessionAdmin, the one requirement answered by the session rather than the machine. */
    static bool IsSessionAdminRequirement(FGameplayTag Requirement);

    /** True once anything has been changed and not yet committed. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool HasStagedChanges();
    bool IsStaged(FName Name) const { return PendingChanges.Contains(Name); }

    bool OnlyCameraAndScaleChanged();
    bool HasLocalChanges();
    bool IsPartySuspended(const FMythicSettingDefinition &Def);

    void ReadDisplayModes(bool bReadMonitor);
    bool HasPendingDisplay() const;
    TOptional<FMythicDisplayMode> TryDisplay();
    bool EndDisplayTrial(bool bKeep);
    bool IsTestingDisplay() const { return BeforeDisplay.IsSet(); }

    /** Apply the staged values. An unfinished drag is never written. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void CommitStaged();

    /** Discard this player's unsaved changes and any active drag. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void RevertStaged();

    /** The value before any draft or pointer preview. */
    int32 HUDPreset(bool bPreview);
    float ReadCommittedValue(const FMythicSettingDefinition &Def);

private:
    bool CanRestore(const FMythicSettingDefinition &Row, const FMythicSettingDefinition &Selection,
                    EMythicDefaultScope Scope);

    /** One buffered change, holding enough to replay it for real on Apply. */
    struct FPending {
        FMythicSettingDefinition Def;
        float Value = 0.0f;
        FMythicSettingOption Option;
        bool bHasOption = false;
    };

    TMap<FName, FPending> PendingChanges;
    TArray<FIntPoint> MonitorSizes;
    TArray<FIntPoint> DisplayModes;
    TOptional<FMythicDisplayMode> BeforeDisplay;
    FMythicDisplayMode RequestedDisplay() const;
    TWeakObjectPtr<APlayerController> SessionController;
    void UpdatePreview(FName Setting);
    FName DraggedSetting;
    float DraggedValue = 0.f;

    /** The real write. Only Apply calls this. */
    void ApplyValueForReal(const FMythicSettingDefinition &Def, float Value);
};
