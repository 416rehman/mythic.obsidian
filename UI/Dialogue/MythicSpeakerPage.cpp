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
