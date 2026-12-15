#if WITH_DEV_AUTOMATION_TESTS

#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicMassWildlife.h"
#include "MassEntitySubsystem.h"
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
    const FMythicMassRowEventTuning& Tuning = UMythicPopulationSettings::Get().RowEvents;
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
    auto* Presentation = UWorld::GetSubsystem<UMythicMassHumanoidSubsystem>(World);
    auto* SpeciesPresentation = UWorld::GetSubsystem<UMythicMassWildlifeSubsystem>(World);
    auto* Registry = UWorld::GetSubsystem<UMythicEntityPresentationRegistry>(World);
    if (!TestNotNull(TEXT("Mass"), Mass) || !TestNotNull(TEXT("Presentation"), Presentation)
        || !TestNotNull(TEXT("SpeciesPresentation"), SpeciesPresentation) || !TestNotNull(TEXT("Registry"), Registry)) {
        return false;
    }

    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* VisualTypes[] = {
        FMythicMassHumanoidVisual::StaticStruct(),
        FMythicMassPresentationMotion::StaticStruct()
    };
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(VisualTypes)));
    auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
    auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity);
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    Visual.Instance = Registry->AllocateAuthorityInstance(Id);
    Visual.MotionEpoch = 4;
    Visual.OutfitIncarnation = FGuid::NewGuid();
    Presentation->Visible.Add(Visual.Instance, Entity);
    ON_SCOPE_EXIT { Presentation->Visible.Remove(Visual.Instance); Manager.DestroyEntity(Entity); };

    Presentation->NextRefreshTime = World->GetTimeSeconds() + 10.f;
    FMythicMassHumanoidArray Array;
    Array.Presentation = Presentation;
    auto& Row = Array.Items.AddDefaulted_GetRef();
    Row.Instance = Visual.Instance;
    Row.MotionEpoch = Visual.MotionEpoch;
    Row.Outfit.Incarnation = Visual.OutfitIncarnation;
    Row.RowEvents.Push({1, 5.0f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 4);
    Row.PostReplicatedAdd(Array);
    TestTrue(TEXT("Row event queued on PostReplicatedAdd"), Presentation->PendingRowEvents.Contains(Row.Instance));
    Presentation->Refresh(0.f);
    TestTrue(TEXT("PendingRowEvents drained to motion fragment"),
        Presentation->PendingRowEvents.IsEmpty() && Motion.ReplicatedRowEvents.LatestSequence() == 1u);

    // A stale MotionEpoch sample must not push events onto the newer epoch's draw.
    Row.MotionEpoch = Visual.MotionEpoch + 1;
    Row.RowEvents.Push({2, 5.2f, 0.4f, EMythicMassRowEventKind::Flinch, 0}, 4);
    Row.PostReplicatedChange(Array);
    Presentation->Refresh(0.f);
    TestEqual(TEXT("Mismatched MotionEpoch row event does not contaminate active visual"),
        Motion.ReplicatedRowEvents.LatestSequence(), 1u);

    // Species channel round-trip via QueueReplicatedRowEvents and RefreshLocal.
    const FInstancedStruct SpeciesFragment = FInstancedStruct::Make<FMythicMassAnimalVisual>();
    const auto SpeciesEntity = Manager.CreateEntity(MakeArrayView(&SpeciesFragment, 1));
    auto& AnimalVisual = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(SpeciesEntity);
    AnimalVisual.Instance = Registry->AllocateAuthorityInstance(
        FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid()));
    SpeciesPresentation->Visible.Add(AnimalVisual.Instance, SpeciesEntity);
    ON_SCOPE_EXIT { SpeciesPresentation->Visible.Remove(AnimalVisual.Instance); Manager.DestroyEntity(SpeciesEntity); };

    FMythicMassAnimalArray AnimalArray;
    AnimalArray.Presentation = SpeciesPresentation;
    FMythicMassAnimal AnimalRow;
    AnimalRow.Instance = AnimalVisual.Instance;
    AnimalRow.RowEvents.Push({1, 5.0f, 0.5f, EMythicMassRowEventKind::Swing, 0}, 4);
    AnimalRow.PostReplicatedAdd(AnimalArray);
    SpeciesPresentation->NextLocalRefresh = World->GetTimeSeconds() + 10.f;
    SpeciesPresentation->RefreshLocal(0.f);
    TestEqual(TEXT("Species row event merges onto visual fragment"),
        AnimalVisual.ReplicatedRowEvents.LatestSequence(), 1u);
    return true;
}

