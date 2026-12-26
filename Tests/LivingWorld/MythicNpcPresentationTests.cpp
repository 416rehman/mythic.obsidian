#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcPresentation.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcGroundPlaybackTest, "Mythic.LivingWorld.Integration.NpcGroundPlayback",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcGroundPlaybackTest::RunTest(const FString&) {
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    for (const auto& Definition : Kinds.Definitions) {
        if (Definition->Rig() != EMythicNpcRig::SingleMesh) continue;
        const auto& Row = Definition->Presentation;
        const auto* Provider = Row.Provider.LoadSynchronous();
        if (!TestNotNull(TEXT("Each kind has a Mass animation provider"), Provider)) return false;
        FMythicNpcGait Clips;
        if (!TestTrue(TEXT("Two positive movement rates are usable in Mass"), MythicNpcPlayback::ConfigureGait(*Provider, Clips))) return false;
        TestNearlyEqual(TEXT("The walking stride uses the authored speed"), Clips.WalkInput, Row.WalkSpeed);
        TestNearlyEqual(TEXT("The running stride uses the authored speed"), Clips.RunInput, Row.RunSpeed);
        TestEqual(TEXT("Only outfits have a layer that fits clips to the body"), Clips.BodyLayer, INDEX_NONE);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcVisualAdmissionTest, "Mythic.LivingWorld.Integration.NpcVisualAdmission",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcVisualAdmissionTest::RunTest(const FString&) {
    const double ProviderRetrySeconds = UMythicPopulationSettings::Get().Presentation.ProviderRetrySeconds;
    UMythicNpcPresentationSubsystem::FAssetLoad Load;
    const FSoftObjectPath Mesh(UObject::StaticClass());
    int32 Remaining = 1;
    Load.Request(0., Remaining, {&Mesh, 1});
    TestEqual(TEXT("A new load uses one slot"), Remaining, 0);
    if (Load.Handle) Load.Handle->CancelHandle();
    Remaining = 1;
    Load.Request(ProviderRetrySeconds * .5, Remaining, {&Mesh, 1});
    TestEqual(TEXT("A cancelled load waits for the retry delay"), Remaining, 1);
    Remaining = 0;
    Load.Request(ProviderRetrySeconds, Remaining, {&Mesh, 1});
    TestEqual(TEXT("An overdue retry respects the load budget"), Load.RetryAfter, ProviderRetrySeconds);
    Remaining = 1;
    Load.Request(ProviderRetrySeconds, Remaining, {&Mesh, 1});
    TestEqual(TEXT("A cancelled load can be retried"), Remaining, 0);

    Load.Handle = UAssetManager::GetStreamableManager().RequestSyncLoad(Mesh);
    if (TestTrue(TEXT("A completed streamable handle is available"), Load.Handle && Load.Handle->HasLoadCompleted())) {
        Remaining = 1;
        Load.Request(ProviderRetrySeconds, Remaining, {&Mesh, 1});
        TestEqual(TEXT("An unchanged asset list waits after an unsuccessful load"), Remaining, 1);
        const FSoftObjectPath Expanded[] = {Mesh, FSoftObjectPath(UMaterialInterface::StaticClass())};
        Load.Request(ProviderRetrySeconds, Remaining, Expanded);
        TestEqual(TEXT("A material discovered on the mesh can load immediately"), Remaining, 0);
    }

    FTransform Native = FTransform::Identity;
    FTransform Previous = Native;
    MythicNpcPlayback::SetDrawVisibility(false, false, Native, Previous);
    TestTrue(TEXT("A warming instance has no draw or velocity"), Native.GetScale3D().IsZero() && Previous.GetScale3D().IsZero());
    Native = FTransform::Identity;
    MythicNpcPlayback::SetDrawVisibility(true, false, Native, Previous);
    TestTrue(TEXT("The first ready draw starts at the current transform"), Native.Equals(Previous) && !Native.GetScale3D().IsZero());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcTrackDemandTest, "Mythic.Mass.Presentation.LocalTrackDemand",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcTrackDemandTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    FMythicMassViewer Eyes[2];
    auto& Local = Eyes[0];
    Local.bLocal = Local.bPerspective = true;
    Local.Horizontal = Local.Vertical = FVector2D(1., 1.).GetSafeNormal();
    FMythicNpcVisual Visual;
    FMythicNpcFrame Frame;
    const auto WantsTracks = [&] { return Visual.NeedsTracks(Eyes, Frame, Settings); };
    Frame.Motion.Location = FVector::ForwardVector * Settings.MaxDistance;
    TestTrue(TEXT("A local camera sees the distant body"), WantsTracks());
    Local.Orientation = FQuat(FVector::UpVector, UE_DOUBLE_PI);
    TestFalse(TEXT("Another connection cannot keep tracks on a listen host"), WantsTracks());
    const float Lead = Settings.PreparationLookaheadSeconds + Settings.Presentation.RefreshIntervalSeconds;
    const auto Published = Frame;
    TestFalse(TEXT("A stop reaches a viewer looking away"), Frame.CanDeferStride(Published, Local, Lead));
    Frame.Motion.Speed = 1;
    TestTrue(TEXT("The same camera can skip a distant stride"), Frame.CanDeferStride(Published, Local, Lead));
    Frame.Motion.Location *= -1;
    TestFalse(TEXT("The current position entered view"), Frame.CanDeferStride(Published, Local, Lead));
    TestFalse(TEXT("A viewer without a projection keeps motion updates"), Frame.CanDeferStride(Published, Eyes[1], Lead));
    Local.Orientation = FQuat::Identity;
    TestFalse(TEXT("A turn can expose the last published position"), Frame.CanDeferStride(Published, Local, Lead));
    Local.Orientation = FQuat(FVector::UpVector, UE_DOUBLE_PI);
    Frame = Published;
    Eyes[1].bLocal = true;
    TestTrue(TEXT("A second local camera can see the body"), WantsTracks());
    Eyes[1].bLocal = false;
    Frame.ContactRadius = 40;
    Frame.ContactHalfHeight = 90;
    Frame.AnchorHeight = Frame.ContactHalfHeight;
    Frame.Motion.Location = FVector::ForwardVector * Frame.ContactHalfHeight;
    TestTrue(TEXT("The body behind a close camera stays ready"), WantsTracks());
    Frame.Run = 300;
    Frame.Motion.Location = FVector::ForwardVector * (Frame.ContactRadius + Frame.ContactHalfHeight +
        Frame.Run * (Settings.PreparationLookaheadSeconds + Settings.Presentation.RefreshIntervalSeconds * .5f));
    TestFalse(TEXT("A distant unsubmitted outfit waits"), WantsTracks());
    Visual.bSubmitted = true;
    TestTrue(TEXT("An existing outfit survives a turn at the edge"), WantsTracks());
    Visual.bSubmitted = false;
    Frame.Motion.Speed = Frame.Run * 2;
    if (Settings.PreparationLookaheadSeconds > Settings.Presentation.RefreshIntervalSeconds) {
        TestTrue(TEXT("An individual moving faster starts warming sooner"), WantsTracks());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcLayeredGaitTest, "Mythic.Mass.Presentation.LayeredGait",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcLayeredGaitTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    auto CheckRig = [&](const UAnimSequenceTransformProviderData* Provider, EMythicNpcRig Rig) {
        FMythicNpcGait Gait;
        if (!TestTrue(TEXT("The provider describes its own gait"), Provider && MythicNpcPlayback::ConfigureGait(*Provider, Gait))) return;
        const auto& Tuning = Settings.LayersFor(Rig);
        FMythicNpcFrame Frame;
        Frame.Rig = Rig;
        Frame.Walk = FMath::RoundToInt(Gait.WalkInput);
        Frame.Run = FMath::RoundToInt(Gait.RunInput);
        FMythicMassPresentationMotion Motion;
        FMythicMassRowEventEval Events;
        const auto Advance = [&] {
            return MythicNpcPlayback::FAnimation(Events, Frame, Gait, {}, Motion, Settings.Presentation, 1.f);
        };
        TestTrue(TEXT("An idle body contributes no gait layer"), Advance().Locomotion.BlendSpaceLayers.IsEmpty());
        Frame.Motion.Speed = Frame.Walk;
        auto Walking = Advance();
        if (!TestEqual(TEXT("The authored walk requires one blend space"), Walking.Locomotion.BlendSpaceLayers.Num(), 1)) return;
        const auto& Walk = Walking.Locomotion.BlendSpaceLayers[0];
        TestTrue(TEXT("The walk sample uses the configured layer and stride"),
            Walk.LayerIndex == Gait.Layer && FMath::IsNearlyEqual(Walk.Data.BlendPosition.X, Gait.WalkInput)
            && FMath::IsNearlyEqual(Walk.Data.PlayRate, 1.f));
        Frame.Motion.Speed = Frame.Run;
        auto Running = Advance();
        if (!TestEqual(TEXT("Running uses the same blend space"), Running.Locomotion.BlendSpaceLayers.Num(), 1)) return;
        TestNearlyEqual(TEXT("The run input reaches the final sample"),
            Running.Locomotion.BlendSpaceLayers[0].Data.BlendPosition.X, Gait.RunInput);

        Frame.Events.Push({1, 4.f, .5f, EMythicMassRowEventKind::ActivityStart, 0}, Tuning.MaxEventsPerRow);
        auto Ingest = [&] {
            Motion.RowEventPlayback.Ingest(Frame.Events, 4.1, Tuning);
            Events = Motion.RowEventPlayback.Evaluate(Provider->GetNumLayers(), Provider->GetSequences(), Tuning);
        };
        Ingest();
        auto Active = Advance();
        TestTrue(TEXT("A manual action can coexist with locomotion"),
            Tuning.Activity.LayerIndex != Gait.Layer && !Active.Gestures.ManualLayers.IsEmpty()
            && !Active.Locomotion.BlendSpaceLayers.IsEmpty());
        Frame.Events.Push({2, 4.f, .5f, EMythicMassRowEventKind::Stagger, 0}, Tuning.MaxEventsPerRow);
        Ingest();
        auto Hit = Advance();
        TestTrue(TEXT("Hit reactions take over the whole pose"),
            Events.BaseEventSequence == 2 && Hit.Locomotion.BlendSpaceLayers.IsEmpty() && Hit.Gestures.ManualLayers.IsEmpty());
        Frame.Events.Push({3, 4.1f, .5f, EMythicMassRowEventKind::Stagger, 0}, Tuning.MaxEventsPerRow);
        Ingest();
        TestTrue(TEXT("A repeated hit restarts the same clip"),
            Events.BaseEventSequence == 3 && Events.BaseSequenceIndex == Hit.Animation.AnimData.SequenceIndex);
        Motion.RowEventPlayback.Advance(1.f, Tuning);
        Ingest();
        TestTrue(TEXT("Expired events release the pose"),
            !Events.bOverrideBaseLayer && !Advance().Locomotion.BlendSpaceLayers.IsEmpty());
    };
    if (!TestFalse(TEXT("Outfit providers are authored"), Settings.PartProviders.IsEmpty())) return false;
    CheckRig(Settings.PartProviders.CreateConstIterator().Value().LoadSynchronous(), EMythicNpcRig::Modular);
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    for (const auto& Definition : Kinds.Definitions) {
        if (Definition->Rig() != EMythicNpcRig::SingleMesh) continue;
        CheckRig(Definition->Presentation.Provider.LoadSynchronous(), Definition->Rig());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcArmClearanceTest, "Mythic.Mass.Presentation.ArmClearance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcArmClearanceTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog) || !TestFalse(TEXT("Outfit providers are authored"), Settings.PartProviders.IsEmpty())) return false;
    auto Tuning = Settings.Presentation;
    TSet<FName> Frames;
    for (const auto& Part : Catalog->Parts) Frames.Add(Part.Frame);
    for (const FName Frame : Frames) {
        const FString Name = Frame.ToString() + TEXT(" ");
        const auto* Curves = Tuning.ArmClearance.Find(Frame);
        if (!TestNotNull(Name + TEXT("arm clearance is authored"), Curves)) continue;
        const auto& Bodies = Settings.BodyShapes;
        const float Heaviest = Bodies.ArmWeight({.BodyMassIndex = Bodies.WeightRange.Y, .Muscle = Bodies.MuscleRange.Y});
        for (const auto* Curve : {&Curves->Standing, &Curves->Moving}) {
            float First, Last;
            Curve->GetRichCurveConst()->GetTimeRange(First, Last);
            TestTrue(Name + TEXT("covers the heaviest and strongest people"), Heaviest <= Last);
        }
        const auto Heavy = Tuning.ArmClearanceFor(Frame, Heaviest), Typical = Tuning.ArmClearanceFor(Frame, Bodies.TypicalWeight);
        TestTrue(Name + TEXT("heaviest body holds its arms further out"), Heavy.Standing > Typical.Standing && Heavy.Moving > Typical.Moving);
    }
    const auto Unknown = Tuning.ArmClearanceFor(NAME_None, Settings.BodyShapes.TypicalWeight);
    TestTrue(TEXT("A frame without curves keeps its arms as animated"), Unknown.Standing == 0.f && Unknown.Moving == 0.f);

    const auto* Provider = Settings.PartProviders.CreateConstIterator().Value().LoadSynchronous();
    FMythicNpcGait Gait;
    if (!TestTrue(TEXT("Outfit parts have a layer that fits clips to the body"), Provider && MythicNpcPlayback::ConfigureGait(*Provider, Gait)
        && Gait.BodyLayer != INDEX_NONE && Gait.BodyLength > 0.f)) return false;
    const auto& Layers = Settings.LayersFor(EMythicNpcRig::Modular);
    const auto Clearance = Tuning.ArmClearanceFor(TEXT("Female"), Settings.BodyShapes.TypicalWeight);
    FMythicNpcFrame Frame;
    Frame.Walk = 100;
    Frame.Run = 200;
    FMythicMassPresentationMotion Motion;
    const auto Play = [&](EMythicMassRowEventKind Kind) {
        const uint32 Sequence = Frame.Events.LatestSequence() + 1;
        Frame.Events.Push({Sequence, float(Sequence), 0.f, Kind, 0}, Layers.MaxEventsPerRow);
        Motion.RowEventPlayback.Ingest(Frame.Events, Sequence, Layers);
    };
    const auto Settle = [&] {
        const auto Events = Motion.RowEventPlayback.Evaluate(Provider->GetNumLayers(), Provider->GetSequences(), Layers);
        const float Start = Motion.ArmWeight.Get(Clearance.Standing);
        const float First = MythicNpcPlayback::FAnimation(Events, Frame, Gait, Clearance, Motion, Tuning, .01f).ArmWeight;
        const float Last = MythicNpcPlayback::FAnimation(Events, Frame, Gait, Clearance, Motion, Tuning, 1.f).ArmWeight;
        TestTrue(TEXT("The arms ease into their new clearance"), Start == *Motion.ArmWeight || (First > FMath::Min(Start, Last) && First < FMath::Max(Start, Last)));
        return Last;
    };
    constexpr float HalfFloat = .0005f;
    TestTrue(TEXT("The shipped woman's walk needs more clearance than her idle"), Clearance.Standing > 0.f && Clearance.Moving > Clearance.Standing);
    TestNearlyEqual(TEXT("A calm body keeps its whole clearance"), Settle(), Clearance.Standing, HalfFloat);
    for (const float Legs : {-1.f, -.4f, 0.f, .4f, 1.f}) {
        Frame.Outfit.Body.Legs = Legs;
        const auto Events = Motion.RowEventPlayback.Evaluate(Provider->GetNumLayers(), Provider->GetSequences(), Layers);
        const MythicNpcPlayback::FAnimation Pose(Events, Frame, Gait, Clearance, Motion, Tuning, 1.f);
        const float ArmShare = Pose.BodyPose.Position / Gait.BodyLength;
        TestNearlyEqual(TEXT("One pose holds the arms as far out as their clearance"), Pose.BodyWeight * ArmShare, Clearance.Standing, HalfFloat);
        TestNearlyEqual(TEXT("One pose also sets the length of the legs"), Pose.BodyWeight * (1.f - ArmShare),
            FMath::Min(FMath::Abs(Legs), 1.f - Clearance.Standing), HalfFloat);
        TestEqual(TEXT("Long and short legs use their own clip"), Pose.BodyPose.SequenceIndex, Legs < 0.f ? Gait.ShortLegsSequence : Gait.LongLegsSequence);
        TestEqual(TEXT("The pose stands still"), Pose.BodyPose.PlayRate, 0.f);
    }
    Frame.Outfit.Body.Legs = 0.f;
    Frame.Motion.Speed = Frame.Walk;
    Settle();
    TestNearlyEqual(TEXT("A walking body moves its arms clear of its hips"), Settle(), Clearance.Moving, HalfFloat);
    Frame.Motion.Speed = 0.f;
    Settle();
    Settle();
    Play(EMythicMassRowEventKind::Swing);
    TestNearlyEqual(TEXT("A swing keeps the authored share"), Settle(), Clearance.Moving * Layers.Swing.ArmClearance, HalfFloat);
    TestTrue(TEXT("A swing follows its own path more closely than a walk"), Layers.Swing.ArmClearance < 1.f);
    Motion.RowEventPlayback.Advance(Layers.Swing.LengthSeconds, Layers);
    TestNearlyEqual(TEXT("The clearance returns after the swing"), Settle(), Clearance.Standing, HalfFloat);
    Play(EMythicMassRowEventKind::Death);
    TestEqual(TEXT("A falling body meets its corpse in the same pose"), Settle(), 0.f);
    Motion.ArmWeight.Reset();
    const auto Lying = Motion.RowEventPlayback.Evaluate(Provider->GetNumLayers(), Provider->GetSequences(), Layers);
    TestEqual(TEXT("A body that comes into view dead does not move its arms"),
        MythicNpcPlayback::FAnimation(Lying, Frame, Gait, Clearance, Motion, Tuning, .01f).ArmWeight, 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcJumpTest, "Mythic.Mass.Presentation.JumpAndLand",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcJumpTest::RunTest(const FString&) {
    FMythicNpcAgentFragment Agent;
    Agent.RunSpeed = 400.f;
    Agent.Floor.bPrecise = true;
    TestFalse(TEXT("A grounded kind opts out of jumping"), Agent.RequestJump(true));
    Agent.JumpHeight = 80.f;
    TestTrue(TEXT("A stalled agent checks for a barrier"), Agent.RequestJump(true));
    TestFalse(TEXT("The next request cannot replace a pending check"), Agent.RequestJump(false));
    Agent.Jump = EMythicNpcJump::Airborne;
    TestFalse(TEXT("No second launch while airborne"), Agent.RequestJump(false));

    FMythicNpcJumpArc Arc;
    const FVector Start(300., 100., -13000.);
    MythicNpcSpawner::FAgentSite Site{{}, Start, FVector3f::UpVector};
    TestFalse(TEXT("No ballistic motion without gravity"), Arc.Launch(Start, Site, 10., 80., 0.));
    auto Ledge = Site;
    Ledge.Position += FVector(100., 0., 81.);
    TestFalse(TEXT("An unreachable ledge requires replanning"), Arc.Launch(Start, Ledge, 10., 80., -1000.));
    if (!TestTrue(TEXT("Valid level jump"), Arc.Launch(Start, Site, 10., 80., -1000.))) return false;
    TestTrue(TEXT("Launch and landing share the original anchor"), Arc.Path.Sample(10.) == Start && Arc.Path.Sample(11.) == Start);
    TestNearlyEqual(TEXT("Apex follows the kind profile"), Arc.Path.Sample(10.4).Z, Start.Z + 80., 1.e-5);
    Site.Position = Start + FVector(200., 0., -45.);
    Site.FloorNormal = FVector3f(-.6f, 0.f, .8f);
    if (!TestTrue(TEXT("Lower destination"), Arc.Launch(Start, Site, 10., 80., -1000.))) return false;
    TestNearlyEqual(TEXT("Asymmetric flight time"), Arc.Path.Duration, .9, 1.e-5);
    TestTrue(TEXT("Late simulation update lands exactly on the destination"), Arc.Path.Sample(12.).Equals(Site.Position));
    FMythicNpcView Remote;
    Remote.Frame.Instance.EmbodimentGeneration = 1;
    Remote.Frame.ContactHalfHeight = Remote.Frame.AnchorHeight = 90;
    Remote.Frame.Motion.Location = Start;
    FMythicNpcPoseUpdate Packet;
    Packet.Generation = Remote.Frame.Instance.EmbodimentGeneration;
    Packet.Motion.Location = Arc.Path.Sample(10.1);
    Packet.Motion.Flight = Arc.Path;
    if (!TestTrue(TEXT("The first airborne packet can arrive late"), Remote.ApplyPose(2, Packet, 10.3))) return false;
    const auto Peak = Arc.Path.Sample(10.4);
    TestTrue(TEXT("Body and contact reach the apex without a second packet"),
        Remote.Sample(10.4).GetLocation().Equals(Peak) && Remote.ContactAt(10.4).Center.Equals(Peak));
    TestTrue(TEXT("Missing the landing packet cannot carry the body past support"),
        Remote.Sample(12.).GetLocation().Equals(Site.Position));
    FMythicNpcView Joined;
    Joined.ApplySnapshot(Remote.Frame, 10.35);
    TestTrue(TEXT("Joining mid-flight recovers the path from membership"),
        Joined.Sample(10.4).GetLocation().Equals(Peak));
    auto Old = Remote.Frame;
    Old.Motion.Flight.Reset();
    Old.MotionSequence = 1;
    Old.Motion.Location = Start;
    Remote.ApplySnapshot(Old, 12.);
    TestTrue(TEXT("A delayed membership row preserves the newer path"), Remote.Frame.Motion.Flight.IsSet());
    Packet.Motion.Flight.Reset();
    Packet.Motion.Location = Site.Position;
    TestTrue(TEXT("Ground motion retires the path"), Remote.ApplyPose(3, Packet, 12.) && !Remote.Frame.Motion.Flight);

    Agent.Floor.Check = EMythicFloorCheck::Queued;
    Agent.Floor.NavigationZ = Start.Z;
    Arc.Landing.SetFloor(Agent.Floor);
    TestTrue(TEXT("Landing restores physical contact while a queued check is still waiting"),
        Agent.Floor.bSampled && Agent.Floor.bPrecise && Agent.Floor.Check == EMythicFloorCheck::Queued
        && Agent.Floor.Contact == Site.Position && Agent.Floor.NavigationZ == Site.Position.Z);
    TestNearlyEqual(TEXT("First stride uses the destination slope"),
        Agent.Floor.HeightAt(Site.Position + FVector(4., 0., 0.)), Site.Position.Z + 3., 1.e-5);
    Site.FloorNormal = FVector3f::ZeroVector;
    TestFalse(TEXT("An unverified placement cannot serve as a landing"), Arc.Launch(Start, Site, 10., 80., -1000.));

    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& Landing = Settings.LayersFor(EMythicNpcRig::Modular).Landing;
    if (!TestTrue(TEXT("Modular landing is a manual layer"), Landing.IsValid() && Landing.LayerIndex > 0)) return false;
    for (const auto& Pair : Settings.PartProviders) {
        const auto* Provider = Pair.Value.LoadSynchronous();
        if (!TestTrue(TEXT("Every fitted part supports the same landing layer and sequence"), Provider
                && Provider->GetLayers().IsValidIndex(Landing.LayerIndex)
                && Provider->GetSequences().IsValidIndex(Landing.SequenceIndex)
                && Provider->GetSequences()[Landing.SequenceIndex].Sequence != nullptr)) return false;
    }
    return true;
}

#endif
