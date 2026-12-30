// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CommonUserWidget.h"
#include "MythicSubtitleWidget.generated.h"

class UCommonTextBlock;
class UImage;
class UMythicSettingAccess;
struct FMythicSubtitleStyle;

/** A spoken line, a local sound caption or their shared settings preview. */
UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicSubtitleWidget : public UCommonUserWidget {
    GENERATED_BODY()

public:
    void Say(const FText &Speaker, const FText &Line);
    void Preview(const UMythicSettingAccess &Draft, FName Property);
    static bool IsReadingOption(FName Property);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    /** Enable only in the local HUD. A conversation already owns its lines. */
    UPROPERTY(EditAnywhere, Category = "Reading")
    bool bListenForSounds = false;

    /** Seconds to read a short sound caption before it fades. */
    UPROPERTY(EditDefaultsOnly, Category = "Reading", meta = (ClampMin = "1"))
    float SoundSeconds = 2.5f;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NameLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Words;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Wash;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UImage> Mark;

private:
    void Sound(const FText &Line, const FSlateBrush *Symbol);
    void HideSound();
    void Write(const FMythicSubtitleStyle &Style, const FText &Speaker, const FText &Line, const FSlateBrush *Symbol);
    FTimerHandle Expiry;
    float WordSize = 0.f;
    float NameSize = 0.f;
};
