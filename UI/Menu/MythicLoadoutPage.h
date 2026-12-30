// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Engine/TimerHandle.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "CommonUserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicLoadoutPage.generated.h"

class UCommonButtonBase;
class UCommonTextBlock;
class UMythicBarWidget;
class UMythicBackpackWidget;
class UMythicRuneDefinition;
class UMythicRunePickerWidget;
class UMythicAbilityPickerWidget;
class UMythicSkillComponent;
class UImage;
class URichTextBlock;
class UMythicRuneSocketWidget;
class UMythicLoadoutChoice;
class FWidgetPath;
class UMythicStatSheetWidget;
class UPanelWidget;
class UTexture2D;
class UUserWidget;
struct FMythicStat;
struct FAnalogInputEvent;

/** The order of the colours also sets the order of categories in the picker. */
USTRUCT(BlueprintType)
struct FMythicRuneCategoryColour {
    GENERATED_BODY()

    /** Rune category whose socket glow receives this colour. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Runes", meta = (Categories = "Rune.Category"))
    FGameplayTag Category;

    /** Player-facing tint used for runes in Category. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Runes")
    FLinearColor Colour = FLinearColor::White;
};

UCLASS()
class MYTHIC_API UMythicLoadoutPage : public UCommonUserWidget {
    GENERATED_BODY()

public:
    /** Returns the player's projected centre using the same width as the equipment rails. */
    float FrameWearer(UWidget &Loadout, bool bEmpty);
    void OpenSocketPicker(int32 SlotIndex);
    UFUNCTION() void OpenAbilityPicker(int32 SlotIndex);
    UFUNCTION() void RefreshAbilitySockets();
    void FocusAbilitySocket(int32 SlotIndex);
    static FText DescribePlacement(int32 Source, int32 Target, const FText &Current);

    void Present(UMythicBackpackWidget &Pack, const TDelegate<bool(UMythicLoadoutChoice *)> &DeferPointer);
    void Disconnect();
    FSimpleDelegate OnChanged;
    FSimpleDelegate OnCustomize;
    bool OwnsFocus(const FWidgetPath &Path) const;
    bool HasControlFocus() const;
    bool IsPreviewing() const;
    void DismissPreview();
    FText FocusLabel() const;
    UWidget *EditFocus() const;
    UWidget *FocusedControl() const;

    bool TryHandleNestedBackAction();
    bool HasPicker() const;
    bool CanRemove() const;
    bool IsSealed() const;
    bool IsReading() const;
    UWidget *AbilityFocus() const;
    UWidget *RuneFocus() const;
    UWidget *StatsFocus() const;
    void ConfirmChoice();
    void RemoveRune();
    void LeaveAttributes();

    const TArray<FMythicRuneCategoryColour> &GetRuneCategoryColours() const { return RuneCategoryColours; }

    FLinearColor RuneCategoryColour(const UMythicRuneDefinition *Rune) const;

    /** The pooled socket cell for one slot, or null before the strip is built. */
    UMythicRuneSocketWidget *GetSocketWidget(int32 SlotIndex) const;

    /** Restore focus to this position when the picker closes. */
    int32 LastOpenedSocket = INDEX_NONE;

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    UPROPERTY(Transient)
    FUserWidgetPool CharacterPool{*this};
    virtual FReply NativeOnAnalogValueChanged(
        const FGeometry &InGeometry,
        const FAnalogInputEvent &InAnalogEvent) override;
    /** Only transitions between replicated states play socket effects. */
    UFUNCTION()
    void HandleRunesChanged();

    UFUNCTION()
    void HandleRuneRefused(int32 SlotIndex, EMythicRuneRefusal Reason);

    UFUNCTION()
    void HandleSocketPressed(int32 SlotIndex);

    UFUNCTION()
    void HandleSocketAltPressed(int32 SlotIndex);

    UFUNCTION()
    void PreviewRune(int32 SlotIndex, bool bOn);

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_CharacterName;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Level;

