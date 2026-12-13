#include "Misc/AutomationTest.h"
#include "Components/SphereComponent.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/POI/MythicLandmarkPOI.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/POI/MythicPOIReplicator.h"
#include "World/POI/MythicTags_POI.h"
#include "Containers/Set.h"
#include "World/POI/MythicPOIDiscoveryRules.h"
#include "Player/FastTravel/MythicFastTravelRules.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPOIDiscoveryTest,
    "Mythic.World.POIDiscovery",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPOIDiscoveryTest::RunTest(const FString &Parameters) {
    const float R = 800.0f;
    const float RSq = R * R;
    TestTrue(TEXT("at the anchor → within"), MythicPOIDiscovery::IsWithinDiscoveryRadius(0.0f, RSq));
    TestTrue(TEXT("just inside the radius → within"), MythicPOIDiscovery::IsWithinDiscoveryRadius((R - 1.0f) * (R - 1.0f), RSq));
    TestTrue(TEXT("exactly at the radius → within (inclusive)"), MythicPOIDiscovery::IsWithinDiscoveryRadius(RSq, RSq));
    TestFalse(TEXT("just beyond the radius → not within"), MythicPOIDiscovery::IsWithinDiscoveryRadius((R + 1.0f) * (R + 1.0f), RSq));
    TestFalse(TEXT("zero radius → never within (disabled zone)"), MythicPOIDiscovery::IsWithinDiscoveryRadius(0.0f, 0.0f));

    TestTrue(TEXT("authority + player + not unlocked → register"),
             MythicPOIDiscovery::ShouldRegisterDiscovery( true, true, false));
    TestFalse(TEXT("no authority → never register"),
              MythicPOIDiscovery::ShouldRegisterDiscovery( false, true, false));
    TestFalse(TEXT("non-player overlapper → never register"),
              MythicPOIDiscovery::ShouldRegisterDiscovery( true, false, false));
    TestFalse(TEXT("already unlocked → never re-register (world-shared one-shot)"),
              MythicPOIDiscovery::ShouldRegisterDiscovery( true, true, true));

    TSet<int32> Unlocked;
    const int32 POI = 5;
    const bool bFirst = MythicPOIDiscovery::ShouldRegisterDiscovery(true, true, Unlocked.Contains(POI));
    TestTrue(TEXT("first overlap registers the POI"), bFirst);
    Unlocked.Add(POI);
    const bool bSecond = MythicPOIDiscovery::ShouldRegisterDiscovery(true, true, Unlocked.Contains(POI));
    TestFalse(TEXT("second overlap of an unlocked POI is idempotent (no re-register)"), bSecond);

    TSet<int32> UnlockedPOIs;
    UnlockedPOIs.Add(5);
    UnlockedPOIs.Add(9);
    TestTrue(TEXT("both POIs unlocked → fast-travel between"),
             MythicFastTravel::CanFastTravelBetween(UnlockedPOIs, 5, 9, false));
    TestFalse(TEXT("undiscovered destination POI → cannot fast-travel"),
              MythicFastTravel::CanFastTravelBetween(UnlockedPOIs, 5, 42, false));
    TestFalse(TEXT("wilderness source (INDEX_NONE) → cannot fast-travel"),
              MythicFastTravel::CanFastTravelBetween(UnlockedPOIs, INDEX_NONE, 9, false));
    TestFalse(TEXT("blocked (combat) → cannot fast-travel between unlocked POIs"),
              MythicFastTravel::CanFastTravelBetween(UnlockedPOIs, 5, 9, true));

    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldPOIProjectionTest, "Mythic.Scope.POIProjection",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldPOIProjectionTest::RunTest(const FString &) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("The authority starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *State = World->GetGameState<AMythicGameState>();
    auto *Owner = World->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    if (!TestNotNull(TEXT("The shipped game state supplies the projection slot"), State)
        || !TestNotNull(TEXT("The authority owns discoveries"), Owner)) {
        return false;
    }
    TestTrue(TEXT("The registry belongs only to this world"), Owner->GetOuter() == World);
    World->BeginPlay();
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *PublicWorld = AMythicLivingWorldReplicator::ForWorld(World);
    if (!TestNotNull(TEXT("The authority owns simulation"), Living)
        || !TestNotNull(TEXT("The same world supplies public views"), PublicWorld)) {
        return false;
    }
    PublicWorld->SyncProxies(Living);
    const auto &Factions = PublicWorld->GetAllFactionProxies();
    TestFalse(TEXT("Shipped factions reach the public view"), Factions.IsEmpty());
    for (const auto &Faction : Factions) {
        TestTrue(TEXT("Faction lookup resolves the published row by ID"),
                 PublicWorld->GetFactionProxy(Faction.FactionId) == &Faction);
        if (Faction.FactionTag.IsValid()) {
            TestTrue(TEXT("An inspect label resolves the same faction by tag"),
                     PublicWorld->FindFactionByTag(Faction.FactionTag) == &Faction);
        }
    }
    const auto &Territory = PublicWorld->GetAllTerritoryProxies();
    if (!Territory.IsEmpty()) {
        FMythicTerritoryProxyItem Found;
        TestTrue(TEXT("The territory lookup returns the published owner"),
                 PublicWorld->GetTerritoryProxy(Territory.Last().Cell, Found)
                     && Found.ControllingFaction == Territory.Last().ControllingFaction);
    }

    const auto *Landmark = GetDefault<AMythicLandmarkPOI>();
    const float Radius = CastChecked<USphereComponent>(Landmark->GetRootComponent())->GetUnscaledSphereRadius();
    const int32 Id = Landmark->GetUniqueID();
    const FVector Anchor = Landmark->GetActorLocation();
    const FText Name = FText::FromName(Landmark->GetFName());
    if (!TestTrue(TEXT("First discovery publishes the landmark"),
                  Owner->ServerUnlockPOI(Id, Anchor, TAG_POI_Landmark, Name, Radius))) {
        return false;
    }
    const auto *Projection = AMythicPOIReplicator::ForWorld(World);
    if (!TestNotNull(TEXT("The current game state resolves the projection"), Projection)) {
        return false;
    }
    TestFalse(TEXT("A second overlap cannot replace the published anchor"),
              Owner->ServerUnlockPOI(Id, Anchor + FVector::UpVector, TAG_POI_Landmark, Name, Radius));
    TestTrue(TEXT("The map and ledger agree on the unique landmark"),
             Projection->GetAllPOIs().Num() == 1 && Projection->GetAllPOIs()[0].Anchor == Anchor
             && Projection->GetAllPOIs()[0].POIId == Id && Owner->ResolveCurrentPOI(Anchor) == Id);
    World->SetGameState(nullptr);
    TestNull(TEXT("A detached game state drops the public view"), AMythicLivingWorldReplicator::ForWorld(World));
    TestNull(TEXT("A detached game state cannot return a stale projection"), AMythicPOIReplicator::ForWorld(World));
    World->SetGameState(State);
    TestTrue(TEXT("Rebinding also restores the world view"), AMythicLivingWorldReplicator::ForWorld(World) == PublicWorld);
    TestTrue(TEXT("A late game state picks up the current projection"), AMythicPOIReplicator::ForWorld(World) == Projection);

    const TArray<FSerializedPOIUnlock> Saved = Owner->GetUnlockedPOIsForSave();
    FMythicPOIRegistry Snapshot;
    if (!TestTrue(TEXT("The save builds a complete preflighted candidate"), Snapshot.Load(Saved))) {
        return false;
    }
    TArray<FSerializedPOIUnlock> Duplicate = Saved;
    Duplicate.Append(Saved);
    TestFalse(TEXT("A duplicate save cannot replace a valid candidate"), Snapshot.Load(Duplicate));
    TestTrue(TEXT("Restoring an earlier empty checkpoint removes discoveries from both readers"),
             Owner->Restore(FMythicPOIRegistry()) && !Owner->IsPOIUnlocked(Id) && Projection->GetAllPOIs().IsEmpty());
    TestTrue(TEXT("Reinstalling the saved world replaces the projection"),
             Owner->Restore(MoveTemp(Snapshot)) && Owner->ResolveCurrentPOI(Anchor) == Id
             && Projection->GetAllPOIs().Num() == Saved.Num() && Projection->GetAllPOIs()[0].POITag == TAG_POI_Landmark);
    return true;
}
#endif
