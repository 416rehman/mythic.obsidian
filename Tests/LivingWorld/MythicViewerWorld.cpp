#include "Tests/LivingWorld/MythicViewerWorld.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

FViewerWorld::FViewerWorld() : Game(NewObject<UGameInstance>(GEngine)) {}

FViewerWorld::~FViewerWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }

bool FViewerWorld::Start(FAutomationTestBase& Test, int32 Count, double Separation) {
    Game->InitializeStandalone();
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Mode = World->GetAuthGameMode();
    if (!Test.TestTrue(TEXT("The game mode supplies the player Blueprint"),
        Mode && Mode->DefaultPawnClass && Mode->DefaultPawnClass->IsChildOf(AMythicCharacter_Player::StaticClass()))) return false;
    Viewers.SetNumZeroed(Count);
    for (int32 Index = 0; Index < Viewers.Num(); ++Index) {
        auto* State = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player state"), State)) return false;
        InitializeAbilityTestPlayer(State, false);
        auto* Pawn = InitializeAbilityTestAvatar(State, Mode->DefaultPawnClass.Get());
        auto* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
        if (!Test.TestTrue(TEXT("The observer possesses the actual pawn"), PC && PC->GetPawn() == Pawn)) return false;
        Pawn->SetActorLocation(FVector(0., Index * Separation, 200.), false, nullptr, ETeleportType::TeleportPhysics);
        PC->SetViewTarget(Pawn);
        PC->SetControlRotation(FRotator::ZeroRotator);
        Viewers[Index] = PC;
    }
    return true;
}
#endif
