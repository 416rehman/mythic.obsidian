
#include "Misc/AutomationTest.h"
#include "AI/Party/PartySubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCompanionRoutesTest, "Mythic.Party.Mass.OrdersAndRestore",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCompanionRoutesTest::RunTest(const FString &) {
    constexpr int32 Count = 6;
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (!Living || !Living->IsSystemActive() || !Parties || !Mass || !Players) return false;
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!Player) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto *Leader = InitializeAbilityTestAvatar<AMythicPlayerController>(Player);
    if (!Leader) return false;
    const auto Key = Player->GetCanonicalPlayerKey();
    Players->RegisterPlayer(Key, Player, CastChecked<AMythicPlayerController>(Leader->GetController()));
    auto &Manager = Mass->GetMutableEntityManager();
    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    const auto *Grid = Living->GetTerritoryGrid();
    const auto Origin = Grid->CellToWorld(FMythicCellCoord(Grid->GetWidth() / 2, Grid->GetHeight() / 2));
    const auto Spacing = Leader->GetSimpleCollisionRadius() * 4.f;
    Leader->SetActorLocation(Origin);
    TArray<FMythicEntityId> Ids;
    TArray<FMassEntityHandle> Original;
    for (int32 i = 0; i < Count; ++i) {
        const auto Entity = MythicTestIdentity::SpawnNpc(*Living, MythicTestIdentity::GuardRole(), Faction,
            Origin + FVector((i + 1) * Spacing, 0., 0.));
        if (!Entity.IsSet()) return false;
        const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        if (!TestTrue(TEXT("a visible NPC joins"), Parties->AddCompanion(Key, Id))) return false;
        TestFalse(TEXT("duplicate recruitment refused"), Parties->AddCompanion(Key, Id));
        FMythicBelief Fact;
        Fact.EventTag = MythicTestIdentity::GuardRole();
        Fact.Subject = Id;
        Fact.Confidence = 1.f;
        Living->GetMinds()->Learn(Id, Fact, World->GetSubsystemChecked<UMythicClockSubsystem>()->GetWorldTime());
        Ids.Add(Id);
        Original.Add(Entity);
    }
    const auto Destination = Origin + FVector(0., Count * Spacing, 0.);
    TestEqual(TEXT("every member can follow"), Parties->IssueOrders(Key, EMythicCompanionOrder::Follow), Count);
    Parties->UpdateRoutes(Manager);
    for (const auto Entity : Original) {
        const auto &Route = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
        TestTrue(TEXT("the leader is approached with room for both capsules"),
            Route.bTravel && Route.bInParty && FVector::DistSquaredXY(Route.Destination, Origin) > FMath::Square(Leader->GetSimpleCollisionRadius()));
    }
    TestEqual(TEXT("all wait in place"), Parties->IssueOrders(Key, EMythicCompanionOrder::Hold), Count);
    Parties->UpdateRoutes(Manager);
    for (const auto Entity : Original) {
        TestFalse(TEXT("waiting cancels a pending route"), Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).bTravel);
    }
    TestEqual(TEXT("refuse an attack against a companion"),
        Parties->IssueOrders(Key, EMythicCompanionOrder::AttackTarget, {}, Ids[0]), 0);
    TestEqual(TEXT("all move to the rally point"), Parties->IssueOrders(Key, EMythicCompanionOrder::MoveTo, Destination), Count);
    Parties->UpdateRoutes(Manager);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    FName Diagnostic;
    auto Frame = Living->PrepareLivingWorld(Bytes, Diagnostic);
    if (!TestTrue(TEXT("load a traveling party through world persistence"),
        !Writer.IsError() && Frame.IsValid() && Living->InstallLivingWorld(*Frame))) return false;

    const auto Restored = Parties->PartyView(Key);
    if (!TestEqual(TEXT("one member per person"), Restored.Num(), Count)) return false;
    for (int32 i = 0; i < Count; ++i) {
        const auto &Member = Restored[i];
        const auto Entity = Member.SourceEntity;
        if (!TestTrue(TEXT("new handle and intact identity"), !Manager.IsEntityValid(Original[i]) && Manager.IsEntityActive(Entity)
            && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == Ids[i]
            && Parties->IsCompanionEntity(Entity) && Member.PersistedEntityId == Ids[i])) return false;
        const auto *Owner = Parties->FindLeaderKey(Ids[i]);
        const auto *Mind = Living->GetMinds()->Find(Ids[i]);
        TestTrue(TEXT("restored membership, intention and memory"), Owner && *Owner == Key && !Member.bFollowing
            && Member.RallyPoint.Equals(Destination) && Mind && !Mind->Beliefs.IsEmpty());
        const MythicNpcSpawner::FAgentSite Site{Entity, Member.Position};
        MythicNpcSpawner::ActivateAgents(Manager, *Living, MakeArrayView(&Site, 1));
    }
    Parties->UpdateRoutes(Manager);
    for (const auto &Member : Restored) {
        const auto &Route = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Member.SourceEntity);
        TestTrue(TEXT("the route resumes on the new handle"), Route.bInParty && Route.bTravel && Route.Destination.Equals(Destination));
    }
    const auto Leaving = Restored[0].SourceEntity;
    TestTrue(TEXT("a companion can depart"), Parties->RemoveCompanion(Key, Ids[0]));
    TestFalse(TEXT("departure hands control back to the NPC"), Parties->IsCompanionEntity(Leaving)
        || Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Leaving).bInParty || Parties->FindLeaderKey(Ids[0]));
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPartyLoyaltyDeltaTest,
    "Mythic.Party.LoyaltyDelta",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPartyLoyaltyDeltaTest::RunTest(const FString &Parameters) {
    auto Delta = &UMythicPartySubsystem::ComputeLoyaltyDelta;
    const float Tol = 1.e-4f;

    TestEqual(TEXT("Hostile -> -0.10"), Delta(EMythicMoralSeverity::Hostile, 1.0f, 1.0f), -0.10f, Tol);
    TestEqual(TEXT("Condemn -> -0.06"), Delta(EMythicMoralSeverity::Condemn, 1.0f, 1.0f), -0.06f, Tol);
    TestEqual(TEXT("Disapprove -> -0.02"), Delta(EMythicMoralSeverity::Disapprove, 1.0f, 1.0f), -0.02f, Tol);

    TestEqual(TEXT("Ignore, no mercy -> 0.01"), Delta(EMythicMoralSeverity::Ignore, 0.0f, 1.0f), 0.01f, Tol);
    TestEqual(TEXT("Ignore, negative mercy -> 0.01 (mercy must be > 0)"),
              Delta(EMythicMoralSeverity::Ignore, -0.5f, 1.0f), 0.01f, Tol);

    TestEqual(TEXT("Ignore, mercy, Tend=0 -> 0.015"), Delta(EMythicMoralSeverity::Ignore, 0.5f, 0.0f), 0.015f, Tol);
    TestEqual(TEXT("Ignore, mercy, Tend=0.5 -> 0.030"), Delta(EMythicMoralSeverity::Ignore, 0.5f, 0.5f), 0.030f, Tol);
    TestEqual(TEXT("Ignore, mercy, Tend=1 -> 0.045"), Delta(EMythicMoralSeverity::Ignore, 0.5f, 1.0f), 0.045f, Tol);

    TestEqual(TEXT("Ignore, mercy exactly 0 -> 0.01 (not the mercy branch)"),
              Delta(EMythicMoralSeverity::Ignore, 0.0f, 0.0f), 0.01f, Tol);

    TestTrue(TEXT("higher Tend -> larger mercy reward"),
             Delta(EMythicMoralSeverity::Ignore, 1.0f, 1.0f) > Delta(EMythicMoralSeverity::Ignore, 1.0f, 0.0f));

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPartyRestRecoveryTest,
    "Mythic.Party.RestRecovery",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPartyRestRecoveryTest::RunTest(const FString &Parameters) {
    auto Rested = &UMythicPartySubsystem::ComputeRestedLoyalty;
    auto Decayed = &UMythicPartySubsystem::ComputeDecayedBetrayal;
    const float Tol = 1.e-4f;

    TestEqual(TEXT("interior recovery adds"), Rested(0.50f, 0.02f), 0.52f, Tol);
    TestEqual(TEXT("recovery clamps at 1.0"), Rested(0.99f, 0.02f), 1.0f, Tol);
    TestEqual(TEXT("already-full stays 1.0"), Rested(1.0f, 0.02f), 1.0f, Tol);
    TestEqual(TEXT("zero recovery is a no-op"), Rested(0.40f, 0.0f), 0.40f, Tol);

    TestEqual(TEXT("interior pressure cools"), Decayed(5.0f, 0.1f), 4.9f, Tol);
    TestEqual(TEXT("decay clamps at 0"), Decayed(0.05f, 0.1f), 0.0f, Tol);
    TestEqual(TEXT("already-zero stays 0"), Decayed(0.0f, 0.1f), 0.0f, Tol);
    TestEqual(TEXT("zero decay is a no-op"), Decayed(3.0f, 0.0f), 3.0f, Tol);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPartyBetrayalPressureGainTest,
    "Mythic.Party.BetrayalPressureGain",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPartyBetrayalPressureGainTest::RunTest(const FString &Parameters) {
    auto Gain = &UMythicPartySubsystem::ComputeBetrayalPressureGain;
    const float Tol = 1.e-4f;
    const float Trigger = -0.1f, Mult = 2.0f;

    TestEqual(TEXT("delta -0.2 -> 0.4"), Gain(-0.2f, Trigger, Mult), 0.4f, Tol);
    TestEqual(TEXT("delta -0.5 -> 1.0"), Gain(-0.5f, Trigger, Mult), 1.0f, Tol);

    TestEqual(TEXT("delta exactly -0.1 (not < -0.1) -> 0"), Gain(-0.1f, Trigger, Mult), 0.0f, Tol);
    TestEqual(TEXT("mild negative -0.05 -> 0"), Gain(-0.05f, Trigger, Mult), 0.0f, Tol);

    TestEqual(TEXT("positive delta +0.3 -> 0"), Gain(0.3f, Trigger, Mult), 0.0f, Tol);
    TestEqual(TEXT("zero delta -> 0"), Gain(0.0f, Trigger, Mult), 0.0f, Tol);

    TestEqual(TEXT("forgiving trigger -0.3 ignores -0.2"), Gain(-0.2f, -0.3f, Mult), 0.0f, Tol);
    TestEqual(TEXT("multiplier 3.0 on -0.2 -> 0.6"), Gain(-0.2f, Trigger, 3.0f), 0.6f, Tol);

    return true;
}
