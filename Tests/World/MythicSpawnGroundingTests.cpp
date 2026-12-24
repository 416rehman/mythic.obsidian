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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerPlacementTest, "Mythic.World.PlayerPlacement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerPlacementTest::RunTest(const FString &) {
    const auto &Policy = UMythicIdentitySettings::Get().PlayerPlacement;
    if (!TestTrue(TEXT("The shipped join and rise policy validates"), Policy.IsValid())) return false;
    auto Broken = Policy;
    Broken.Rise.Minimum = Broken.Rise.Maximum;
    TestFalse(TEXT("A zero-width rise is rejected"), Broken.IsValid());
    Broken = Policy;
    Broken.Samples = 0;
    TestFalse(TEXT("A search must have a positive budget"), Broken.IsValid());
    Broken = Policy;
    Broken.HostileLand = -1.f;
    TestFalse(TEXT("Hostile ground cannot earn a bonus"), Broken.IsValid());

    for (const auto &Band : {Policy.Join, Policy.Rise}) {
        FMythicArrivalBounds Bounds;
        Bounds.Origin = FVector(1200, -700, 300);
        Bounds.MinDistanceSq = FMath::Square(double(Band.Minimum));
        Bounds.MaxDistanceSq = FMath::Square(double(Band.Maximum));
        TestTrue(TEXT("The inner edge and changes of floor height are legal"),
            Bounds.InRange(Bounds.Origin + FVector(Band.Minimum, 0., Band.Maximum)));
        TestTrue(TEXT("The outer edge is legal"), Bounds.InRange(Bounds.Origin - FVector(0., Band.Maximum, 0.)));
        TestFalse(TEXT("Grounding cannot collapse the walk back"), Bounds.InRange(Bounds.Origin));
        TestFalse(TEXT("Grounding cannot move beyond the outer edge"),
            Bounds.InRange(Bounds.Origin - FVector(0., Band.Maximum + 1., 0.)));
    }

    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    World->InitializeActorsForPlay(FURL());
    auto *Controller = World->SpawnActor<APlayerController>();
    auto *State = World->SpawnActor<AMythicPlayerState>();
    if (!Controller || !State) return false;
    Controller->PlayerState = State;
    State->SetOwner(Controller);
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const FTransform Saved(FRotator(0., 75., 0.), FVector(-7000, 2900, 810));
    if (!TestTrue(TEXT("A return loads canonical identity"), State->AuthoritySetPersistentEntityId(Id, &Saved))) return false;
    FMythicPlayerSite Site;
    const auto *Class = AMythicCharacter_Player::StaticClass();
    FTransform Standing = Saved;
    Standing.AddToTranslation(FVector::UpVector * (GetDefault<AMythicCharacter_Player>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()
        + UMythicIdentitySettings::Get().GroundClearance));
    TestTrue(TEXT("A returning player stands on their saved ground and keeps their facing without a start actor"),
        MythicPlacement::FindPlayerSite(*Controller, Class, {}, 0, Site) && Site.Transform.Equals(Standing));
    TestFalse(TEXT("A rise cannot use a login transform when navigation is absent"),
        MythicPlacement::FindPlayerSite(*Controller, Class, Saved.GetLocation(), 0, Site));
    State->FinishArrival();
    TestNull(TEXT("Login placement is consumed exactly once"), State->GetLoginTransform());
    return true;
}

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

    FMythicArrivalBounds Rise;
    Rise.Origin = Start - FVector::ForwardVector * Rules.PlayerPlacement.Rise.Minimum;
    Rise.MinDistanceSq = FMath::Square(double(Rules.PlayerPlacement.Rise.Minimum));
    Rise.MaxDistanceSq = FMath::Square(double(Rules.PlayerPlacement.Rise.Maximum));
    Pawn->SetArrivalBounds(Rise);
    TestFalse(TEXT("A grounding retry cannot move a rise across the inner boundary"),
        Pawn->OfferGroundingLocation(Start - FVector::ForwardVector));
    TestTrue(TEXT("Rejecting the floor leaves the character in place"), Pawn->GetActorLocation().Equals(Start));
    Pawn->SetArrivalBounds({});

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
    const int32 LowerBefore = Pawn->Arrival->LowerColumns.Num();
    const double DepthBefore = Pawn->Arrival->ProbeDepth;
    const uint64 ProbesBefore = Pawn->Arrival->AlternateProbes;
    Now += Rules.ArrivalRetrySeconds;
    Pawn->TickSpawnGrounding(Now);
    const bool bSinglePassAdvanced = Pawn->Arrival
        && Pawn->Arrival->AlternateProbes - ProbesBefore == Rules.ArrivalProbeBudget
        && (Pawn->Arrival->Candidate != Cursor || Pawn->Arrival->LowerColumns.Num() != LowerBefore
            || !FMath::IsNearlyEqual(Pawn->Arrival->ProbeDepth, DepthBefore))
        && Pawn->Arrival->Origin.Equals(Destination)
        && Pawn->GetActorLocation().Equals(Rejected);
    if (!TestTrue(TEXT("A blocked pass advances the queued search without walking the origin"), bSinglePassAdvanced)) return false;

    const int32 MaxDrainPasses = FMath::Max(1, FMath::CeilToInt(Rules.ArrivalSearchDepth / HalfHeight) * Rules.ArrivalProbeBudget);
    for (int32 Drain = 0; Drain < MaxDrainPasses && Pawn->Arrival && Pawn->Arrival->Candidate == Cursor; ++Drain) {
        Now += Rules.ArrivalRetrySeconds;
        Pawn->TickSpawnGrounding(Now);
    }
    if (!TestTrue(TEXT("Draining lower columns resumes at different lateral candidates without walking the origin"),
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

    const auto JoinAt = [&](const FVector &Site) -> AMythicCharacter_Player * {
        auto *Guest = World->SpawnActor<AMythicPlayerState>();
        if (!Guest) return nullptr;
        InitializeAbilityTestPlayer(Guest, false);
        auto *Avatar = InitializeAbilityTestAvatar(Guest);
        if (!Avatar) return nullptr;
        Avatar->GetCapsuleComponent()->SetCollisionResponseToChannel(Channel, ECR_Ignore);
        Avatar->SetActorLocation(Site);
        Avatar->BeginSpawnGrounding();
        return Avatar;
    };
    Pawn->GetCapsuleComponent()->SetCollisionResponseToChannel(Channel, ECR_Ignore);
    const FVector SharedFloor(Destination.X, Destination.Y, Pawn->GetActorLocation().Z);
    const FVector ClearSite = SharedFloor - FVector::ForwardVector * Rules.LocalScatterRadius;
    Pawn->SetActorLocation(ClearSite);
    auto *First = JoinAt(SharedFloor);
    auto *Second = JoinAt(SharedFloor);
    if (!TestTrue(TEXT("Both arrivals start at the same coordinates"), First && Second
        && First->GetActorLocation().Equals(Second->GetActorLocation()))) return false;

    const auto Separated = [](const AMythicCharacter &A, const AMythicCharacter &B) {
        return FVector::DistXY(A.GetActorLocation(), B.GetActorLocation()) >=
            A.GetCapsuleComponent()->GetScaledCapsuleRadius() + B.GetCapsuleComponent()->GetScaledCapsuleRadius();
    };
    const auto &Pass = Tuning.Cadences[Cadence];
    Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
    if (!TestTrue(TEXT("The same batch reserves distinct offers even when player movement ignores other pawns"),
        First->SpawnGrounding.bOffered && Second->SpawnGrounding.bOffered && Separated(*First, *Second)
        && Separated(*Pawn, *First) && Separated(*Pawn, *Second))) return false;

    const uint32 Accepted = First->SpawnGrounding.Revision;
    Pawn->SetActorLocation(First->GetActorLocation());
    Now += Pass.IntervalSeconds;
    Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
    if (!TestTrue(TEXT("A walking player entering the offer forces a fresh server check"),
        First->Arrival && First->SpawnGrounding.Revision != Accepted && First->GetCharacterMovement()->MovementMode == MOVE_None)) return false;

    Pawn->SetActorLocation(ClearSite);
    Now += Rules.ArrivalRetrySeconds;
    Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
    // A dedicated test world has no local owner to acknowledge the floor.
    const auto ConfirmFloor = [&](AMythicCharacter_Player& Guest) {
        const auto& GuestOffer = Guest.SpawnGrounding;
        if (!GuestOffer.bPending || !GuestOffer.bOffered || Guest.IsLocallyControlled()) return;
        FVector GuestFloor;
        const EProbe Probe = Guest.ProbeGrounding(GuestOffer.Anchor, GuestFloor);
        if (TestTrue(TEXT("Guest confirms the offered height independently"),
            Probe == EProbe::Ready && GuestFloor.Equals(GuestOffer.Anchor, Rules.ArrivalFloorTolerance))) {
            Guest.ServerReportSpawnGrounding_Implementation(GuestOffer.Revision, Probe);
        }
    };
    ConfirmFloor(*First);
    ConfirmFloor(*Second);
    Clock->OnGroundingDue.Broadcast(Now + Pass.IntervalSeconds, Pass.HostBudget);
    TestTrue(TEXT("Both guests can walk after independent floor checks"),
        !Clock->OnGroundingDue.IsBound() && First->GetCharacterMovement()->MovementMode == MOVE_Walking
        && Second->GetCharacterMovement()->MovementMode == MOVE_Walking && Separated(*First, *Second));
    First->SetActorLocation(ClearSite);
    Second->SetActorLocation(SharedFloor - FVector::RightVector * Rules.LocalScatterRadius);
    Pawn->SetActorLocation(SharedFloor);
    const FVector HighStart = SharedFloor + FVector::UpVector * (HalfHeight * 2.);
    OverhangCollision->SetBoxExtent(FVector(Rules.LocalScatterRadius + HalfHeight, Rules.LocalScatterRadius + HalfHeight, HalfHeight / 2.));
    Overhang->SetActorLocation(HighStart);
    OverhangCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    auto *Late = JoinAt(HighStart);
    if (!TestTrue(TEXT("The ceiling covers the center and the first search ring"),
        Late && Late->ProbeGrounding(HighStart, Candidate) == EProbe::Penetrating
        && Late->ProbeGrounding(HighStart + FVector::ForwardVector * Rules.LocalScatterRadius, Candidate) == EProbe::Penetrating)) return false;
    const int32 DepthSteps = FMath::CeilToInt(Rules.ArrivalSearchDepth / HalfHeight);
    for (int32 PassIndex = 0; PassIndex <= DepthSteps && Late->Arrival; ++PassIndex) {
        Now += Rules.ArrivalRetrySeconds;
        ConfirmFloor(*Late);
        Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
    }
    TestTrue(TEXT("A late join finds the lower floor beside the occupied center and confirms it independently"),
        !Late->Arrival && Late->GetCharacterMovement()->MovementMode == MOVE_Walking
        && Separated(*Late, *Pawn) && Separated(*Late, *First) && Separated(*Late, *Second)
        && FMath::IsNearlyEqual(Late->GetActorLocation().Z, SharedFloor.Z, double(Rules.ArrivalFloorTolerance)));

    // A deep obstruction hides three sides of a fresh site. The far side is open at the intended height.
    const double Radius = Rules.LocalScatterRadius;
    const FVector Site = SharedFloor + FVector::ForwardVector * (Radius + HalfHeight) * 2.;
    Floor->SetActorLocation(FVector(Site.X, Site.Y, Floor->GetActorLocation().Z));
    OverhangCollision->SetBoxExtent(FVector(Radius + HalfHeight, Radius + Radius / 2., Rules.ArrivalSearchDepth + HalfHeight));
    Overhang->SetActorLocation(Site + FVector::RightVector * Radius);
    auto *Trapped = JoinAt(Site);
    if (!TestTrue(TEXT("a new arrival starts inside the obstruction"),
        Trapped && Trapped->ProbeGrounding(Site, Candidate) == EProbe::Penetrating)) return false;
    const int32 Budget = Rules.ArrivalProbeBudget;
    const int32 FirstSectorPasses = FMath::DivideAndRoundUp(1 + Budget, Budget);
    for (int32 Round = 0; Round < FirstSectorPasses && Trapped->Arrival && !Trapped->SpawnGrounding.bOffered; ++Round) {
        const uint64 Before = Trapped->Arrival->AlternateProbes;
        Now += Rules.ArrivalRetrySeconds;
        Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
        if (!TestTrue(TEXT("the alternate probe budget includes every lower sweep and recheck"),
            Trapped->Arrival && Trapped->Arrival->AlternateProbes - Before <= Rules.ArrivalProbeBudget)) return false;
    }
    if (!TestTrue(TEXT("the first sector batch finds the clear edge without descending blocked columns"),
        Trapped->SpawnGrounding.bOffered && Trapped->GetActorLocation().Y < Site.Y
        && Trapped->GetCharacterMovement()->MovementMode == MOVE_None)) return false;
    ConfirmFloor(*Trapped);
    Clock->OnGroundingDue.Broadcast(Now + Pass.IntervalSeconds, Pass.HostBudget);
    TestTrue(TEXT("the edge still requires the ordinary independent grounding check"),
        !Trapped->Arrival && Trapped->GetCharacterMovement()->MovementMode == MOVE_Walking);

    // Include uneven sector counts and a final partial batch without dropping or repeating a column.
    const int32 Directions = FMath::CeilToInt(UE_DOUBLE_TWO_PI * Budget);
    for (const bool bWide : {false, true}) {
        TSet<FIntPoint> Visited;
        for (int32 Column = 0; Column < Budget * Directions; ++Column) {
            const auto Index = FMythicArrivalProgress::SearchColumn(Column, Budget, Directions, Budget, bWide);
            if (!TestTrue(TEXT("each offered column belongs to the authored grid"),
                Index.X > 0 && Index.X <= Budget && Index.Y >= 0 && Index.Y < Directions)) return false;
            Visited.Add(Index);
        }
        TestEqual(TEXT("one visit per lateral column before wrap"), Visited.Num(), Budget * Directions);
    }

    // A solid obstruction wider than LocalScatterRadius escapes to a clear shell within ArrivalStreamingRadius.
    const FVector WideSite = Site + FVector::ForwardVector * (Rules.ArrivalStreamingRadius * 2.5);
    FloorCollision->SetBoxExtent(FVector(Rules.ArrivalStreamingRadius + HalfHeight, Rules.ArrivalStreamingRadius + HalfHeight, 10));
    Floor->SetActorLocation(FVector(WideSite.X, WideSite.Y, Floor->GetActorLocation().Z));
    OverhangCollision->SetBoxExtent(FVector(Radius + HalfHeight * 2., Radius + HalfHeight * 2., Rules.ArrivalSearchDepth + HalfHeight));
    Overhang->SetActorLocation(WideSite);
    auto *Buried = JoinAt(WideSite);
    if (!TestTrue(TEXT("a buried arrival starts inside a solid wider than LocalScatterRadius"),
        Buried && Buried->ProbeGrounding(WideSite, Candidate) == EProbe::Penetrating
        && Buried->ProbeGrounding(WideSite + FVector::ForwardVector * Radius, Candidate) == EProbe::Penetrating)) return false;
    const int32 EscapePassBudget = FMath::DivideAndRoundUp(1 + Budget + Budget * DepthSteps + Budget, Budget) + 1;
    for (int32 Round = 0; Round < EscapePassBudget && Buried->Arrival && !Buried->SpawnGrounding.bOffered; ++Round) {
        const uint64 Before = Buried->Arrival->AlternateProbes;
        Now += Rules.ArrivalRetrySeconds;
        Clock->OnGroundingDue.Broadcast(Now, Pass.HostBudget);
        if (!TestTrue(TEXT("escape probing respects the alternate probe budget"),
            Buried->Arrival && Buried->Arrival->AlternateProbes - Before <= Rules.ArrivalProbeBudget)) return false;
    }
    const double EscapeDist = FVector::DistXY(WideSite, Buried->GetActorLocation());
    if (!TestTrue(TEXT("the escape search offers a clear spot inside ArrivalStreamingRadius without walking"),
        Buried->SpawnGrounding.bOffered && EscapeDist > Radius && EscapeDist <= Rules.ArrivalStreamingRadius
        && Buried->GetCharacterMovement()->MovementMode == MOVE_None)) return false;
    ConfirmFloor(*Buried);
    Clock->OnGroundingDue.Broadcast(Now + Pass.IntervalSeconds, Pass.HostBudget);
    TestTrue(TEXT("the escaped arrival still requires the ordinary independent grounding check"),
        !Buried->Arrival && Buried->GetCharacterMovement()->MovementMode == MOVE_Walking);

    int32 EscapeCount = 0;
    FMythicArrivalProgress::EscapeOffset(0, Radius, Rules.ArrivalStreamingRadius, Budget, EscapeCount);
    TSet<FIntVector> EscapePoints;
    for (int32 Step = 0; Step < EscapeCount; ++Step) {
        const FVector2D Offset = FMythicArrivalProgress::EscapeOffset(Step, Radius, Rules.ArrivalStreamingRadius, Budget, EscapeCount);
        const double OffsetDist = Offset.Size();
        if (!TestTrue(TEXT("each escape offset stays strictly outside LocalScatterRadius and inside ArrivalStreamingRadius"),
            OffsetDist > Radius && OffsetDist <= Rules.ArrivalStreamingRadius + UE_KINDA_SMALL_NUMBER)) return false;
        EscapePoints.Add(FIntVector(FMath::RoundToInt(Offset.X), FMath::RoundToInt(Offset.Y), 0));
    }
    TestTrue(TEXT("escape offsets produce a non-empty set of distinct candidates"), EscapeCount > 0 && EscapePoints.Num() == EscapeCount);

    return true;
}

#endif
