#pragma once
#include "CoreMinimal.h"
#include "UI/Menu/MythicRunePickerCellWidget.h"
#include "UI/MythicActivatableWidget.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicAbilityPickerWidget.generated.h"

class UMythicAbilityPickerWidget;
class UMythicLoadoutPage;
class UMythicSectionHeader;
class UListView;
class UMythicCollectionBar;
class UPanelWidget;
class URichTextBlock;
class UButton;
class UInputAction;
class UWidgetAnimation;

UCLASS()
class MYTHIC_API UMythicAbilityListItem : public UObject {
    GENERATED_BODY()
public:
    UPROPERTY() TObjectPtr<UMythicSkillDefinition> Definition;
    UPROPERTY() TWeakObjectPtr<UMythicAbilityPickerWidget> Picker;
    int32 Index = INDEX_NONE;
};

/** The existing house cell, hosted by UListView's bounded entry pool. */
UCLASS()
class MYTHIC_API UMythicAbilityListEntry : public UMythicRunePickerCellWidget {
    GENERATED_BODY()
public:
    void Refresh();
protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnListItemObjectSet(UObject* Object) override;
    virtual void NativeOnEntryReleased() override;
    UFUNCTION() void Pressed(int32 Index);
    UFUNCTION() void Noticed(int32 Index,bool bOn);
private:
    TWeakObjectPtr<UMythicAbilityListItem> Item;
};

UCLASS()
class MYTHIC_API UMythicAbilityPickerWidget : public UMythicActivatableWidget {
    GENERATED_BODY()
public:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Spacer_L;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> FieldSpace;

    void OpenForSlot(int32 SlotIndex,UMythicLoadoutPage* InPage);
    void SetCharacterPage(UMythicLoadoutPage* InPage);
    UFUNCTION(BlueprintCallable) void Close();
    void SelectAbility(int32 Index);
    void ActivateAbility(int32 Index);
    FMythicRuneCellState DescribeCell(int32 Index);
    UTexture2D* FindPreloadedIcon(const UMythicSkillDefinition* Definition);
    bool IsOnLayer() const { return bOnLayer; }
    UFUNCTION() void Refresh();
protected:
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override;
    UFUNCTION() void SelectSocket(int32 Index);
    UFUNCTION() void HandlePrimary();
    UFUNCTION() void UnequipCurrent();
    UFUNCTION() void OnSocketFocus(int32 Index, bool bOn);
    UFUNCTION() void HandleResult(FGuid Id,EMythicAbilityResult Result,int32 Revision);
    UFUNCTION() void FinishClose();
    UFUNCTION() void FinishOpenAnimation();
    UFUNCTION() UWidget* NavigateLibrary(EUINavigation Direction);
    UFUNCTION() UWidget* NavigateDetail(EUINavigation Direction);
    UFUNCTION() UWidget* NavigateSocket(EUINavigation Direction);
    UPROPERTY(EditDefaultsOnly) TSubclassOf<UMythicRuneSocketWidget> SocketClass;
    UPROPERTY(EditDefaultsOnly) TSubclassOf<UUserWidget> ModifierRowClass;
    UPROPERTY(EditDefaultsOnly) TSoftObjectPtr<UInputAction> PrimaryAction;
    UPROPERTY(EditDefaultsOnly) TSoftObjectPtr<UInputAction> ActionsAction;
    UPROPERTY(EditDefaultsOnly) FGameplayTag PickerLayerTag;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UWidget> Card;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UButton> Dismiss;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UMythicSectionHeader> TitleHeader;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UPanelWidget> SocketStrip;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UListView> AbilityList;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UMythicCollectionBar> CollectionBar;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UWidget> NoChoices;
    UPROPERTY(meta=(BindWidget)) TObjectPtr<UWidget> DetailCard;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UMythicRuneSocketWidget> DetailSocket;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UCommonTextBlock> DetailName;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UCommonTextBlock> DetailCategory;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<URichTextBlock> DetailDescription;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UCommonTextBlock> DetailHint;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UCommonTextBlock> DetailProgress;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UCommonTextBlock> ModifierTitle;
    UPROPERTY(meta=(BindWidgetOptional)) TObjectPtr<UPanelWidget> ModifierHost;
    UPROPERTY(Transient,meta=(BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> OpenAnim;
    UPROPERTY(Transient,meta=(BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> CloseAnim;
private:
    UPROPERTY(Transient) FUserWidgetPool EntryPool{*this};

    friend struct FMythicCollectionStudy;
    void BuildLibrary();
    void RefreshVisible();
    void RefreshDetail();
    void Submit(EMythicAbilityAction Action,FName ModifierId=NAME_None,bool bActive=false);
    void ToggleModifier(int32 Index);
    void BindSkills();
    void UnbindSkills();
    UMythicSkillComponent* FindSkills() const;
    UMythicSkillDefinition* SelectedDefinition() const;
    void SetNotice(const FText& Text);
    void RefreshNavigation();
    void BrowseAbilities();
    void FilterAbilities();
    void FocusBeforeDisabling(UWidget* Widget);
    TWeakObjectPtr<UMythicAbilityListItem> PendingFocusItem;
    UPROPERTY() TArray<TObjectPtr<UMythicAbilityListItem>> Library;
    UPROPERTY() TArray<TObjectPtr<UMythicRuneSocketWidget>> StripSockets;
    UPROPERTY() TArray<TObjectPtr<UUserWidget>> ModifierRows;
    UPROPERTY() TArray<TObjectPtr<UCommonButtonBase>> ModifierButtons;
    UPROPERTY() TMap<FSoftObjectPath,TObjectPtr<UTexture2D>> IconCache;
    TSet<FSoftObjectPath> PendingIcons;
    TArray<FSoftObjectPath> IconOrder;
    TWeakObjectPtr<UMythicSkillComponent> BoundSkills;
    TWeakObjectPtr<UMythicLoadoutPage> Page;
    FInputActionBindingHandle PrimaryBinding;
    FInputActionBindingHandle ActionsBinding;
    FGuid PendingRequest;
    int32 PendingRevision = INDEX_NONE;
    FTimerHandle PendingTimer;
    int32 SelectedSlot = 0;
    int32 ReturnSlot = 0;
    int32 SelectedIndex = INDEX_NONE;
    bool bOnLayer = false;
    bool bClosing = false;
    bool bStripDrawn = false;
    FText Notice;
};
