// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicValuePicker.generated.h"

class UListView;
class UMythicCollectionBar;
class UMythicSettingRowBase;

/** The catalogue position survives sorting, filtering and recycling rows. */
UCLASS()
class MYTHIC_API UMythicSettingChoice : public UObject {
    GENERATED_BODY()

public:
    int32 Index = INDEX_NONE;
    FText Label;
    bool bCurrent = false;
};

UCLASS(Abstract)
class MYTHIC_API UMythicValueEntry : public UMythicListEntry {
    GENERATED_BODY()

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ValueLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> CurrentMark;
};

/** One screen for long lists of available values. Stepping a row never opens it. */
UCLASS(Abstract)
class MYTHIC_API UMythicValuePicker : public UMythicConfirmPromptWidget {
    GENERATED_BODY()

public:
    void Present(UMythicSettingRowBase &Source);

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;
    virtual void ShowHints() override;
    virtual void PressClose() override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicCollectionBar> SearchBar;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Values;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> SearchMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NoMatches;

private:
    void RefreshChoices();
    void ApplyFilter();
    void Select(UObject *Item);
    void Accept();
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicSettingChoice>> Entries;
    TWeakObjectPtr<UMythicSettingRowBase> OwnerRow;
    FUIActionBindingHandle AcceptBinding;
};
