#include "Misc/AutomationTest.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicIdentitySettings.h"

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
    using EProbe = EMythicArrivalProbe;
    const auto &Rules = UMythicIdentitySettings::Get();
    const auto &Tuning = *GetDefault<UMythicClockSettings>();
    const int32 Cadence = Tuning.FindCadence(Tuning.GroundingCadenceId);
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!TestTrue(TEXT("Arrival uses the real Clock and shipped placement settings"),
        Clock && Rules.HasValidPlacement() && Tuning.Cadences.IsValidIndex(Cadence)
        && Tuning.Cadences[Cadence].IntervalSeconds > 0. && Tuning.Cadences[Cadence].ClientBudget > 0
        && Tuning.Cadences[Cadence].ServerBudget > 0 && Tuning.Cadences[Cadence].HostBudget > 0)) return false;
    Pawn->SetActorLocation(Start);
    Pawn->BeginSpawnGrounding();
    Pawn->Restart();
    Clock->SetPaused(true);
    World->Tick(LEVELTICK_All, float(Tuning.Cadences[Cadence].IntervalSeconds));
    FVector Anchor;
    if (!TestTrue(TEXT("A paused calendar still advances arrival while absent collision holds the player"),
        Pawn->Arrival && Pawn->Arrival->Stage == EProbe::NoFloor && Pawn->GetPendingSpawnGroundingAnchor(Anchor)
        && Anchor.Equals(Start) && Pawn->GetActorLocation().Equals(Start) && Pawn->GetCharacterMovement()->MovementMode == MOVE_None)) return false;

    double Now = World->GetRealTimeSeconds();
    const uint32 Initial = Pawn->SpawnGrounding.Revision;
    Pawn->SetActorLocation(Destination);
    Pawn->TickSpawnGrounding(Now);
    Pawn->ServerReportSpawnGrounding_Implementation(Initial, EProbe::Ready);
    if (!TestTrue(TEXT("A server move starts a fresh arrival and drops earlier readiness"),
        Pawn->Arrival && Pawn->GetPendingSpawnGroundingAnchor(Anchor) && Anchor.Equals(Destination)
        && Pawn->SpawnGrounding.Revision != Initial && Pawn->Arrival->OwnerReport == EProbe::NoReport)) return false;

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
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("Collision at another spawn does not release the held pawn"), Pawn->Arrival && Pawn->GetPendingSpawnGroundingAnchor(Anchor))) return false;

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
    TestTrue(TEXT("The primary capsule starts in the overhang"),
        Pawn->ProbeGrounding(Destination, Candidate) == EProbe::Penetrating);
    const double NextRetry = Pawn->Arrival->NextAlternative;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("new collision restores the first probe without bypassing the retry deadline"), Pawn->Arrival
        && Pawn->Arrival->Candidate == 0 && Pawn->Arrival->NextAlternative == NextRetry
        && Pawn->GetActorLocation().Equals(Destination))) return false;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("another blocked check cannot advance the cursor before the retry deadline"),
        Pawn->Arrival && Pawn->Arrival->Candidate == 0 && Pawn->Arrival->NextAlternative == NextRetry)) return false;
    Now += Rules.ArrivalRetrySeconds;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("Authority proposes a clear grounded anchor while movement remains disabled"),
        Pawn->Arrival && Pawn->GetPendingSpawnGroundingAnchor(Anchor) && Pawn->SpawnGrounding.bOffered
        && Pawn->GetActorLocation().Equals(Anchor) && Pawn->GetCharacterMovement()->MovementMode == MOVE_None
        && Anchor.Equals(FVector(Destination.X, Destination.Y, HalfHeight + Rules.GroundClearance), Rules.ArrivalFloorTolerance))) return false;

    const uint32 Offer = Pawn->SpawnGrounding.Revision;
    Pawn->ServerReportSpawnGrounding_Implementation(Offer, EProbe::Streaming);
    Now += Rules.ArrivalRetrySeconds;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("A streaming owner holds this exact offer without spending a search pass"),
        Pawn->Arrival && Pawn->SpawnGrounding.Revision == Offer && Pawn->Arrival->Stage == EProbe::Streaming)) return false;

    // A WorldStatic object that ignores a pawn must not hide the real floor from that pawn's sweep.
    const auto Channel = Pawn->GetCapsuleComponent()->GetCollisionObjectType();
    OverhangCollision->SetCollisionResponseToChannel(Channel, ECR_Ignore);
    OverhangCollision->SetBoxExtent(FVector(Rules.LocalScatterRadius + HalfHeight, Rules.LocalScatterRadius + HalfHeight, HalfHeight));
    Overhang->SetActorLocation(Anchor);
    TestTrue(TEXT("Nonblocking static decoration is transparent to the arrival capsule"),
        Pawn->ProbeGrounding(Anchor, Candidate) == EProbe::Ready && Candidate.Equals(Anchor, Rules.ArrivalFloorTolerance));

    Pawn->ServerReportSpawnGrounding_Implementation(Offer, EProbe::FloorMismatch);
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("An owner rejection of valid server ground advances a bounded authority search"),
        Pawn->Arrival && Pawn->SpawnGrounding.Revision != Offer && Pawn->SpawnGrounding.bOffered
        && !Pawn->GetActorLocation().Equals(Anchor) && FVector::DistXY(Destination, Pawn->GetActorLocation()) <= Rules.LocalScatterRadius
        && Pawn->Arrival->Origin.Equals(Destination))) return false;
    const uint32 Replacement = Pawn->SpawnGrounding.Revision;
    const FVector Rejected = Pawn->GetActorLocation();
    Pawn->ServerReportSpawnGrounding_Implementation(Offer, EProbe::Ready);
    TestTrue(TEXT("The original offer cannot confirm a replacement"), Pawn->Arrival->OwnerReport == EProbe::NoReport);

    Pawn->ServerReportSpawnGrounding_Implementation(Replacement, EProbe::Ready);
    OverhangCollision->SetCollisionResponseToChannel(Channel, ECR_Block);
    Now += Rules.ArrivalRetrySeconds;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("Server obstruction revokes even an acknowledged offer"),
        Pawn->Arrival && Pawn->SpawnGrounding.bPending && !Pawn->SpawnGrounding.bOffered
        && Pawn->SpawnGrounding.Revision != Replacement && Pawn->GetCharacterMovement()->MovementMode == MOVE_None)) return false;
    const int32 Cursor = Pawn->Arrival->Candidate;
    Now += Rules.ArrivalRetrySeconds;
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("A blocked pass resumes at different candidates without walking the origin"),
        Pawn->Arrival && Pawn->Arrival->Candidate != Cursor && Pawn->Arrival->Origin.Equals(Destination)
        && Pawn->GetActorLocation().Equals(Rejected))) return false;

    OverhangCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Pawn->TickSpawnGrounding(Now);
    if (!TestTrue(TEXT("Clear collision at the same coordinates is a new offer"), Pawn->Arrival
        && Pawn->SpawnGrounding.bOffered && Pawn->SpawnGrounding.Revision != Replacement
        && Pawn->GetActorLocation().Equals(Rejected, Rules.ArrivalFloorTolerance))) return false;
    Pawn->ServerReportSpawnGrounding_Implementation(Replacement, EProbe::Ready);
    TestTrue(TEXT("A response for identical old coordinates is stale"), Pawn->Arrival->OwnerReport == EProbe::NoReport);
    const uint32 PreviousOwner = Pawn->SpawnGrounding.Revision;
    auto *Controller = Pawn->GetController();
    Controller->UnPossess();
    TestTrue(TEXT("Unpossessing releases the local loading task"), !Pawn->Arrival && !Pawn->SpawnGroundingLoadingTask);
    Controller->Possess(Pawn);
    Pawn->BeginSpawnGrounding();
    Pawn->TickSpawnGrounding(Now);
    Pawn->ServerReportSpawnGrounding_Implementation(PreviousOwner, EProbe::Ready);
    if (!TestTrue(TEXT("A new possession requires fresh proof"), Pawn->Arrival
        && Pawn->SpawnGrounding.bOffered && Pawn->Arrival->OwnerReport == EProbe::NoReport)) return false;
    Pawn->ServerReportSpawnGrounding_Implementation(Pawn->SpawnGrounding.Revision, EProbe::Ready);
    TestTrue(TEXT("The live revision and owner can acknowledge"), Pawn->Arrival->OwnerReport == EProbe::Ready);
    Pawn->TickSpawnGrounding(Now);
    TestTrue(TEXT("The authoritative floor releases the hold and unregisters all work"), !Pawn->GetPendingSpawnGroundingAnchor(Anchor)
        && !Pawn->Arrival && !Pawn->SpawnGroundingLoadingTask && !Clock->OnGroundingDue.IsBound()
        && Pawn->GetCharacterMovement()->MovementMode == MOVE_Walking && Pawn->GetActorLocation().Equals(Rejected, Rules.ArrivalFloorTolerance));
    return true;
}

#endif
