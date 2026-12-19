#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Replication/MythicNpcReplication.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicMassSignals.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventChannelTest,
    "Mythic.Mass.RowEvents.ChannelBoundsAndDedup",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventChannelTest::RunTest(const FString&) {
    FMythicMassRowEventChannel Channel;
    TestFalse(TEXT("Invalid sequence 0 rejected"), Channel.Push({0, 10.f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 3));
    TestFalse(TEXT("Negative server time rejected"), Channel.Push({1, -1.f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 3));

    TestTrue(TEXT("Push seq 1"), Channel.Push({1, 10.f, 0.5f, EMythicMassRowEventKind::ActivityStart, 1}, 3));
    TestFalse(TEXT("Duplicate seq 1 rejected"), Channel.Push({1, 10.5f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 3));
    TestTrue(TEXT("Push seq 2"), Channel.Push({2, 10.2f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 3));
    TestTrue(TEXT("Push seq 3"), Channel.Push({3, 10.4f, 0.5f, EMythicMassRowEventKind::Flinch, 0}, 3));
    TestTrue(TEXT("Push seq 4 evicts oldest non-death"), Channel.Push({4, 10.6f, 0.8f, EMythicMassRowEventKind::Death, 0}, 3));
    TestEqual(TEXT("Bounded size held at 3"), Channel.Events.Num(), 3);
    TestEqual(TEXT("Oldest surviving sequence is 2"), Channel.Events[0].Sequence, 2u);

    TestTrue(TEXT("Push seq 5 evicts oldest non-death and preserves Death"), Channel.Push({5, 10.8f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 3));
    TestTrue(TEXT("Push seq 6 evicts oldest non-death and preserves Death"), Channel.Push({6, 11.0f, 0.5f, EMythicMassRowEventKind::Flinch, 0}, 3));
    TestTrue(TEXT("Death survived eviction over transient events"), Channel.HasKind(EMythicMassRowEventKind::Death));

    TestTrue(TEXT("Prune removes old transient events while keeping Death within DeathLinger"),
        Channel.PruneExpired(12.2f, 1.0f, 2.0f));
    TestEqual(TEXT("Only Death remains before DeathLinger expires"), Channel.Events.Num(), 1);
    TestEqual(TEXT("Remaining event is Death"), Channel.Events[0].Kind, EMythicMassRowEventKind::Death);

    TestTrue(TEXT("Death prunes once DeathLingerSeconds elapses"), Channel.PruneExpired(12.7f, 1.0f, 2.0f));
    TestTrue(TEXT("Channel empty after death expires"), Channel.Events.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventPlaybackTest,
    "Mythic.Mass.RowEvents.PlaybackLayersAndPriority",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventPlaybackTest::RunTest(const FString&) {
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::Modular);
    FMythicMassRowEventPlaybackState Playback;
    FMythicMassRowEventChannel Channel;

    // Future event outside ClockSkewToleranceSeconds must wait until client clock catches up.
    Channel.Push({1, 20.0f, 0.f, EMythicMassRowEventKind::ActivityStart, 2}, Tuning.MaxEventsPerRow);
    Playback.Ingest(Channel, 19.0, Tuning);
    TestEqual(TEXT("Future event leaves ConsumedSequence unadvanced"), Playback.ConsumedSequence, 0u);
    TestTrue(TEXT("Future event does not play early"), Playback.Active.IsEmpty());

    Playback.Ingest(Channel, 19.9, Tuning);
    TestEqual(TEXT("Event within skew tolerance is consumed"), Playback.ConsumedSequence, 1u);
    TestEqual(TEXT("Activity playback active"), Playback.Active.Num(), 1);

    const auto& Parts = UMythicPopulationSettings::Get().PartProviders;
    if (!TestFalse(TEXT("The modular catalog has fitted parts"), Parts.IsEmpty())) return false;
    const auto* Provider = Parts.CreateConstIterator().Value().LoadSynchronous();
    if (!TestNotNull(TEXT("Shipped modular animation provider"), Provider)) return false;
    const auto& Clips = Provider->GetSequences();
    const auto Evaluate = [&] { return Playback.Evaluate(Provider->GetNumLayers(), Clips, Tuning); };
    TestTrue(TEXT("An activity uses the upper body"), Evaluate().ClaimsLayer(Tuning.Activity.LayerIndex));

    Channel.Push({2, 20.0f, .4f, EMythicMassRowEventKind::Swing, 1}, Tuning.MaxEventsPerRow);
    Playback.Ingest(Channel, 20.1, Tuning);
    const auto Swing = Evaluate();
    TestTrue(TEXT("A full-body swing suppresses gait and activity"), Swing.bSuppressLocomotion && Swing.ManualLayers.IsEmpty());
    if (!TestEqual(TEXT("Second montage section selects the second strike"), Swing.BaseSequenceIndex, Tuning.Swing.SequenceIndex + 1)
        || !TestTrue(TEXT("The selected strike exists"), Clips.IsValidIndex(Swing.BaseSequenceIndex) && Clips[Swing.BaseSequenceIndex].Sequence)) return false;
    const float Length = Clips[Swing.BaseSequenceIndex].Sequence->GetPlayLength();
    TestTrue(TEXT("Late arrival seeks to the actual attack phase"), FMath::IsNearlyEqual(Swing.BasePosition, Length * .25f));
    TestTrue(TEXT("Playback reaches the end at the authoritative time"), FMath::IsNearlyEqual(Swing.BasePlayRate * .4f, Length));
    TestFalse(TEXT("Missing clips never play an unrelated pose"), Playback.Evaluate(3, {}, Tuning).bOverrideBaseLayer);

    Channel.Push({3, 20.1f, 0.f, EMythicMassRowEventKind::Flinch, 0}, Tuning.MaxEventsPerRow);
    Playback.Ingest(Channel, 20.15, Tuning);
    const auto Flinch = Evaluate();
    TestTrue(TEXT("An upper-body hit can overlay an uninterrupted strike"),
        Flinch.BaseEventSequence == 2 && Flinch.ManualLayers.Num() == 1
        && Flinch.ManualLayers[0].SequenceIndex == Tuning.Flinch.SequenceIndex);

    Channel.Push({4, 20.15f, 0.f, EMythicMassRowEventKind::Stagger, 1}, Tuning.MaxEventsPerRow);
    Playback.Ingest(Channel, 20.2, Tuning);
    const auto Stagger = Evaluate();
    TestTrue(TEXT("A stagger wins across layers"), Stagger.bSuppressLocomotion && Stagger.ManualLayers.IsEmpty()
        && Stagger.BaseSequenceIndex == Tuning.Stagger.SequenceIndex && Stagger.BaseEventSequence == 4);

    // Death supersedes transient clips and holds its end pose past clip duration.
    Channel.Push({5, 20.25f, 0.f, EMythicMassRowEventKind::Death, 0}, Tuning.MaxEventsPerRow);
    Playback.Ingest(Channel, 20.3, Tuning);
    TestEqual(TEXT("Death clears active transient clips"), Playback.Active.Num(), 1);
    Playback.Advance(2.0f, Tuning);
    TestEqual(TEXT("Death holds end pose instead of expiring"), Playback.Active.Num(), 1);
    const auto Death = Evaluate();
    TestTrue(TEXT("Death holds the actual last frame"), Death.bOverrideBaseLayer && Death.bSuppressLocomotion
        && Death.BaseSequenceIndex == Tuning.Death.SequenceIndex && Clips.IsValidIndex(Death.BaseSequenceIndex)
        && FMath::IsNearlyEqual(Death.BasePosition, Clips[Death.BaseSequenceIndex].Sequence->GetPlayLength()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventDeliveryTest,
    "Mythic.Mass.RowEvents.ReplicatedDeliveryAndEpochGuard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventDeliveryTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    auto* Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Views || !Registry || !Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Types[] = {FMythicNpcAgentFragment::StaticStruct()};
    const auto Layout = Manager.CreateArchetype(MakeArrayView(Types));
    const auto First = Manager.CreateEntity(Layout);
    const auto Second = Manager.CreateEntity(Layout);
    const FMassEntityHandle Both[] = {First, Second};
    ON_SCOPE_EXIT {
        Views->Forget(Both);
        Manager.DestroyEntity(First);
        Manager.DestroyEntity(Second);
    };
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    FMythicNpcFrame Row;
    Row.Instance = Registry->AllocateAuthorityInstance(Id);
    Row.Outfit.Incarnation = FGuid::NewGuid();
    Row.MotionSequence = 7;
    Row.Events.Push({1, 5.f, .5f, EMythicMassRowEventKind::Swing, 0}, 4);
    Views->Receive(First, Row);
    const auto& Tuning = UMythicPopulationSettings::Get().LayersFor(Row.Rig);
    FMythicMassRowEventPlaybackState Playback;
    if (!TestNotNull(TEXT("The bubble indexes its first frame"), Views->Find(First))) return false;
    Playback.Ingest(Views->Find(First)->Frame.Events, 5., Tuning);
    TestEqual(TEXT("The first frame starts a swing"), Playback.ConsumedSequence, 1u);

    // A reliable event can trail a newer unreliable pose.
    Row.MotionSequence = 6;
    Row.Motion.Speed = 444;
    Row.Events.Push({2, 5.2f, .4f, EMythicMassRowEventKind::Flinch, 0}, 4);
    Views->Receive(First, Row);
    const auto& Received = Views->Find(First)->Frame;
    TestTrue(TEXT("A delayed pose cannot rewind the movement"), Received.MotionSequence == 7 && !Received.Motion.Speed);
    Playback.Ingest(Received.Events, 5.2, Tuning);
    TestEqual(TEXT("The new reaction still reaches playback"), Playback.ConsumedSequence, 2u);

    const int32 Played = Playback.Active.Num();
    Views->Receive(Second, Row);
    TestTrue(TEXT("A new bubble replaces the same instance exactly once"),
        !Views->Find(First) && Views->Resolve(Row.Instance) == Second && Views->GetInstances().Num() == 1);
    if (!Views->Find(Second)) return false;
    Playback.Ingest(Views->Find(Second)->Frame.Events, 5.2, Tuning);
    TestEqual(TEXT("Bubble changes cannot replay previous events"), Playback.Active.Num(), Played);
    auto Copy = *Views->Find(Second);
    TestFalse(TEXT("A previous generation cannot move the current visual"),
        Copy.ApplyMotion(Row.Instance.EmbodimentGeneration - 1, 8, Row.Motion, 5.3));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPublicMotionTest,
    "Mythic.Mass.RowEvents.PublicMotion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPublicMotionTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    auto* World = Game->GetWorld();
    auto* Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    auto* Views = UWorld::GetSubsystem<UMythicNpcReplicationSubsystem>(World);
    auto* Registry = UWorld::GetSubsystem<UMythicEntityPresentationRegistry>(World);
    if (!Views || !Registry || !Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Types[] = {FMythicNpcAgentFragment::StaticStruct(), FMythicIdentityFragment::StaticStruct(),
        FTransformFragment::StaticStruct(), FMassVelocityFragment::StaticStruct()};
    const auto Layout = Manager.CreateArchetype(MakeArrayView(Types));
    const auto Spawn = [&](EMythicMassPresentation Mode) {
        const auto Entity = Manager.CreateEntity(Layout);
        const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
        MythicTestIdentity::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity)).EntityId = Id;
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value = FVector(30, 40, 0);
        auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
        Pose.SetLocation(FVector(500, 200, 20));
        FMythicNpcFrame Frame;
        Frame.Presentation = Mode;
        Frame.Motion.Location = FVector(50, 0, 0);
        Frame.Instance = Registry->AllocateAuthorityInstance(Id);
        Views->Receive(Entity, Frame);
        return Entity;
    };
    const auto Removed = Spawn(EMythicMassPresentation::Animated);
    const auto Second = Spawn(EMythicMassPresentation::Target);
    const auto Site = Spawn(EMythicMassPresentation::Site);
    const auto Mover = Spawn(EMythicMassPresentation::Animated);
    const FMassEntityHandle Entities[]{Removed, Second, Site, Mover};
    ON_SCOPE_EXIT {
        Views->Forget(Entities);
        for (const auto Entity : Entities) if (Manager.IsEntityValid(Entity)) Manager.DestroyEntity(Entity);
    };
    Views->Update(Manager);
    const auto Motion = [&](FMassEntityHandle Entity, FVector Expected, uint16 Speed) {
        const auto* View = Views->Find(Entity);
        return View && View->Frame.Motion.Location.Equals(Expected) && View->Frame.Motion.Speed == Speed;
    };
    if (!TestTrue(TEXT("The batch updates public poses without moving the site"),
            Motion(Removed, {500, 200, 20}, 50) && Motion(Second, {500, 200, 20}, 50)
            && Motion(Site, {50, 0, 0}, 0) && Motion(Mover, {500, 200, 20}, 50))) return false;
    Manager.DestroyEntity(Removed);
    Views->Update(Manager);
    Manager.DestroyEntity(Second);
    Views->Update(Manager);
    Manager.GetFragmentDataChecked<FTransformFragment>(Mover).GetMutableTransform().SetLocation(FVector(800, 100, 10));
    Views->Update(Manager);
    TArray<FMassEntityHandle> Nearby;
    Views->GatherNearby({800, 100, 10}, 10, Nearby);
    return TestTrue(TEXT("Two slot swaps keep the site anchored and the moving entity searchable"),
        !Views->Find(Removed) && !Views->Find(Second) && Motion(Site, {50, 0, 0}, 0)
        && Motion(Mover, {800, 100, 10}, 50) && (World->IsNetMode(NM_DedicatedServer) || Nearby.Contains(Mover)));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventProducersTest,
    "Mythic.Mass.RowEvents.ProducersAndDistantDeathLinger",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventProducersTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestNotNull(TEXT("NPC replication"), Views) || !TestNotNull(TEXT("Living"), Living)
        || !TestNotNull(TEXT("Mass"), Mass)) {
        return false;
    }

    auto* Registry = Living->GetPersistentNPCRegistry();
    auto& Manager = Mass->GetMutableEntityManager();
    const auto Id = Registry->AllocateEntityIdentity(404, EMythicEntityIdentityProvenance::Runtime);
    const FMythicCellCoord Cell(2, 2);
    const UScriptStruct* Types[] = {FMythicIdentityFragment::StaticStruct(), FMythicNpcAgentFragment::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Types)));
    ON_SCOPE_EXIT {
        if (Manager.IsEntityValid(Entity)) Manager.DestroyEntity(Entity);
    };
    auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    MythicTestIdentity::Edit(Identity).EntityId = Id;
    Identity.Cell = Cell;
    FMythicNpcFrame Frame;
    Frame.Instance = World->GetSubsystem<UMythicEntityPresentationRegistry>()->AllocateAuthorityInstance(Id);
    Frame.Motion.bHasSlot = true;
    Frame.Motion.Speed = 200;
    Views->Receive(Entity, Frame);
    for (const auto Kind : {EMythicMassRowEventKind::ActivityStart, EMythicMassRowEventKind::Swing, EMythicMassRowEventKind::Flinch}) {
        TestTrue(TEXT("Transient event is routed to the published agent"), MythicMassRowEvents::RecordForEntity(*World, Entity, Kind));
    }
    if (!TestNotNull(TEXT("Published agent"), Views->Find(Entity))) return false;
    TestEqual(TEXT("All three events replicated on the same frame"), Views->Find(Entity)->Frame.Events.Events.Num(), 3);
    if (!TestTrue(TEXT("Authority death transition succeeds"),
        Registry->RegisterDeath(Id, {}, {}, Cell, UMythicClockSubsystem::Now(*World))
        && MythicMass::MarkDead(*World, Entity, Id))) return false;
    TestTrue(TEXT("The final pose lingers without a combat target"), Views->Lingers(Entity) && !Views->Resolve(Frame.Instance).IsSet());
    TestFalse(TEXT("Death is final for this agent"), Views->Record(Entity, EMythicMassRowEventKind::Swing, 0, 0.f));
    Views->Update(Manager);
    const auto* Dying = Views->Find(Entity);
    TestTrue(TEXT("Death holds position and clears its slot"),
        Dying && !Dying->Frame.Motion.Speed && !Dying->Frame.Motion.bHasSlot && Dying->Frame.Events.HasKind(EMythicMassRowEventKind::Death));
    World->TimeSeconds += UMythicPopulationSettings::Get().LayersFor(Frame.Rig).DeathLingerSeconds + .1f;
    Views->Update(Manager);
    TestNull(TEXT("The expired frame leaves the view"), Views->Find(Entity));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventAuthoredSettingsTest,
    "Mythic.Mass.RowEvents.AuthoredSettings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventAuthoredSettingsTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    TestTrue(TEXT("Population admission validates every rig"), Settings.HasValidAdmission());
    for (const auto& [Rig, Events] : Settings.AnimationLayers) {
        TestTrue(TEXT("Each animation profile is valid"), Events.IsValid());
        TestTrue(TEXT("Stronger reactions displace lower priority actions"),
            Events.Activity.Priority < Events.Swing.Priority && Events.Swing.Priority < Events.Flinch.Priority
            && Events.Flinch.Priority < Events.Stagger.Priority && Events.Stagger.Priority < Events.Death.Priority);
    }
    return true;
}

#endif
