#include "Replication/MythicNpcSendProcessor.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_REPLICATION_COMPILE_SERVER_CODE
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityManager.h"
#include "MassLODSubsystem.h"
#include "MassReplicationTrait.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcDetailTest, "Mythic.Replication.NpcSend.DetailFollowsDistance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcDetailTest::RunTest(const FString&) {
    auto Settings = GetDefault<UMassReplicationTrait>()->Params;
    Settings.BufferHysteresisOnDistancePercentage = 10.f;
    for (int32 Level = EMassLOD::High; Level <= EMassLOD::Off; ++Level) {
        Settings.LODDistance[Level] = 1000.f * Level;
        Settings.LODMaxCountPerViewer[Level] = MAX_int32;
    }
    Settings.LODMaxCountPerViewer[EMassLOD::High] = 2;
    FMythicNpcDetail Detail;
    Detail.Begin(Settings);
    const auto Read = [&Detail](float Distance, EMassLOD::Type Prior = EMassLOD::Off) { return Detail.Read(Prior, FMath::Square(Distance)); };
    TestTrue(TEXT("Every distance has its own detail"), Read(500.f) == EMassLOD::High && Read(1500.f) == EMassLOD::Medium
        && Read(2500.f) == EMassLOD::Low && Read(3500.f) == EMassLOD::Off);
    TestTrue(TEXT("An NPC at the edge does not flicker between two levels"), Read(1950.f, EMassLOD::Low) == EMassLOD::Low
        && Read(1850.f, EMassLOD::Low) == EMassLOD::Medium && Read(1950.f, EMassLOD::Medium) == EMassLOD::Medium);

    for (const float Distance : {100.f, 400.f}) Detail.Count(EMassLOD::Off, FMath::Square(Distance));
    Detail.ApplyLimits();
    TestTrue(TEXT("Two NPCs fit in the highest detail"), Read(100.f) == EMassLOD::High && Read(400.f) == EMassLOD::High);

    Detail.Begin(Settings);
    for (const float Distance : {100.f, 400.f, 900.f}) Detail.Count(EMassLOD::Off, FMath::Square(Distance));
    Detail.ApplyLimits();
    return TestTrue(TEXT("The farthest of three gets less detail"), Read(100.f) == EMassLOD::High && Read(900.f) == EMassLOD::Medium);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcSendTest, "Mythic.Replication.NpcSend.RowsFollowTheCamera",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcSendTest::RunTest(const FString&) {
    return RunNpcTest(*this, [](FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
        const auto* Template = UMythicPopulationSettings::Get().Agents.Template.LoadSynchronous();
        const auto* Trait = Cast<UMassReplicationTrait>(Template->FindTrait(UMassReplicationTrait::StaticClass()));
        auto& World = *Fixture.World;
        auto& Manager = *Fixture.Manager;
        auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto* Cameras = World.GetSubsystem<UMassLODSubsystem>();
        if (!Test.TestTrue(TEXT("A player looks at the world"), Trait && Views && Cameras && Fixture.SpawnPlayer())) return false;

        // A test world is standalone, where NPCs do not carry what the sender needs.
        const auto& Settings = Manager.GetOrCreateConstSharedFragment(Trait->Params);
        const double Far = 2. * Trait->Params.LODDistance[EMassLOD::Off];
        const auto Place = [&](const FVector& Location) {
            const auto Entity = Fixture.Create(MythicTestIdentity::GuardRole());
            MythicTestIdentity::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity)).NameSeed = Fixture.Entities.Num();
            Fixture.Activate(Entity, Location);
            Views->Forget({Entity});
            Manager.AddFragmentToEntity(Entity, FMassNetworkIDFragment::StaticStruct());
            Manager.AddFragmentToEntity(Entity, FReplicationTemplateIDFragment::StaticStruct());
            Manager.AddConstSharedFragmentToEntity(Entity, Settings);
            Views->Publish(Manager, *Fixture.Living, Entity);
            return Entity;
        };
        TArray<FMassEntityHandle> Near;
        for (int32 Index = 0; Index < 6; ++Index) Near.Add(Place(FVector(200. * Index, 0., 0.)));
        const auto Distant = Place(FVector(Far, 0., 0.));
        const auto Stray = Place(FVector(Far, 200., 0.));

        FActorSpawnParameters Spawn;
        Spawn.Owner = Fixture.Controller;
        auto* Bubble = World.SpawnActor<AMythicNpcBubble>(Spawn);
        ++GFrameCounter;
        FMythicMassViewers::Read(World);
        Cameras->GetSynchronizedViewers();
        FMassClientReplicationInfo Client;
        Client.Handles.Add(Cameras->GetViewerHandleFromActor(*Fixture.Controller));
        if (!Test.TestTrue(TEXT("The player has a camera and a table"), Bubble && Client.Handles[0].IsValid())) return false;
        Bubble->SetClientHandle(FMassClientHandle(0, 1));

        auto& Sending = Views->GetSending();
        Sending.Recipients.AddDefaulted();
        const auto Choose = [&] {
            Views->Update(Manager);
            Sending.Recipients[0].Begin(World, *Cameras, *Views, Client, *Bubble);
            Sending.Choose(*Views);
        };
        const auto Send = [&] {
            Choose();
            Sending.Apply(Manager, *Views);
        };
        const auto Move = [&](FMassEntityHandle Entity, const FVector& Location) {
            Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform().SetLocation(Location);
        };
        Send();
        Test.TestTrue(TEXT("The table holds everybody near the camera"), Client.AgentsData.Num() == Near.Num() && !Client.AgentsData.Contains(Distant));
        TSet<double> Turns;
        for (const auto Entity : Near) {
            const auto* Sent = Client.AgentsData.Find(Entity);
            const auto* View = Views->Find(Entity);
            if (!Test.TestTrue(TEXT("The row shows its NPC"), Sent && View
                && Bubble->Handler().GetAgentItem(Sent->Handle).Agent.Snapshot.Read().Instance == View->Frame.Instance)) return false;
            Turns.Add(Sent->LastUpdateTime);
        }
        Test.TestTrue(TEXT("NPCs that arrive together take different turns"), Turns.Num() > 1);

        auto Seen = Near[0];
        const auto Matches = [&] {
            const auto& Sent = Bubble->Handler().GetAgentItem(Client.AgentsData.FindChecked(Seen).Handle).Agent.Snapshot.Read();
            const auto& Frame = Views->Find(Seen)->Frame;
            return Sent.HasSameLook(Frame) && Sent.Vitality == Frame.Vitality && Sent.Events.LatestSequence() == Frame.Events.LatestSequence()
                && Sent.Motion.Flight == Frame.Motion.Flight;
        };
        // None of these moves the NPC or waits for its turn, so only the change itself can tell the sender.
        const TPair<const TCHAR*, TFunction<void()>> Changes[] = {
            {TEXT("A wound"), [&] { Views->SetVitality(Seen, .5f); }},
            {TEXT("A hit"), [&] { Views->Record(Seen, EMythicMassRowEventKind::Flinch, 0, 0.f); }},
            {TEXT("A mount"), [&] { Views->SetSeat(Seen, FVector::ZeroVector); }},
            {TEXT("An emptied body"), [&] { Views->MarkEmpty(Seen); }},
            {TEXT("A crop"), [&] { Views->ShowCrop(Seen, FMythicCropLook()); }},
            {TEXT("A jump"), [&] { Views->BeginFlight(Seen, FMythicNpcFlightPath(), FTransform::Identity); }},
        };
        for (const bool bLate : {true, false}) {
            Seen = Near[bLate];
            for (const auto& [What, Change] : Changes) {
                Send();
                Test.TestTrue(TEXT("Everything is sent before the next change"), Matches());
                if (bLate) Choose();
                Change();
                Test.TestFalse(FString::Printf(TEXT("%s changes the row"), What), Matches());
                if (!bLate) Choose();
                Sending.Apply(Manager, *Views);
                Test.TestTrue(FString::Printf(TEXT("%s is sent in the same update"), What), Matches());
            }
        }

        Choose();
        Near.Add(Place(FVector(300., 300., 0.)));
        // The last row takes the slot of the one that goes.
        Views->Forget({Stray});
        Sending.Apply(Manager, *Views);
        Test.TestTrue(TEXT("Rows can come and go while the choice is made"), Client.AgentsData.Contains(Near.Last())
            && Client.AgentsData.Num() == Near.Num());

        Move(Seen, FVector(Far, 0., 0.));
        Move(Distant, FVector(400., 0., 0.));
        Send();
        Test.TestTrue(TEXT("Rows leave and join as NPCs walk"), !Client.AgentsData.Contains(Seen) && Client.AgentsData.Contains(Distant)
            && Client.AgentsData.Num() == Near.Num());

        const auto Sent = Client.AgentsData.FindChecked(Distant).Handle;
        static_cast<IClientBubbleHandlerInterface&>(Bubble->Handler()).Reset();
        Bubble->RemoveAgent(Sent);
        Test.TestNull(TEXT("A row can go after its player's list has closed"), Bubble->Handler().GetAgent(Sent));
        return !Test.HasAnyErrors();
    });
}
#endif