class FMythicRowEventProducersTest;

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

    auto* Interest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestNotNull(TEXT("Interest"), Interest) || !TestNotNull(TEXT("Living"), Living)
        || !TestNotNull(TEXT("Mass"), Mass)) {
        return false;
    }

    auto* Registry = Living->GetPersistentNPCRegistry();
    auto& Manager = Mass->GetMutableEntityManager();
    const auto Id = Registry->AllocateEntityIdentity(404, EMythicEntityIdentityProvenance::Runtime);
    const FMythicCellCoord Cell(2, 2);
    const UScriptStruct* Types[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Types)));
    auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    MythicTestIdentity::Edit(Identity).EntityId = Id;
    Identity.Cell = Cell;

    UClass* BodyClass = MythicPedFactory::GetKinds().LoadRoleBody();
    if (!TestNotNull(TEXT("Role kind body"), BodyClass)) {
        return false;
    }
    const FVector Center(12000.0, 12000.0, 500.0);
    auto* Body = Living->AcquireEmbodiedActor(Entity, BodyClass, Center, FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Body"), Body)
        || !TestTrue(TEXT("Activate embodied actor"), Living->ActivateEmbodiedActor(Entity, Body))) {
        return false;
    }
    auto* ActiveEntry = Interest->Active.Find(Entity);
    if (!TestNotNull(TEXT("Active humanoid interest entry registered"), ActiveEntry)) {
        return false;
    }
    ActiveEntry->bSampled = true;
    ActiveEntry->bEligible = true;
    auto& Sample = ActiveEntry->Sample;
    if (!TestTrue(TEXT("Active entry holds valid presentation instance"), Sample.Instance.IsValid())) {
        return false;
    }
    Sample.Outfit.Incarnation = FGuid::NewGuid();
    Sample.Outfit.Revision = 1;
    Sample.Outfit.Frame = TEXT("TestFrame");
    Sample.Outfit.Parts.AddDefaulted();
    Sample.MotionEpoch = 9;
    Sample.Location = Center;

    auto SpawnViewer = [&](const FVector& Pos) {
        auto* PC = World->SpawnActor<APlayerController>();
        auto* View = NewObject<UMythicMassHumanoidView>(PC);
        PC->AddInstanceComponent(View);
        View->RegisterComponent();
        PC->Possess(World->SpawnActor<ACharacter>(Pos, FRotator::ZeroRotator));
        return View;
    };
    auto* NearView = SpawnViewer(Center + FVector(500.0, 0.0, 0.0));
    auto* FarView = SpawnViewer(Center + FVector(6000.0, 0.0, 0.0));
    const TArray<const FMythicMassHumanoidSample*> Both{&Sample};
    NearView->SetVisible(Both, {Sample.Instance});
    TSet<FMythicEntityPresentationInstance> EmptyNeedsBody;
    FarView->SetVisible(Both, EmptyNeedsBody);
    const auto FarAck = FMythicMassHumanoidAck::FromSample(FarView->GetVisible()[0]);
    FarView->ServerSubmitRendered_Implementation({FarAck});
    TestTrue(TEXT("Distant viewer holds confirmed lease before row events"), FarView->IsConfirmed(Sample.Instance));

    TestTrue(TEXT("ActivityStart row event records via embodied actor"),
        MythicMassRowEvents::RecordForActor(*Body, EMythicMassRowEventKind::ActivityStart, 2));
    TestTrue(TEXT("Swing row event records cleanly"),
        MythicMassRowEvents::RecordForEntity(*World, Entity, EMythicMassRowEventKind::Swing, 1, 0.5f));
    TestTrue(TEXT("Flinch row event records cleanly"),
        MythicMassRowEvents::RecordForEntity(*World, Entity, EMythicMassRowEventKind::Flinch));
    TestEqual(TEXT("Distant viewer receives all three transient row events immediately"),
        FarView->GetVisible()[0].RowEvents.Events.Num(), 3);
    TestTrue(TEXT("Transient row events preserve the distant outfit lease"), FarView->IsConfirmed(Sample.Instance));

    TestTrue(TEXT("Authority death transition succeeds"),
        Registry->RegisterDeath(Id, {}, {}, Cell, UMythicClockSubsystem::Now(*World))
        && MythicMass::MarkDead(*World, Entity, Id));
    TestTrue(TEXT("Near bNeedsBody viewer withdraws immediately on death"), NearView->GetVisible().IsEmpty());
    TestTrue(TEXT("Distant viewer lingers on death with Death row event"),
        FarView->GetVisible().Num() == 1
        && FarView->GetVisible()[0].RowEvents.HasKind(EMythicMassRowEventKind::Death));
    TestFalse(TEXT("Death revokes the distant lease"), FarView->IsConfirmed(Sample.Instance));

    World->TimeSeconds += UMythicPopulationSettings::Get().RowEvents.DeathLingerSeconds + 0.1f;
    Interest->Refresh();
    TestTrue(TEXT("Expired Dying row clears cleanly once DeathLingerSeconds elapses"), FarView->GetVisible().IsEmpty());
    if (Manager.IsEntityValid(Entity)) {
        Manager.DestroyEntity(Entity);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRowEventAuthoredSettingsTest,
    "Mythic.Mass.RowEvents.AuthoredSettings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRowEventAuthoredSettingsTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    TestTrue(TEXT("Modular RowEvents settings are valid"), Settings.RowEvents.IsValid());
    TestTrue(TEXT("SpeciesRowEvents settings are valid"), Settings.SpeciesRowEvents.IsValid());
    TestTrue(TEXT("Population admission validation including row events passes"), Settings.HasValidAdmission());
    TestTrue(TEXT("Priority ordering holds: Activity < Swing < Flinch < Stagger < Death"),
        Settings.RowEvents.Activity.Priority < Settings.RowEvents.Swing.Priority
        && Settings.RowEvents.Swing.Priority < Settings.RowEvents.Flinch.Priority
        && Settings.RowEvents.Flinch.Priority < Settings.RowEvents.Stagger.Priority
        && Settings.RowEvents.Stagger.Priority < Settings.RowEvents.Death.Priority);
    return true;
}

#endif
