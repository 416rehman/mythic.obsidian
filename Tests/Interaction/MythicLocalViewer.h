#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"

/** Makes a test player local, so that what a player's own machine decides runs in a test world. */
struct FMythicLocalViewer {
    FMythicLocalViewer(UGameInstance &InGame, APlayerController &Player) : Game(InGame) {
        // A local player finds its world through its viewport.
        auto *Viewport = NewObject<UGameViewportClient>(GEngine);
        Viewport->Init(*Game.GetWorldContext(), &Game, false);
        Game.GetWorldContext()->GameViewport = Viewport;
        Local = NewObject<ULocalPlayer>(GEngine);
        Game.AddLocalPlayer(Local, FPlatformUserId::CreateFromInternalId(0));
        Player.SetPlayer(Local);
    }

    ~FMythicLocalViewer() {
        Game.RemoveLocalPlayer(Local);
        Game.GetWorldContext()->GameViewport = nullptr;
    }

    /** Points the player at Subject and tells whether it takes the focus. */
    bool Focuses(const FMythicEntityPresentationInstance &Subject) const {
        auto &Attention = *Local->GetSubsystem<UMythicEntityAttentionSubsystem>();
        FPlatformProcess::Sleep(1.f / Attention.GetAttentionConfiguration().DecisionRateHz);
        Attention.SetInteractionTarget(Subject);
        Attention.Tick(0.f);
        return Attention.GetFocusedInstance() == Subject;
    }

private:
    UGameInstance &Game;
    ULocalPlayer *Local;
};
#endif
