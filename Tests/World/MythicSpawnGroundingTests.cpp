#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpawnGroundingTest, "Mythic.World.SpawnGrounding",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnGroundingTest::RunTest(const FString &) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    AMythicPlayerState *Player = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("Possession uses a real player state"), Player)) {
        return false;
    }
    InitializeAbilityTestPlayer(Player);
    AMythicCharacter_Player *Pawn = InitializeAbilityTestAvatar(Player);
    if (!TestNotNull(TEXT("Production pawn has a local controller"), Pawn)) {
        return false;
    }

    const FVector Start(12500, 17700, 250);
    const FVector Destination = Start + FVector(2000, 0, 0);
    Pawn->SetActorLocation(Start);
    Pawn->BeginSpawnGrounding();
    Pawn->Restart();
    Pawn->TickSpawnGrounding();
    FVector Anchor;
    TestTrue(TEXT("A restart with no floor holds the intended position and movement"), Pawn->GetPendingSpawnGroundingAnchor(Anchor)
        && Anchor.Equals(Start) && Pawn->GetActorLocation().Equals(Start) && Pawn->GetCharacterMovement()->MovementMode == MOVE_None);

    Pawn->SetActorLocation(Destination);
    Pawn->TickSpawnGrounding();
    Pawn->ServerConfirmSpawnGrounding_Implementation(Start);
    TestTrue(TEXT("An explicit move updates the pending anchor and makes the prior readiness stale"),
        Pawn->GetPendingSpawnGroundingAnchor(Anchor) && Anchor.Equals(Destination) && !Pawn->bClientSpawnGroundingConfirmed);

    AActor *Floor = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Floor fixture exists"), Floor)) {
        return false;
    }
    UBoxComponent *FloorCollision = NewObject<UBoxComponent>(Floor);
    Floor->SetRootComponent(FloorCollision);
    FloorCollision->SetBoxExtent(FVector(400, 400, 10));
    FloorCollision->SetCollisionProfileName(TEXT("BlockAll"));
    FloorCollision->RegisterComponent();
    Floor->SetActorLocation(FVector(Start.X, Start.Y, -10));
    Pawn->TickSpawnGrounding();
    TestTrue(TEXT("Collision at another spawn does not release the held pawn"), Pawn->GetPendingSpawnGroundingAnchor(Anchor));

    Floor->SetActorLocation(FVector(Destination.X, Destination.Y, -10));
    AActor *Overhang = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Obstruction fixture exists"), Overhang)) {
        return false;
    }
    const float HalfHeight = Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    UBoxComponent *OverhangCollision = NewObject<UBoxComponent>(Overhang);
    Overhang->SetRootComponent(OverhangCollision);
    OverhangCollision->SetBoxExtent(FVector(100, 100, 10));
    OverhangCollision->SetCollisionProfileName(TEXT("BlockAll"));
    OverhangCollision->RegisterComponent();
    Overhang->SetActorLocation(Destination + FVector(0, 0, HalfHeight - 35.0f));

    FVector Candidate;
    TestFalse(TEXT("The primary sweep starts inside the obstruction"), Pawn->FindSafeSpawnGroundLocation(Destination, Candidate));
    const uint8 BeforeCooldown = Pawn->SpawnGroundingAlternateChecks;
    Pawn->TickSpawnGrounding();
    TestTrue(TEXT("The alternate scan does not repeat within its cooldown"), Pawn->GetPendingSpawnGroundingAnchor(Anchor)
        && Anchor.Equals(Destination) && Pawn->SpawnGroundingAlternateChecks == BeforeCooldown);

    Pawn->NextSpawnGroundingAlternateCheckAt = 0.0;
    Pawn->TickSpawnGrounding();
    TestTrue(TEXT("Authority selects an unobstructed grounded anchor before owner readiness"),
        Pawn->GetPendingSpawnGroundingAnchor(Anchor) && !Anchor.Equals(Destination) && !Pawn->bClientSpawnGroundingConfirmed
        && Pawn->GetActorLocation().Equals(Anchor) && Pawn->GetCharacterMovement()->MovementMode == MOVE_None);
    Pawn->ServerConfirmSpawnGrounding_Implementation(Destination);
    TestFalse(TEXT("Readiness at the obstructed anchor cannot confirm the alternate"), Pawn->bClientSpawnGroundingConfirmed);
    Pawn->ServerConfirmSpawnGrounding_Implementation(Anchor);
    Pawn->TickSpawnGrounding();
    TestFalse(TEXT("A floor at the confirmed anchor releases the hold"), Pawn->GetPendingSpawnGroundingAnchor(Anchor));
    const FVector Grounded = Pawn->GetActorLocation();
    TestTrue(TEXT("The released pawn is grounded at the same destination"),
        Pawn->GetCharacterMovement()->MovementMode == MOVE_Walking && Grounded.Equals(
            FVector(Destination.X, Destination.Y, Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0), 3.0));
    return true;
}

#endif
