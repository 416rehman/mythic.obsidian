// Copyright Stellar Games. All Rights Reserved.

#include "UI/Dialogue/MythicSubtitleWidget.h"

#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicReading"

void UMythicSubtitleWidget::NativeConstruct() {
    Super::NativeConstruct();
    if (!bListenForSounds) return;
    SetVisibility(ESlateVisibility::Collapsed);
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
        Audio->OnCaption.AddUObject(this, &ThisClass::Sound);
    }
}

void UMythicSubtitleWidget::NativeDestruct() {
    if (bListenForSounds) {
        if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
            Audio->OnCaption.RemoveAll(this);
        }
        if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Expiry);
    }
    UMythicUIManagerSubsystem::CancelTransition(this);
    Super::NativeDestruct();
}

void UMythicSubtitleWidget::Write(const FMythicSubtitleStyle &Style, const FText &Speaker, const FText &Line,
    const FSlateBrush *Symbol) {
    const auto Size = [&Style](UCommonTextBlock &Text, float &Original) {
        auto Font = Text.GetFont();
        if (Original <= 0.f) Original = Font.Size;
        const float Points = Original * Style.Scale;
        if (!FMath::IsNearlyEqual(Font.Size, Points)) {
            Font.Size = Points;
            Text.SetFont(Font);
        }
    };
    Size(*Words, WordSize);
    Size(*NameLabel, NameSize);
    const bool bNamed = Style.bShowSpeaker && !Speaker.IsEmpty();
    NameLabel->SetText(bNamed ? Speaker : FText());
    NameLabel->SetVisibility(bNamed ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Words->SetText(Line);
    if (Symbol) Mark->SetBrush(*Symbol);
    Mark->SetVisibility(Symbol ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Wash->SetRenderOpacity(Style.Backing);
}

void UMythicSubtitleWidget::Say(const FText &Speaker, const FText &Line) {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Settings) return;
    Write(Settings->SubtitleStyle(), Speaker, Line, nullptr);
}

bool UMythicSubtitleWidget::IsReadingOption(FName Property) {
    using S = UMythicUserSettings;
    return Property == S::SubtitleScaleKey() || Property == S::SubtitleBackingKey() ||
           Property == S::SpeakersKey() || Property == S::CaptionsKey();
}

void UMythicSubtitleWidget::Preview(const UMythicSettingAccess &Draft, FName Property) {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Settings || !IsReadingOption(Property)) {
        UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed);
        return;
    }
    const auto Style = Settings->SubtitleStyle(&Draft);
    if (Property == UMythicUserSettings::CaptionsKey() && Style.bSounds) {
        Write(Style, FText(), LOCTEXT("Heartbeat", "[Heartbeat]"), nullptr);
    } else {
        Write(Style, LOCTEXT("ExampleSpeaker", "Trader"), LOCTEXT("ExampleLine", "What can I offer you?"), nullptr);
    }
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible);
}

void UMythicSubtitleWidget::Sound(const FText &Line, const FSlateBrush *Symbol) {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Settings || !GetWorld()) return;
    const auto Style = Settings->SubtitleStyle();
    if (!Style.bSounds) return;
    Write(Style, FText(), Line, Symbol);
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible);
    GetWorld()->GetTimerManager().SetTimer(Expiry, this, &ThisClass::HideSound, SoundSeconds, false);
}

void UMythicSubtitleWidget::HideSound() {
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::Collapsed);
}

#undef LOCTEXT_NAMESPACE
