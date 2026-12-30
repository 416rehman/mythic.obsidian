#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GameFramework/GameModeBase.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "World/Death/MythicGraves.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
bool ExerciseFallenViewer(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto* Viewer = Fixture.World->SpawnActor<AMythicPlayerController>(Fixture.World->GetAuthGameMode()->PlayerControllerClass);
    auto* Player = Viewer ? Viewer->GetPlayerState<AMythicPlayerState>() : nullptr;
    auto* Pawn = Fixture.World->SpawnActor<AMythicCharacter_Player>();
    if (!Test.TestTrue(TEXT("The shipped controller plays a character"), Player && Pawn
        && Player->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid(5, 6, 7, 8))))) return false;
    Viewer->Possess(Pawn);
    // The viewer faces the inscription, well below the top of the stone.
    const FVector Place(200., 0., -100.);
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(1, 2, 3, 4));
    UMythicGraves::FRecord Grave;
    Grave.Place = Place;
    Fixture.Living->GetGraves()->Bury(Id, Grave, Fixture.Living->GetTerritoryGrid()->WorldToCell(Place));
    auto& Sites = *Fixture.Living->GetSites();
    if (!Test.TestTrue(TEXT("A stone stands beside the player"), Sites.Show(*Fixture.Manager, Id))) return false;
    const auto* View = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Id));
    auto* Grants = Player->GetEntityActionGrantComponent();
    auto* Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    if (!Test.TestTrue(TEXT("The player can look at it"), View && Grants && Life)) return false;

    const auto Instance = View->Frame.Instance;
    const FMythicEntityPresentationView Presentation(Fixture.World, Instance);
    const auto Stone = Presentation.GetInteractionWorldLocation();
    Test.TestTrue(TEXT("Read aims at the stone below its prompt"),
        Stone.Z > Place.Z && Stone.Z < Presentation.GetPresentationAnchorWorldLocation().Z);
    TArray<FMythicReplicatedContextActionGrant> Offers;
    const auto AskAgain = [&] {
        Viewer->ServerRequestContextActionOfferRefresh(Instance);
        // The server answers a second request a moment later.
        ++GFrameCounter;
        Fixture.World->GetTimerManager().Tick(1.f);
        Grants->GatherCurrentActionGrantsForSubject(Instance, Offers);
    };
    AskAgain();
    if (!Test.TestEqual(TEXT("A living player can read it"), Offers.Num(), 1)) return false;

    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
    Notices->Bind(Viewer);
    const auto Here = Pawn->GetActorLocation();
    Pawn->SetActorLocation(Here - FVector(200., 0., 0.));
    Viewer->ServerExecuteContextAction(Instance, Offers[0].ActionTag, Offers[0].OfferRevision);
    Test.TestEqual(TEXT("A late press out of reach is silent"), Notices->NoticeCount, 0);
    AskAgain();
    Test.TestTrue(TEXT("Backing away removes the offer including disabled prompts"), Offers.IsEmpty());
    Pawn->SetActorLocation(Here);
    AskAgain();
    if (!Test.TestEqual(TEXT("Approaching restores one offer"), Offers.Num(), 1)) return false;

    // The camera stands beside the wall and sees the stone, while the character stands behind the wall.
    auto* Camera = Fixture.World->SpawnActor<AActor>();
    auto* Root = NewObject<USceneComponent>(Camera);
    Camera->SetRootComponent(Root);
    Root->RegisterComponent();
    Camera->SetActorLocationAndRotation(Stone - FVector(0., 200., 0.), FRotator(0., 90., 0.));
    auto* Wall = Fixture.World->SpawnActor<AActor>();
    auto* Shape = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Shape);
    Shape->InitBoxExtent(FVector(5., 50., 300.));
    Shape->SetCollisionProfileName(TEXT("BlockAll"));
    Shape->SetWorldLocation(FVector(Place.X / 2., 0., 0.));
    Shape->RegisterComponent();
    Viewer->SetViewTarget(Camera);
    // Obstruction can arrive between a visible prompt and the server receiving its input.
    Viewer->ServerExecuteContextAction(Instance, Offers[0].ActionTag, Offers[0].OfferRevision);
    Test.TestTrue(TEXT("An attempted read reports the obstruction once"),
        Notices->NoticeCount == 1 && Notices->LastNotice.Kind == EMythicNoticeKind::Warning
        && Notices->LastNotice.StackKey == CONTEXT_ACTION_REASON_OBSTRUCTED.GetTag().GetTagName());
    AskAgain();
    Test.TestTrue(TEXT("Seeing past the wall with the camera alone offers no action"), Offers.IsEmpty());
    Test.TestEqual(TEXT("Passing the blocked stone raises no more notices"), Notices->NoticeCount, 1);
    Wall->Destroy();
    Viewer->SetViewTarget(Pawn);
    AskAgain();
    if (!Test.TestTrue(TEXT("Without the wall the offer is back"), Offers.Num() == 1
        && Offers[0].State == EMythicContextActionGrantState::Available)) return false;

    const auto ReadsAs = [&](EMythicLifePhase Phase) {
        auto State = Life->GetLifeState();
        State.Phase = Phase;
        Life->RestoreLifeState(State, 0.);
        Viewer->ServerExecuteContextAction(Instance, Offers[0].ActionTag, Offers[0].OfferRevision);
        return Notices->LastNotice.Kind == EMythicNoticeKind::Dialogue;
    };
    Test.TestFalse(TEXT("A downed player cannot use the offer"), ReadsAs(EMythicLifePhase::Downed));
    Test.TestFalse(TEXT("A dead player cannot either"), ReadsAs(EMythicLifePhase::Dead));
    return Test.TestTrue(TEXT("It works again once the player is up"), ReadsAs(EMythicLifePhase::Alive));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFallenViewerTest, "Mythic.Interaction.FallenViewer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFallenViewerTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseFallenViewer);
}
#endif
