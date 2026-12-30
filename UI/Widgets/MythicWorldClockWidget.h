// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicWorldClockWidget.generated.h"

class UCommonTextBlock;
class UImage;
class UMaterialInstanceDynamic;
class UMythicWeatherViewSubsystem;
class UWidgetAnimation;

UCLASS()
class MYTHIC_API UMythicWorldClockWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** Use the same two digits for the hour on either side of ten. */
    UFUNCTION(BlueprintPure, Category = "Mythic|HUD")
    static FText FormatClockTime(int32 Hour, int32 Minute);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** The sky material takes the local view and calendar from this player and weather from the world. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UImage> Img_Face;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Time;

    /** Season and local weather appear beneath the time when the player asks for details. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Txt_Phase;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Anim_PhaseLine;

    /** Include the calendar day in the expanded time. Leave it off for a shorter caption. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD")
    bool bShowDayCount = false;

private:
    void HandleCalendarChanged(FTimespan Previous, FTimespan Current);
    void RefreshCalendar(FTimespan Calendar);

    void RefreshWeather();

    UFUNCTION()
    void HandleSkyReady(class AMythicEnvironmentController *Sky);

    void RefreshPhaseLine(FTimespan Calendar);
    void HandleRevealChanged(bool bRevealed);

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> FaceMID;

    TWeakObjectPtr<UMythicWeatherViewSubsystem> Simulation;

    bool bChildrenShown = false;
    bool bRevealed = false;
    bool bCaptionVisible = false;

    void ApplyMotionPreference();
};
