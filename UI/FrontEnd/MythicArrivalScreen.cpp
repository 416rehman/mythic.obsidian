// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicArrivalScreen.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "CommonTextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "LoadingScreenManager.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "UI/MythicUIManagerSubsystem.h"

bool UMythicArrivalScreen::ShouldShowLoadingScreen(FString &Reason) const {
    if (bRevealed) return false;
    const auto *Player = CastChecked<APlayerController>(GetOwner());
    const auto *State = Player->GetPlayerState<APlayerState>();
    if (!State || !State->IsOnlyASpectator()) {
        if (!IsValid(Player->GetPawn())) {
            OutfitDeadline.Reset();
            Reason = TEXT("Restoring the local player");
            return true;
        }
        const auto *Body = Player->GetPawn<AMythicCharacter_Player>();
        FVector Anchor;
        if (Body && Body->GetPendingSpawnGroundingAnchor(Anchor)) {
            OutfitDeadline.Reset();
            Reason = TEXT("Waiting for safe ground");
            return true;
        }
        if (Body && Body->AppearanceRenderer && !Body->AppearanceRenderer->IsReadyForArrival()) {
            // Placement can take longer than the entire outfit allowance.
            const double Now = GetWorld()->GetRealTimeSeconds();
            if (!OutfitDeadline) OutfitDeadline = Now + GetDefault<UMythicAppearanceSettings>()->ArrivalOutfitSeconds;
            if (Now < *OutfitDeadline) {
                Reason = TEXT("Waiting for the first dressed pose");
                return true;
            }
        }
    }
    // Later outfit changes and mounts must leave play uninterrupted.
    bRevealed = true;
    return false;
}

FText UMythicArrivalScreen::GetLoadingScreenStatus() const {
    if (OutfitDeadline) return NSLOCTEXT("MythicArrival", "Outfit", "Preparing gear");
    // The server assigns a seat after restoring inventory and condition, before choosing a landing.
    const auto *State = CastChecked<APlayerController>(GetOwner())->GetPlayerState<AMythicPlayerState>();
    return State && State->GetPartySeat().Number ? NSLOCTEXT("MythicArrival", "Ground", "Finding safe ground")
        : NSLOCTEXT("MythicArrival", "Restore", "Restoring character");
}

void UMythicTravelScreen::NativeConstruct() {
    Super::NativeConstruct();
    if (DefaultStatus.IsEmpty()) DefaultStatus = TravelState->GetText();
    Loader = UGameInstance::GetSubsystem<ULoadingScreenManager>(GetGameInstance());
    if (Loader.IsValid()) Loader->OnLoadingStatusChanged.AddUObject(this, &ThisClass::ChangeStatus);
    PresentStatus();
}

void UMythicTravelScreen::NativeDestruct() {
    if (Loader.IsValid()) Loader->OnLoadingStatusChanged.RemoveAll(this);
    Loader.Reset();
    UMythicUIManagerSubsystem::CancelTransition(StatusBlock);
    Super::NativeDestruct();
}

void UMythicTravelScreen::ChangeStatus() {
    UMythicUIManagerSubsystem::Transition(StatusBlock, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PresentStatus));
}

void UMythicTravelScreen::PresentStatus() {
    // Skip any stages that finished during the fade.
    const FText Status = Loader.IsValid() ? Loader->GetLoadingStatus() : FText::GetEmpty();
    TravelState->SetText(Status.IsEmpty() ? DefaultStatus : Status);
    const UWorld *World = GetWorld();
    const FText &Name = GetDefault<UMythicSessionSettings>()->StartingWorldName;
    const bool bKnown = !Status.IsEmpty() && !Name.IsEmpty() && World && UMythicAuthorityWorldSubsystem::IsPlayMap(*World);
    TravelDestination->SetText(Name);
    TravelDestination->SetVisibility(bKnown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(StatusBlock, ESlateVisibility::HitTestInvisible);
}
