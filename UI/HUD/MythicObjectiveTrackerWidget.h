// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UI/HUD/MythicHudNotice.h"
#include "MythicObjectiveTrackerWidget.generated.h"

class UImage;
class UMythicClothImage;
class UPanelWidget;
class UTextBlock;

USTRUCT()
struct FMythicTrackedObjective {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UWidget> Row;

    UPROPERTY()
    TObjectPtr<UMythicClothImage> TaskMark;

    UPROPERTY()
    TObjectPtr<UTextBlock> Text;

    UPROPERTY()
    TObjectPtr<UTextBlock> Count;

    UPROPERTY()
    TObjectPtr<UImage> Completed;

    UPROPERTY()
    FMythicHudNotice Notice;

    FTimerHandle Expiry;
    uint64 LastChange = 0;
    bool bFollowed = false;

    bool ReuseBefore(const FMythicTrackedObjective &Other) const {
        if (!LastChange || !Other.LastChange) return LastChange < Other.LastChange;
        if (bFollowed != Other.bFollowed) return !bFollowed;
        if (Notice.bTerminal != Other.Notice.bTerminal) return Notice.bTerminal;
        return LastChange < Other.LastChange;
    }
};

UCLASS()
class MYTHIC_API UMythicObjectiveTrackerWidget : public UUserWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** Keep the local shade with the last row until its fade ends. */
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UWidget> TrackerRoot;

    /** A heading belongs to the list only when all the visible tasks share that quest. */
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> Txt_Title;

    /** Each authored row gives another task a place without scrolling. */
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UPanelWidget> ObjectiveList;

private:
    UFUNCTION()
    void HandleNotice(const FMythicHudNotice &Notice);

    UFUNCTION()
    void ReconcileTasks();

    bool PresentTask(const FMythicHudNotice &Notice);
    void ShowRow(int32 Index);
    void RetireRow(int32 Index);
    void RefreshRoot();

    UPROPERTY(Transient)
    TArray<FMythicTrackedObjective> Lines;

    uint64 ChangeNumber = 0;

    /** Mirror of the local Journal selection. Other rows are short-lived reports. */
    uint32 FollowedId = 0;
};
