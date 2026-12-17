#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcPresentation.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcGroundPlaybackTest, "Mythic.LivingWorld.Integration.NpcGroundPlayback",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcGroundPlaybackTest::RunTest(const FString&) {
    const auto& Kinds = MythicPedFactory::GetKinds();
    for (const auto& Pair : Kinds.Presentation) {
        const auto& Row = *Pair.Value;
        const auto* Provider = Row.Provider.LoadSynchronous();
        if (!TestNotNull(TEXT("Each kind has a Mass animation provider"), Provider)) return false;
        FMythicNpcGait Clips;
        if (!TestTrue(TEXT("Two positive movement rates are usable in Mass"), MythicNpcPlayback::ConfigureGait(*Provider, Clips))) return false;
        TestNearlyEqual(TEXT("The walking stride uses the authored speed"), Clips.WalkInput, Row.WalkSpeed);
        TestNearlyEqual(TEXT("The running stride uses the authored speed"), Clips.RunInput, Row.RunSpeed);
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
            return MythicNpcPlayback::FAnimation(Events, Frame, Gait, Motion, Settings.Presentation, 1.f);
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
    const auto& Kinds = MythicPedFactory::GetKinds();
    for (const auto& Pair : Kinds.Presentation) {
        CheckRig(Pair.Value->Provider.LoadSynchronous(), EMythicNpcRig::SingleMesh);
    }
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
    TestFalse(TEXT("No ballistic motion without gravity"), Arc.Launch(Start, Start, 10., 80., 0.));
    TestFalse(TEXT("An unreachable ledge requires replanning"), Arc.Launch(Start, Start + FVector(100., 0., 81.), 10., 80., -1000.));
    if (!TestTrue(TEXT("Valid level jump"), Arc.Launch(Start, Start, 10., 80., -1000.))) return false;
    TestTrue(TEXT("Launch and landing share the original anchor"), Arc.Sample(10.) == Start && Arc.Sample(11.) == Start);
    TestNearlyEqual(TEXT("Apex follows the kind profile"), Arc.Sample(10.4).Z, Start.Z + 80., 1.e-5);
    const FVector End = Start + FVector(200., 0., -45.);
    if (!TestTrue(TEXT("Lower destination"), Arc.Launch(Start, End, 10., 80., -1000.))) return false;
    TestNearlyEqual(TEXT("Asymmetric flight time"), Arc.Duration, .9, 1.e-5);
    TestTrue(TEXT("Late simulation update lands exactly on the destination"), Arc.Sample(12.).Equals(End));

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
