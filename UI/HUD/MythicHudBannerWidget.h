// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicAwardReading.h"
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
    void SetInDanger(bool bDanger);

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Title;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TradeMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicClothImage> Wax;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicIllustration> TradeTool;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Rank;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> AwardDetail;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicGrantLine> Grant;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Sparks;

    /** Small resident symbols give immediate feedback while a specific icon is streaming. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Awards")
    TMap<EMythicAwardMark, TObjectPtr<UTexture2D>> Marks;

    /** Brief local effect at the player's feet. Omitted during a fight or with softened motion or flashes. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Awards")
    TObjectPtr<class UNiagaraSystem> Celebration;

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

    /** Ordinary messages can expire in a burst. Earned rewards have their own queue on the player. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "1"))
    int32 MaxQueued = 4;

private:
    UFUNCTION()
    void HandleNotice(const FMythicHudNotice &Notice);

    void PresentAward(const FMythicAwardReading &Reading);
    void StopSparks();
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
    TWeakObjectPtr<class UNiagaraComponent> PlayerSparks;
    FTimerHandle BannerTimer;
    float TradeNameWidth = 0.f;
    bool bDeferred = false;
    bool bInDanger = true;
    bool bBound = false;
    bool bShowing = false;
};
