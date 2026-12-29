// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "GameplayTagContainer.h"
#include "UI/HUD/MythicHudNotice.h"
#include "MythicHudBannerWidget.generated.h"

class UCommonActivatableWidgetContainerBase;
class UCommonTextBlock;
class UWidget;

UCLASS()
class MYTHIC_API UMythicHudBannerWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Play a banner directly, for beats raised locally rather than over the notice delegate. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|HUD")
    void ShowBanner(const FMythicHudNotice &Notice);

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Title;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TradeMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicClothImage> Wax;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UImage> TradeTool;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Rank;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGoldAmount> BannerGold;

    /** Includes the authored Roll and Context spans for first sightings. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<class URichTextBlock> Rich_Detail;

    /** Root of the visible banner. Collapsed between beats. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UWidget> BannerRoot;

    /** Blueprint hook for the entrance animation. The C++ owns WHEN a banner shows; the Blueprint owns how it moves. */
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|HUD")
    void OnBannerShown(const FMythicHudNotice &Notice);

    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|HUD")
    void OnBannerHidden();

    /** Titles that fit together on the announcement, at least one. Lower to shorten bursts.
     * Longer lists show the newest title and the number of other marks. The book keeps every name. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "1"))
    int32 TitleLimit = 1;

    /** Beats waiting behind the current one. Bounded so a burst cannot queue forever. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "1"))
    int32 MaxQueued = 4;

private:
    UFUNCTION()
    void HandleNotice(const FMythicHudNotice &Notice);

    void ReadTrade(FGameplayTag Track, int32 Level);
    void PresentCurrent();
    void RefreshFocus();
    void Resume();
    void PlayNext();
    void HideCurrent();

    UPROPERTY()
    TArray<FMythicHudNotice> Queue;

    UPROPERTY()
    FMythicHudNotice Current;

    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Menu;
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Modal;
    TMap<FGameplayTag, int32> ReadThrough;
    FTimerHandle BannerTimer;
    float TradeNameWidth = 0.f;
    bool bDeferred = false;
    bool bBound = false;
    bool bShowing = false;
};
