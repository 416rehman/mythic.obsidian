// Copyright Stellar Games. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "MythicWorldClockWidget.generated.h"

class UCommonTextBlock;
class UImage;
class UMaterialInstanceDynamic;
class UMythicHUDLayout;
class UMythicWeatherViewSubsystem;
class UWidgetAnimation;

UCLASS()
class MYTHIC_API UMythicWorldClockWidget : public UUserWidget {
    GENERATED_BODY()

public:
    /** "06:27". Zero-padded, so the readout never changes width and never jitters. */
    UFUNCTION(BlueprintPure, Category = "Mythic|HUD")
    static FText FormatClockTime(int32 Hour, int32 Minute);

    /** "Morning · Spring". Kept for Blueprint callers; the widget itself uses FormatPhaseLine. */
    UFUNCTION(BlueprintPure, Category = "Mythic|HUD")
    static FText FormatDayLine(uint8 DayTime, uint8 Season);

    /** "Afternoon · Autumn", or "Day 12 · Afternoon · Autumn" when DayOfMonth >= 0. */
    UFUNCTION(BlueprintPure, Category = "Mythic|HUD")
    static FText FormatPhaseLine(uint8 DayTime, uint8 Season, int32 DayOfMonth);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** The sky-glass itself: one quad carrying MI_UI_SkyFace_HUD. Everything you see is in here. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Face;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Time;

    /** "Afternoon · Autumn". Invisible at rest; fades in on a change or while Z is held. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Phase;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Anim_PhaseLine;

    /** Seconds for the face to show an incoming front. Raise for a softer blend or lower for earlier warning. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD", meta = (ClampMin = "0.1"))
    float WeatherEaseSeconds = 2.0f;

    /** Include the calendar day in the expanded time. Leave it off for a shorter caption. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|HUD")
    bool bShowDayCount = false;

private:
    void HandleCalendarChanged(FTimespan Previous, FTimespan Current);
    void RefreshCalendar(FTimespan Calendar);

    void RefreshWeather();
    UMythicHUDLayout *FindLayout() const;

    void BeginWeatherEase(uint8 FromKind, uint8 ToKind);
    void TickWeatherEase();

    void RefreshPhaseLine();
    void ShowPhaseWord();
    void HidePhaseWord();
    void HandleRevealChanged(bool bRevealed);

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> FaceMID;

    TWeakObjectPtr<UMythicWeatherViewSubsystem> Simulation;

    FTimerHandle LayoutTimer;
    FTimerHandle TransitionTimer;

    float TransitionT = 1.0f;

    TOptional<uint8> CurrentKind;

    bool bChildrenShown = false;
    bool bPhaseWordShown = false;
    int32 SkyIndex = INDEX_NONE;

    void ApplyMotionPreference();
};
