#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "Engine/EngineTypes.h"
#include "UI/MythicActivatableWidget.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "MythicSettingsScreenBase.generated.h"

class UCommonButtonBase;
class UMythicControlsPage;
class UCommonActionWidget;
class UCommonButtonGroupBase;
class UCommonTextBlock;
class UMythicBoundActionButton;
class UMythicSettingRowBase;
class UPanelWidget;
class UVerticalBox;
class UHorizontalBox;
class UHorizontalBoxSlot;
class AMythicGameState;
class AMythicPlayerState;
class AGameStateBase;
class UCommonActivatableWidget;

/** Fractions of the page left for the section list and the open view. */
struct FMythicSettingsMargins {
    float Index = 0.f;
    float View = 0.f;

    static FMythicSettingsMargins Read(const UHorizontalBoxSlot &Rail, const UHorizontalBoxSlot &Page,
                                       const UHorizontalBoxSlot &Body, const UHorizontalBoxSlot &Space);
    FMythicSettingsMargins Fit(bool bIndexed, float PageRatio) const;
};

/** Repeated in the regular and live camera views. The controls tab provides its own column. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicSettingsColumn : public UCommonUserWidget {
    GENERATED_BODY()
public:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UVerticalBox> Fields;
};

UCLASS(Abstract, Blueprintable)
class MYTHIC_API UMythicSettingsScreenBase : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** The catalog drives everything on screen. Without one the screen is empty by design, not by accident. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Settings")
    TSoftObjectPtr<UMythicSettingsCatalog> Catalog;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    UMythicSettingsCatalog *GetCatalog() const;

protected:
    /** The local action bar and the controller use the same CommonUI bindings. */
    UFUNCTION()
    void HandleApplyAction();

    UFUNCTION()
    void HandleRestoreDefaultsAction();

    UFUNCTION()
    void HandleBackAction();

    /** Tabs and section shortcuts each have one current entry. */
    UPROPERTY(Transient)
    TObjectPtr<UCommonButtonGroupBase> TabGroup;

    UPROPERTY(Transient)
    TObjectPtr<UCommonButtonGroupBase> SectionGroup;

    /** Enhanced Input actions for the two things this screen commits. Designer-assignable. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Input")
    TSoftObjectPtr<class UInputAction> ApplyInputAction;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Input")
    TSoftObjectPtr<class UInputAction> RestoreDefaultsInputAction;

    /** Shortcut between the current field and its section list. The hint follows the active device. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Input")
    TObjectPtr<UInputAction> SectionAction;

    /** Move one tab to the left using the screen's Enhanced Input context. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Input")
    TObjectPtr<UInputAction> PreviousCategoryAction;

    /** Move one tab to the right using the screen's Enhanced Input context. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Input")
    TObjectPtr<UInputAction> NextCategoryAction;

    FInputActionBindingHandle ApplyBinding;
    FInputActionBindingHandle RestoreBinding;

public:

    /** Tabs, in authored order. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TArray<FMythicSettingCategory> GetCategories() const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    int32 GetActiveCategoryIndex() const { return ActiveCategory; }

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetActiveCategoryIndex(int32 Index);

    bool IsEditingNumber() const;
    bool IsTurningPage() const { return PendingCategory != INDEX_NONE; }

    /** Step to the next or previous tab, wrapping. The shoulder buttons land here. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void CycleCategory(int32 Delta);

    /**
     * The rows for a tab, already ordered by that category's authored group order, with a blank-SourceName
     * entry inserted before each group as its heading. One list, so a caller just walks it.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TArray<FMythicSettingDefinition> GetRowsForCategory(int32 CategoryIndex) const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TArray<FMythicSettingDefinition> GetRowsForActiveCategory() const;

    /**
     * The row Blueprint that draws a control kind, or null when a setting of that kind would draw
     * nothing at all - the failure mode where a setting exists in data and never appears on screen.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TSubclassOf<UMythicSettingRowBase> GetRowClassFor(EMythicSettingControl Control) const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    TSubclassOf<UMythicSettingRowBase> GetGroupHeadingClass() const { return GroupHeadingClass; }

    /** True when a group heading should be drawn before this row. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    static bool IsGroupHeading(const FMythicSettingDefinition &Row);

    /** The description shown in the detail panel, for whichever row has focus. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void SetFocusedRow(const FMythicSettingDefinition &Row);

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    FMythicSettingDefinition GetFocusedRow() const { return FocusedRow; }

    UFUNCTION(BlueprintPure, Category = "Mythic|Settings")
    bool HasPendingApply() const { return bPendingApply; }

    /** A row staged a change that waits on Apply. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void MarkPendingApply();

    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void ApplyAndSave();

    /** Name the group before replacing any of its draft values. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void RestoreDefaults();

    /**
     * Re-reads every visible row and every session row, then the chrome. Session rules change under the screen
     * when the host flips one, so a client's rows follow the GameState without reopening.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Settings")
    void RefreshRows();

    virtual bool TryHandleNestedBackAction() override;

    /** Redraw hooks for the Blueprint. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnCategoryChanged();

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnFocusedRowChanged();

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Settings")
    void OnPendingApplyChanged();

protected:
#if WITH_EDITOR
    virtual void NativePreConstruct() override;
#endif
    virtual void NativeOnInitialized() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual void NativeDestruct() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnAddedToFocusPath(const FFocusEvent &InFocusEvent) override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    /**
     * Row Blueprint per control kind. A setting with no entry here draws nothing, which is why
     * IsDataValid refuses a catalog that names a control the screen cannot draw.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Settings")
    TMap<EMythicSettingControl, TSubclassOf<UMythicSettingRowBase>> RowClasses;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Settings")
    TSubclassOf<UMythicSettingRowBase> GroupHeadingClass;

    /** Host for one tab's fields, with spacing and alignment shared by the camera preview. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    TSubclassOf<UMythicSettingsColumn> ColumnClass;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Settings")
    TSubclassOf<class UMythicJourneyButton> TabButtonClass;

    /** The section index shares tab behaviour and has its own left-aligned focus and selection marks. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    TSubclassOf<UMythicJourneyButton> SectionButtonClass;

    /** Identifies the single setting and its default value before confirmation. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Reset")
    TObjectPtr<class UMaterialInterface> ResetFieldMark;

    /** Distinguishes a section reset from restoring the entire category. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Reset")
    TObjectPtr<class UMaterialInterface> ResetGroupMark;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> CompactTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USizeBox> PageWidth;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> RailBox;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Choices;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> StandardBody;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> OpenView;

    /** Explain the focused control next to its value. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Text_DetailTitle;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Text_DetailBody;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicSubtitleWidget> ReadingSample;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Text_Status;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText ApplyLabel = NSLOCTEXT("Mythic", "SettingsApply", "Apply");

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText DefaultsLabel = NSLOCTEXT("MythicSettings", "RestoreGroup", "Restore defaults");

    /** Footer label while there is nothing to discard. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText BackLabel = NSLOCTEXT("Mythic", "SettingsBack", "Back");

    /** Footer label while leaving will discard the staged transaction. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText CancelLabel = NSLOCTEXT("Mythic", "SettingsCancelChanges", "Discard");

    /** Shown when nothing has focus yet, so the detail panel is never three empty lines. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText EmptyDetailHint = NSLOCTEXT("Mythic", "SettingsHint", "Choose a setting to read what it does.");

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText PendingApplyHint = NSLOCTEXT("Mythic", "SettingsPending", "Unapplied changes");

    /** Status line while a session row the player cannot write has focus. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings")
    FText SessionReadOnlyHint = NSLOCTEXT("Mythic", "SettingsSessionReadOnly", "You can view these rules but cannot change them.");

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> Rail;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UPanelWidget> Tabs;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UScrollBox> SectionScroll;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> RowList;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Backdrop;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> OpenSky;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> CameraWashes;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> StandardColumns;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ListScroll;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> CameraColumns;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> LensRows;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> LensHelp;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UHorizontalBox> ActionBar;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Settings")
    int32 ActiveCategory = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Settings")
    FMythicSettingDefinition FocusedRow;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Settings")
    bool bPendingApply = false;

private:
    /**
     * Every row of every tab is built once, here, and then only ever shown or hidden. Switching tabs is a
     * visibility flip rather than an add/remove, which keeps tab changes out of the child-order
     * invalidation band entirely — the most expensive thing a Slate tree can do.
     */
    UPROPERTY(Transient) FUserWidgetPool FieldPool{*this};
    void BuildScreen();

    void ApplyCategoryVisibility();
    void UpdateCameraPreview(bool bPreview) const;

    /** Pushes title, detail panel and footer text into whichever bound widgets exist. */
    void PushChrome();

    /** Creates the three local footer buttons once, then rebinds them on every activation. */

    /** Updates labels, enabled states and explicit focus routes from the current staging transaction. */
    bool IsReadingBindings() const;
    void OnViewportResized(FViewport *Viewport, uint32);
    void RefreshDisplayOptions(bool bReadMonitor);
    void RequestFocusInView();
    void StopAudition(FName Except = NAME_None);
    void BringFocusIntoView(float DeltaTime);
    UFUNCTION()
    void OnRowsScrolled(float Offset);
    void FollowVisibleRows(float DeltaTime);
    uint64 ResizeFrame = MAX_uint64;
    FDelegateHandle LayoutHandle;
    FDelegateHandle ResizeHandle;
    FDelegateHandle CultureHandle;
    FDelegateHandle MonitorHandle;
    FDelegateHandle InterfaceHandle;
    FDelegateHandle DeviceHandle;
    void RefreshActionBar();
    void RefreshActionHelp();
    FText FocusedActionHelp() const;

    /** Unregisters activation-owned CommonUI bindings so reopening this same screen cannot duplicate them. */
    void ReleaseActionBindings();


    int32 PendingCategory = INDEX_NONE;
    void EnterCategory(int32 Index);

    void HandleTabClicked(int32 CategoryIndex);
    void BuildSections();
    void FitCategoryStrip();
    void ShowTabNames(bool bShow);
    void RefreshLanguage();
    void ScheduleReflow();
    void FitFieldMargins();
    void UpdateCompactTitle();
    void PresentSection(int32 Index, int32 Category);
    void HighlightSection(const FText &Name);
    void GoToSection(int32 Index);
    UWidget *SectionTarget(int32 Index) const;
    void ShowFieldHelp(bool bShow);
    TArray<FText> SectionTitles;
    FMythicSettingsMargins Margins;
    float FullStripWidth = 0.f;

    /** One column per tab in the same order as the category rail. */
    UPROPERTY()
    TArray<TObjectPtr<UPanelWidget>> CategoryContainers;

    UPROPERTY()
    TArray<TObjectPtr<UCommonButtonBase>> TabButtons;

    /** Rows of the active tab, so focus can start on the first real setting rather than a heading. */
    UPROPERTY()
    TArray<TObjectPtr<UMythicSettingRowBase>> ActiveRows;

    // Becoming host can reorder the settings. Keep the source for restoring focus.
    TMap<FGameplayTag, FName> LastSettingByCategory;
    TWeakObjectPtr<UMythicSettingRowBase> CategoryEntry;

    /** Session-rule rows across every tab. They follow the GameState, so a collapsed tab's rows redraw too. */
    UPROPERTY()
    TArray<TObjectPtr<UMythicSettingRowBase>> SessionRows;

    /** The one real commit. ApplyAndSave reaches it directly or through the PvP prompt. */
    void CommitApply(bool bKeptDisplay = false);
    void AskAboutDisplay(FIntPoint Size);

    /** Seconds to confirm a new screen size. The clock continues while the world is paused. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Settings|Display", meta = (ClampMin = "5", Units = "s"))
    float DisplayTrialSeconds = 15.f;

    /** True when Apply would turn Player vs Player on for the session. */
    bool NeedsPvPConfirm() const;

    void OpenPvPConfirm();

    void BindSessionRules();
    void UnbindSessionRules();
    void HandleSessionRuleChanged(FGameplayTag Rule, float OldValue, float NewValue);

    /** A client's GameState or PlayerState can replicate in after the screen opened; both rebind and redraw. */
    void HandleGameStateSet(AGameStateBase *GameState);
    void HandleSessionAdminChanged(bool bSessionAdmin);
    void RetrySessionBindNextTick();

    TWeakObjectPtr<AMythicGameState> BoundGameState;
    FDelegateHandle SessionRuleChangedHandle;
    TWeakObjectPtr<UWorld> GameStateSetWorld;
    FDelegateHandle GameStateSetHandle;
    TWeakObjectPtr<AMythicPlayerState> BoundPlayerState;
    FDelegateHandle SessionAdminChangedHandle;
    FTimerHandle SessionBindRetryHandle;
    int32 SessionBindRetries = 0;
    static constexpr int32 MaxSessionBindRetries = 30;

    UPROPERTY(Transient)
    TObjectPtr<class UMythicSettingAccess> Draft;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicBoundActionButton> ResetButton;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicBoundActionButton> BackButton;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicBoundActionButton> ApplyButton;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UMythicControlsPage> ControlsPage;
    int32 ControlsCategory = INDEX_NONE;
    int32 PreviewCategory = INDEX_NONE;
    bool bLeavingSettings = false;
    void HandleBindingSaveNote();
    void HandleControlsCapture(bool bCapturing);
    void HandleControlsFocusHelp(const FText& Title,const FText& Body);
    bool bControlsFocusHelp=false;
    FText ControlsFocusTitle;
    FText ControlsFocusBody;
    void BindCategoryActions();
    void HandleCategoryInput(int32 Delta);
    bool CanCycleCategoryFromInput() const;
    void RefreshCategoryHints();
    bool IsTouchInput() const;
    void RefreshSectionShortcut();
    void SwitchSectionFocus();
    int32 FocusedSectionIndex() const;
    FUIActionBindingHandle SectionBinding;
    TWeakObjectPtr<UWidget> SectionReturn;
    TWeakObjectPtr<UWidget> SectionStart;
    bool bBrowsingSections = false;
    int32 ReturnSectionIndex = INDEX_NONE;

    FUIActionBindingHandle PreviousCategoryBinding;
    FUIActionBindingHandle NextCategoryBinding;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UHorizontalBox> TabCues;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousTabCue;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextTabCue;
    UPROPERTY(Transient) TObjectPtr<UMythicSettingsCatalog> TitleCatalog;
    bool bScreenBuilt = false;
};