    /** Progress within the current level. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UMythicBarWidget> LevelTrack;

    /** Current experience and the amount required for the next level. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_XpValue;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> SocketStrip;

    /** Socket widget used for each worn rune. Match the picker for a consistent mark and input. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    TSubclassOf<UMythicRuneSocketWidget> SocketClass;

    /** Socket widget for each ability. Choose one with the binding label below its illustration. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Abilities")
    TSubclassOf<UMythicRuneSocketWidget> AbilitySocketClass;

    /** Refusal duration in seconds, from 0.5 to 10. Raise it to give players more reading time. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (ClampMin = "0.5", ClampMax = "10.0"))
    float RefusalNoticeSeconds = 2.0f;

    /** Worn positions shown, from 1 to 8. Match MaxSlots so the strip exposes every usable position. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes", meta = (ClampMin = "1", ClampMax = "8"))
    int32 SocketCount = 4;

    /** Category order and tints shared by the worn runes and library. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    TArray<FMythicRuneCategoryColour> RuneCategoryColours;

    /** The rune library, opened against whichever socket was clicked. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Runes")
    TSubclassOf<class UMythicRunePickerWidget> RunePickerClass;

    /** Ability choices presented when the player activates an unlocked slot. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Abilities")
    TSubclassOf<UMythicAbilityPickerWidget> AbilityPickerClass;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UPanelWidget> AbilitySocketStrip;

private:

    /** Relative stretch of the pack with nothing to inspect. Higher values move the wearer towards the centre. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Layout", meta = (ClampMin = "1", ClampMax = "1.85"))
    float EmptyPackStretch = 1.57f;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> WorldGap;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> LookAtCharacter;
    TMap<TWeakObjectPtr<class UHorizontalBoxSlot>, float> OriginalWeights;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> SummaryHost;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> CharacterInfo;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Arts;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Oaths;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> RuneNote;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> KitPreview;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> KitSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> KitTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> KitLevel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<URichTextBlock> KitEffect;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> EditFocusLight;
    void UpdatePreview();
    void RefreshControlFocus();
    void SetPreview(const UMythicRuneSocketWidget &Mark, const FText &Title, const FText &Text,
                    const FText &Level = FText());
    void ReadAbility(int32 Index);
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> EditButton;
    TWeakObjectPtr<UMythicBackpackWidget> ActivePack;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicStatSheetWidget> StatPanel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> AttributesButton;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> AttributeFocus;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> LoadoutLayout;
    void OpenAttributes();
    void ReturnToMeasures();
    void ConnectControls(UMythicBackpackWidget &Pack);
    void RefreshActions();
    void TogglePickerCommands();
    void UpdateAttributeFocus();
    bool bPresented = false;

    struct FMythicRuneSocket {
        TObjectPtr<UMythicRuneSocketWidget> Widget;
        int32 SlotIndex = INDEX_NONE;
    };

    void BuildSockets();

    void RefreshSockets();

    void BindRunes();
    void UnbindRunes();
    UMythicRuneComponent *FindRuneComponent() const;

    void ShowRuneNote(const FText &Trailing);
    void ClearRuneNote();
    FText SealedSocketLine(int32 SlotIndex, FText &OutDeedName) const;
    UTexture2D *ResolveRuneIcon(const UMythicRuneDefinition *Rune) const;

    TArray<FMythicRuneSocket> Sockets;

    TWeakObjectPtr<UMythicRuneComponent> BoundRunes;

    /** On first presentation both strips establish their contents quietly. */
    bool bSocketsDrawn = false;

    int32 FocusedSocket = INDEX_NONE;

    FTimerHandle RefusalNoticeTimer;

    UPROPERTY()
    TObjectPtr<UMythicRunePickerWidget> RunePicker;
    UPROPERTY() TObjectPtr<UMythicAbilityPickerWidget> AbilityPicker;
    UPROPERTY() TArray<TObjectPtr<UMythicRuneSocketWidget>> AbilitySockets;
    UFUNCTION() void PreviewBinding(int32 Index, bool bOn);
    int32 BindingSlot = INDEX_NONE;
    TWeakObjectPtr<UMythicSkillComponent> BoundSkills;
    int32 LastOpenedAbilitySocket = INDEX_NONE;
    void BuildAbilitySockets();
    void UnbindSkills();
    void RefreshHeader();

    void BindProgression();
    void UnbindProgression();
    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);


    TWeakObjectPtr<class AMythicGameState> RosterSource;
    bool bProgressionBound = false;

    int32 LastShownLevel = MIN_int32;
};
