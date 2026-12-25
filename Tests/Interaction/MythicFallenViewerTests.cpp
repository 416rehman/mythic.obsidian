#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameFramework/GameModeBase.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "World/Death/MythicGraves.h"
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
    // The camera looks straight ahead here, so the top of the stone has to be near eye height.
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
    Viewer->ServerRequestContextActionOfferRefresh(Instance);
    TArray<FMythicReplicatedContextActionGrant> Offers;
    Grants->GatherCurrentActionGrantsForSubject(Instance, Offers);
    if (!Test.TestEqual(TEXT("A living player can read it"), Offers.Num(), 1)) return false;

    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
    Notices->Bind(Viewer);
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
