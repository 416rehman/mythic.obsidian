#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameMapsSettings.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Misc/App.h"
#include "Settings/MythicSessionSettings.h"

namespace MythicSessionFixture {
inline const AGameModeBase *GameModeDefaults() {
    const UClass *Mode = LoadClass<AGameModeBase>(nullptr, *UGameMapsSettings::GetGlobalDefaultGameMode());
    return Mode ? Mode->GetDefaultObject<AGameModeBase>() : nullptr;
}

inline AMythicGameState *Install(UWorld *World) {
    if (!World) return nullptr;
    const auto *Mode = GameModeDefaults();
    UClass *StateClass = Mode ? Mode->GameStateClass.Get() : nullptr;
    if (!StateClass || !StateClass->IsChildOf(AMythicGameState::StaticClass())) return nullptr;

    // PostInitializeComponents installs the GameState and applies its authored world-tier effect.
    // RPCs also need initialized actors, even in a standalone world without BeginPlay.
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    if (!World->AreActorsInitialized()) return nullptr;
    auto *State = World->SpawnActor<AMythicGameState>(StateClass, FTransform::Identity);
    return World->GetGameState() == State ? State : nullptr;
}

/** On a networked host the server clock keeps moving after the world finishes its tick. */
struct FNetworkFrame {
    explicit FNetworkFrame(AMythicGameState &State) : Host(State.bUseAuthorityFrameTime, true), FrameStart(FApp::GetCurrentTime()) {
        // A long test would otherwise sit at the frame limit, where the clock stops.
        FApp::SetCurrentTime(FPlatformTime::Seconds());
    }
    ~FNetworkFrame() { FApp::SetCurrentTime(FrameStart); }
    UE_NONCOPYABLE(FNetworkFrame);

private:
    TGuardValue<bool> Host;
    double FrameStart;
};

inline bool SetRule(UWorld *World, const FGameplayTag &Rule, float Value) {
    auto *State = World ? World->GetGameState<AMythicGameState>() : nullptr;
    const auto *Def = FMythicSessionRules::FindDefinition(GetDefault<UMythicSessionSettings>()->Rules, Rule);
    if (!State || !Def) return false;
    State->AuthoritySetSessionRule(Rule, Value, nullptr);
    return FMath::IsNearlyEqual(State->GetSessionRule(Rule), FMythicSessionRules::ClampToDefinition(*Def, Value));
}
}

#endif
