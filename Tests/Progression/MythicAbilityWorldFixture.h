#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

/** Only for the standalone world created by this fixture; never operates on PIE or the editor world. */
inline void DestroyOwnedAbilityTestWorld(UGameInstance* Game) {
    if (!Game) return;
    UWorld* World=Game->GetWorld();
    check(World && World->WorldType==EWorldType::Game && World->GetGameInstance()==Game);
    UPackage* FixturePackage=World->GetPackage();
    const bool bOwnsTemporaryPackage=FixturePackage && FixturePackage->GetName().StartsWith(TEXT("/Temp/"));
    // A cue can finish loading after a standalone world is destroyed, even before BeginPlay.
    if (!World->bIsTearingDown) {
        World->BeginTearingDown();
    }
    if (World->HasBegunPlay()) {
        World->EndPlay(EEndPlayReason::Quit);
    }
    World->RemoveFromRoot();
    Game->Shutdown();
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    // The destroyed standalone fixture is never user-authored content. Its empty
    // temporary map package can otherwise keep the editor's save prompt blocked.
    if (bOwnsTemporaryPackage) FixturePackage->SetDirtyFlag(false);
}

struct FMythicAbilityTestWorld {
    UGameInstance *GameInstance = nullptr;
    UWorld *World = nullptr;

    FMythicAbilityTestWorld() = default;
    UE_NONCOPYABLE(FMythicAbilityTestWorld);

    ~FMythicAbilityTestWorld() {
        DestroyOwnedAbilityTestWorld(GameInstance);
    }

    bool Start(FAutomationTestBase &Test) {
        if (!Test.TestNotNull(TEXT("engine is available"), GEngine)) return false;
        GameInstance = NewObject<UGameInstance>(GEngine);
        GameInstance->InitializeStandalone();
        World = GameInstance->GetWorld();
        return Test.TestNotNull(TEXT("standalone world exists"), World);
    }
};
#endif
