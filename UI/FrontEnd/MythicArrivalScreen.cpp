// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicArrivalScreen.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicCharacter_Player.h"
#include "Settings/MythicIdentitySettings.h"

bool UMythicArrivalScreen::ShouldShowLoadingScreen(FString &Reason) const {
    if (bRevealed) return false;
    const auto *Player = CastChecked<APlayerController>(GetOwner());
    const double Now = GetWorld()->GetRealTimeSeconds();
    // Late joiners need time to possess and stream their outfit before the pose timeout starts.
    if (!ArrivalDeadline) ArrivalDeadline = Now + UMythicIdentitySettings::Get().ArrivalWarningSeconds;
    const auto *State = Player->GetPlayerState<APlayerState>();
    if (Now < *ArrivalDeadline && !(State && State->IsOnlyASpectator())) {
        if (!Player->GetPawn()) {
            Reason = TEXT("Restoring the local player");
            return true;
        }
        const auto *Body = Player->GetPawn<AMythicCharacter_Player>();
        if (Body && Body->AppearanceRenderer && !Body->AppearanceRenderer->IsVisualReady()) {
            Reason = TEXT("Waiting for the first dressed pose");
            return true;
        }
    }
    // A later equipment swap, mount or respawn must never bring the travel screen back.
    bRevealed = true;
    return false;
}
