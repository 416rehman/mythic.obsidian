// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "UI/HUD/MythicHudNotice.h"
#include "UI/MythicHUDSalience.h"
#include "MythicHudFeedWidget.generated.h"

class UPanelWidget;
class UCommonActivatableWidget;
class UCommonActivatableWidgetContainerBase;
class UCommonTextBlock;

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicHudFeedLine : public UUserWidget {
    GENERATED_BODY()

public:
    void Present(const FMythicHudNotice &Notice);

protected:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicSignalSample> ItemMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Message;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGoldAmount> Coin;
};

USTRUCT()
struct FMythicFeedEntry {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UMythicHudFeedLine> Row;

    UPROPERTY()
    FMythicHudNotice Notice;

    double ExpiresAt = 0.;

    static bool IsPickup(const FMythicHudNotice &Report) {
        return Report.Kind == EMythicNoticeKind::Loot && !Report.bTerminal;
    }

    bool ShouldRetire(double Now, EMythicHUDMode Mode, bool bLatest) const {
        if (!IsPickup(Notice)) return ExpiresAt <= Now;
        if (Mode == EMythicHUDMode::Off) return true;
        return ExpiresAt <= Now && !(bLatest && Mode == EMythicHUDMode::Always);
    }

    /** Repeated warnings describe one state. Only pickups add to the amount. */
    void Update(const FMythicHudNotice &Latest, double Now, bool bMerge);
};

UCLASS()
class MYTHIC_API UMythicHudFeedWidget : public UUserWidget {
    GENERATED_BODY()

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

    /** Stable line positions keep a merged pickup in place while its count changes. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> FeedList;

    /** How many lines can be on screen at once. Older lines drop off rather than growing the list forever. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "1"))
    int32 MaxLines = 6;

    /** Reusable notice layout with space for both a message and a coin amount. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD")
    TSubclassOf<UMythicHudFeedLine> LineClass;

private:
    UFUNCTION()
    void HandleNotice(const FMythicHudNotice &Notice);

    void ExpireLines();
    void ShowLine(int32 Index);
    void ClearReadingArea(UCommonActivatableWidget *Page);
    void MoveReports(EHorizontalAlignment Side);

    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Modal;

    UPROPERTY()
    TArray<FMythicFeedEntry> Entries;

    UPROPERTY(Transient)
    FUserWidgetPool LinePool{*this};

    FTimerHandle FeedTimer;
    int32 LatestPickup = INDEX_NONE;
    bool bBound = false;
};
