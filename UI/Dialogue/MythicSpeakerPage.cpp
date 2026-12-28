// Copyright Stellar Games. All Rights Reserved.

#include "UI/Dialogue/MythicSpeakerPage.h"

#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/Entity/MythicEntityPresentationView.h"

UMythicSpeakerPage::UMythicSpeakerPage(const FObjectInitializer &Initializer) : Super(Initializer) {
    InputConfig = EMythicWidgetInputMode::Menu;
    bIsBackHandler = true;
    SetIsFocusable(true);
}

void UMythicSpeakerPage::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Conversation->SetWidthOverride(FMythicUIStyle::Get().DialogueWidth);
}

void UMythicSpeakerPage::BeginReading(const FMythicEntityPresentationInstance &Speaker) {
    if (auto *PC = GetOwningPlayer()) {
        if (auto *Controls = PC->FindComponentByClass<UMythicControlsComponent>()) Controls->CancelHeldInput();
    }
    const FMythicEntityPresentationView Person(GetWorld(), Speaker);
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer()); Local && Person.IsVisible()) {
        const FVector Point = Person.GetPresentationAnchorWorldLocation() - FVector::UpVector * FMythicUIStyle::Get().SpeakerDrop;
        Local->FrameConversation(*this, Point, Speaker);
    }
    Transcript->ScrollToStart();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
}

void UMythicSpeakerPage::NativeOnDeactivated() {
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->ReleaseMenuView(*this);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    Super::NativeOnDeactivated();
}

void UMythicSpeakerPage::ScrollReading(float Amount) {
    Transcript->SetScrollOffset(FMath::Clamp(Transcript->GetScrollOffset() + Amount, 0.f, Transcript->GetScrollOffsetOfEnd()));
}

FReply UMythicSpeakerPage::NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) {
    const auto &Style = FMythicUIStyle::Get();
    if (Event.GetKey() == EKeys::Gamepad_RightY && FMath::Abs(Event.GetAnalogValue()) > Style.DetailStickThreshold) {
        ScrollReading(-Event.GetAnalogValue() * Style.DetailScrollSpeed * GetWorld()->GetDeltaSeconds());
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

FReply UMythicSpeakerPage::NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    const FKey Key = Event.GetKey();
    if (Key == EKeys::PageUp || Key == EKeys::PageDown) {
        const float Page = Transcript->GetCachedGeometry().GetLocalSize().Y;
        ScrollReading(Key == EKeys::PageUp ? -Page : Page);
        return FReply::Handled();
    }
    return Super::NativeOnKeyDown(Geometry, Event);
}
