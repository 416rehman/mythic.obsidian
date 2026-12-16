#include "Mass/MythicMassWildlife.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendSpace.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Mass/MythicMassHumanoidPlayback.h"
#include "Mass/MythicMassVisualHandoff.h"
#include "Mass/MythicNpcTemplates.h"
#include "MassEntitySubsystem.h"
#include "MassCommandBuffer.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassSimulationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

TRACE_DECLARE_INT_COUNTER(MythicMassWildlifeRequests, TEXT("Mythic/MassWildlife/PlaybackRequests"));
TRACE_DECLARE_INT_COUNTER(MythicMassWildlifeResolves, TEXT("Mythic/MassWildlife/ResolvedDescriptors"));
TRACE_DECLARE_INT_COUNTER(MythicMassDrawn, TEXT("Mythic/MassWildlife/SubmittedInstances"));

namespace {

bool IsLoadedAt(UWorld& World, const FVector& Location) {
    if (auto* Partition = World.GetSubsystem<UWorldPartitionSubsystem>(); Partition && World.GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Location);
        Source.bUseGridLoadingRange = false;
        Source.Radius = 100.f;
        return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

void SetWeight(UAnimSequenceTransformProviderDataInstance& Player, int32 Track, int32 Layer, float Weight) {
    if (!FMath::IsNearlyEqual(Player.GetLayerWeight(Track, Layer), Weight, .001f)) Player.SetLayerWeight(Track, Layer, Weight);
}

bool ConfigureGait(const UAnimSequenceTransformProviderData& Provider, FMythicNpcMeshClips& Clips) {
    if (Provider.GetNumLayers() < 3 || Provider.GetSequences().Num() < 4 || Provider.GetBlendSpaces().IsEmpty()) return false;
    Clips.IdleLength = Provider.GetSequencePlayLength(0);
    const auto* Space = Provider.GetBlendSpaces()[0].BlendSpace.Get();
    if (!Space) return false;
    // A kind with one gait can cover both speeds by retiming the same clip.
    for (const FBlendSample& Sample : Space->GetBlendSamples()) {
        const float Input = Sample.SampleValue.X;
        if (Input <= 0.f) continue;
        if (Sample.Animation == Provider.GetSequences()[2].Sequence.Get() && (Clips.WalkInput <= 0.f || Input < Clips.WalkInput)) {
            Clips.WalkInput = Input;
            Clips.WalkLength = Provider.GetSequencePlayLength(2) / FMath::Max(Sample.RateScale, UE_SMALL_NUMBER);
        }
        if (Sample.Animation == Provider.GetSequences()[3].Sequence.Get() && Input > Clips.RunInput) {
            Clips.RunInput = Input;
            Clips.RunLength = Provider.GetSequencePlayLength(3) / FMath::Max(Sample.RateScale, UE_SMALL_NUMBER);
        }
    }
    return Clips.IdleLength > 0.f && Clips.RunInput > Clips.WalkInput && Clips.WalkLength > 0.f && Clips.RunLength > 0.f;
}
}

bool UMythicMassWildlifeSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const {
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

double UMythicMassWildlifeSubsystem::CurrentServerTime() const {
    const UWorld* World = GetWorld();
    const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    return GameState ? GameState->GetServerWorldTimeSeconds() : (World ? World->GetTimeSeconds() : 0.);
}

void UMythicMassWildlifeSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() != NM_DedicatedServer) {
        if (auto* Simulation = InWorld.GetSubsystem<UMassSimulationSubsystem>()) {
            Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &ThisClass::RefreshLocal);
        }
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::FinishWithdrawals);
    }
}

void UMythicMassWildlifeSubsystem::OnWorldEndPlay(UWorld& InWorld) {
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    if (auto* Simulation = InWorld.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
    }
    if (auto* Mass = InWorld.GetSubsystem<UMassEntitySubsystem>(); Mass && !Visible.IsEmpty()) {
        FMassEntityManager& Manager = Mass->GetMutableEntityManager();
        for (const auto& Entry : Visible) {
            if (Manager.IsEntityValid(Entry.Value)) {
                WithdrawNative(Entry.Value, Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entry.Value));
                Manager.Defer().DestroyEntity(Entry.Value);
            }
        }
    }
    Visible.Reset();
    PendingWithdrawals.Reset();
    Riding.Reset();
    Super::OnWorldEndPlay(InWorld);
}

void UMythicMassWildlifeSubsystem::Deinitialize() {
    Loads.Reset();
    Super::Deinitialize();
}

void UMythicMassWildlifeSubsystem::EndRide(FMythicEntityPresentationInstance Instance, const AActor& Seat) {
    // A remount can reach a remote viewer before the old seat closes.
    const auto* Occupant = Riding.Find(Instance);
    if (Occupant && Occupant->Get(true) == &Seat) Riding.Remove(Instance);
}

void UMythicMassWildlifeSubsystem::RefreshLocal(float) {
    UWorld& World = *GetWorld();
    if (World.GetTimeSeconds() < NextLocalRefresh) return;
    NextLocalRefresh = World.GetTimeSeconds() + UMythicPopulationSettings::Get().SpeciesPresentation.RefreshIntervalSeconds;
    if (FApp::CanEverRender() && IsGPUSkinSceneExtensionEnabled() && World.GetFeatureLevel() >= ERHIFeatureLevel::SM6)
        RefreshPresentation();
}

void UMythicMassWildlifeSubsystem::FProviderLoad::Request(double Now, bool bLoaded, int32& Remaining,
    TFunctionRef<TSharedPtr<FStreamableHandle>()> Start) {
    if (Remaining <= 0 || Now < RetryAfter || (Handle && !Handle->WasCanceled() && (bLoaded || !Handle->HasLoadCompleted()))) {
        return;
    }
    --Remaining;
    RetryAfter = Now + UMythicPopulationSettings::Get().SpeciesPresentation.ProviderRetrySeconds;
    Handle = Start();
}

const FMythicNpcMeshClips* UMythicMassWildlifeSubsystem::ResolveMesh(uint8 Species, uint8 Coat, int32& RemainingLoads) {
    const uint16 Key = (static_cast<uint16>(Species) << 8) | Coat;
    if (const auto* Existing = Meshes.Find(Key)) {
        return Existing;
    }
    const auto& Kinds = MythicPedFactory::GetKinds();
    const auto* Soft = Kinds.FindProvider(Species, Coat);
    if (!Soft) {
        return {};
    }
    Loads.FindOrAdd(Soft->ToSoftObjectPath()).Request(GetWorld()->GetTimeSeconds(), Soft->IsValid(), RemainingLoads, [&] {
        return UAssetManager::GetStreamableManager().RequestAsyncLoad(Soft->ToSoftObjectPath());
    });
    UAnimSequenceTransformProviderData* Provider = Soft->Get();
    FMythicNpcMeshClips Clips;
    if (!Provider || Provider->IsCompiling() || !Provider->IsEnabled() || !Provider->GetSkinnedAsset()
        || !ConfigureGait(*Provider, Clips)) return nullptr;
    const auto* RenderData = Provider->GetSkinnedAsset()->GetResourceForRendering();
    if (!RenderData || !RenderData->HasUnifiedBoneMap()) {
        return {};
    }
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) {
        return {};
    }
    FSkinnedMeshInstanceVisualizationDesc Desc;
    auto& Mesh = Desc.Meshes.AddDefaulted_GetRef();
    Mesh.Asset = Provider->GetSkinnedAsset();
    Mesh.TransformProvider = Provider;
    const auto* Row = Kinds.Presentation.FindRef(Species);
    const auto* Materials = Row ? Row->Variation.FindCoat(Coat) : nullptr;
    if (Coat && !Materials) {
        return {};
    }
    if (Materials) {
        Mesh.MaterialOverrides = Materials->Materials;
    }
    Clips.Mesh = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
    return Clips.Mesh.IsValid() ? &Meshes.Add(Key, Clips) : nullptr;
}

void UMythicMassWildlifeSubsystem::WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual) {
    if (auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>(); Visual.bSubmitted && Representation) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        WithdrawNative(Entity, Visual, Infos.IsValidIndex(Visual.Clips.Mesh.ToIndex()) ? &Infos[Visual.Clips.Mesh.ToIndex()] : nullptr);
    } else {
        WithdrawNative(Entity, Visual, nullptr);
    }
}

void UMythicMassWildlifeSubsystem::WithdrawNative(FMassEntityHandle Entity, FMythicMassAnimalVisual& Visual,
    FMassInstancedSkinnedMeshInfo* Info) {
    if (Visual.bSubmitted && Info && Info->IsValid()) {
        if (MythicMassVisualHandoff::HidePrimitive(*Info, Entity)) PendingWithdrawals.Add(Entity, Visual.Clips.Mesh);
        Info->RemoveInstance(Entity, 0.f);
    }
    Visual.bSubmitted = Visual.bNativeVisible = false;
}

void UMythicMassWildlifeSubsystem::FinishWithdrawals(UWorld* World, ELevelTick, float) {
    if (World != GetWorld() || PendingWithdrawals.IsEmpty()) return;
    if (auto* Representation = World->GetSubsystem<UMassRepresentationSubsystem>()) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        for (const auto& Entry : PendingWithdrawals) {
            if (Infos.IsValidIndex(Entry.Value.ToIndex()) && Infos[Entry.Value.ToIndex()].IsValid()) {
                // A strike or detach can arrive after submission and before the stock PostPhysics flush.
                auto& Info = Infos[Entry.Value.ToIndex()];
                MythicMassVisualHandoff::HidePrimitive(Info, Entry.Key);
                Info.RemoveInstance(Entry.Key, 0.f);
            }
        }
    }
    PendingWithdrawals.Reset();
}

void UMythicMassWildlifeSubsystem::RefreshPresentation() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassWildlife_Views);
    UWorld& World = *GetWorld();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Live = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Mass || !Live || Mass->GetEntityManager().RequiresDeferredCommands()) {
        return;
    }
    const auto Cameras = FMythicMassViewers::Read(World).LocalEyes();
    const auto& Settings = UMythicPopulationSettings::Get();
    auto& Manager = Mass->GetMutableEntityManager();
    const double MaxSquared = FMath::Square(Settings.MaxDistance);
    struct FCandidate {
        FMassEntityHandle Agent;
        const FMythicNpcFrame* Frame;
        double DistanceSquared;
    };
    FMemMark Mark(FMemStack::Get());
    TArray<FCandidate, TMemStackAllocator<>> Sorted;
    Keep.Reset();
    for (const auto& [Entity, View] : Live->GetViews()) {
        const auto& Frame = View.Frame;
        if (!Frame.IsCreature() || Live->HasCorpse(Frame.Instance) || IsRidden(Frame.Instance)) continue;
        double Distance = TNumericLimits<double>::Max();
        for (const FVector& Camera : Cameras) {
            Distance = FMath::Min(Distance, FVector::DistSquared(Camera, Frame.Motion.Location));
        }
        if (Distance > MaxSquared) continue;

        if (const auto* Existing = Visible.Find(Frame.Instance)) {
            auto& Visual = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(*Existing);
            if (Visual.Kind == Frame.KindIndex && Visual.Coat == Frame.Coat) {
                Visual.Agent = Entity;
                Keep.Add(Frame.Instance);
            }
            continue;
        }
        Sorted.Add({Entity, &Frame, Distance});
    }
    Sorted.Sort([](const FCandidate& A, const FCandidate& B) {
        const bool bHasSlot = A.Frame->Motion.bHasSlot;
        return bHasSlot != B.Frame->Motion.bHasSlot ? bHasSlot : A.DistanceSquared < B.DistanceSquared;
    });
    TArray<FMythicMassAnimalVisual, TMemStackAllocator<>> Pending;
    int32 RemainingLoads = Settings.SpeciesPresentation.MaxProviderRequestsPerRefresh;
    for (const auto& Candidate : Sorted) {
        const auto& Frame = *Candidate.Frame;
        const auto* Clips = ResolveMesh(Frame.KindIndex, Frame.Coat, RemainingLoads);
        if (!Clips || !IsLoadedAt(World, Frame.Motion.Location)) continue;
        auto& Visual = Pending.AddDefaulted_GetRef();
        Visual.Agent = Candidate.Agent;
        Visual.Kind = Frame.KindIndex;
        Visual.Coat = Frame.Coat;
        Visual.Instance = Frame.Instance;
        Visual.Clips = *Clips;
        Visual.Phase = Frame.Phase / (float(MAX_uint8) + 1.f);
    }
    const auto Created = MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::SingleVisual, Pending.Num(),
        [&](TConstArrayView<FMassEntityHandle> Entities) {
            for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entities[Index]) = MoveTemp(Pending[Index]);
            }
        });
    for (const auto Entity : Created) {
        if (!Manager.IsEntityValid(Entity)) continue;
        const auto& Instance = Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(Entity).Instance;
        Visible.Add(Instance, Entity);
        Keep.Add(Instance);
    }
    for (auto It = Visible.CreateIterator(); It; ++It) {
        if (!Keep.Contains(It.Key())) {
            WithdrawNative(It.Value(), Manager.GetFragmentDataChecked<FMythicMassAnimalVisual>(It.Value()));
            Manager.DestroyEntity(It.Value());
            It.RemoveCurrent();
        }
    }
    if (Visible.IsEmpty()) {
        SubmittedCount = 0;
    }
}

UMythicMassWildlifeProcessor::UMythicMassWildlifeProcessor() : Query(*this) {
    ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Standalone | EProcessorExecutionFlags::Client);
    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Representation;
    bRequiresGameThreadExecution = true;
}

void UMythicMassWildlifeProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
    Query.AddRequirement<FMythicMassAnimalVisual>(EMassFragmentAccess::ReadWrite);
    Query.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicMassWildlifeProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassWildlife_Animation);
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) {
        return;
    }
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    auto* Wildlife = GetWorld()->GetSubsystem<UMythicMassWildlifeSubsystem>();
    if (!Wildlife) return;
    const auto* VisComponent = Representation->GetVisualizationComponent();
    FMythicMassPlaybackPass Playback(Infos.Num());
    const double Now = GetWorld()->GetTimeSeconds();
    const auto* Live = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const double ServerTime = Wildlife->CurrentServerTime();
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& RowEventTuning = Settings.SpeciesRowEvents;
    const auto& Gait = Settings.SpeciesPresentation;
    int32 Submitted = 0;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        auto Visuals = Chunk.GetMutableFragmentView<FMythicMassAnimalVisual>();
        for (int32 Index = 0; Index < Visuals.Num(); ++Index) {
            auto& Visual = Visuals[Index];
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            const auto* Row = Live ? Live->Find(Visual.Agent) : nullptr;
            const auto MeshIndex = Visual.Clips.Mesh.ToIndex();
            auto* MeshInfo = Infos.IsValidIndex(MeshIndex) ? &Infos[MeshIndex] : nullptr;
            if (!MeshInfo || !MeshInfo->IsValid() || !Row || Row->Frame.Instance != Visual.Instance
                || Live->HasCorpse(Visual.Instance) || Wildlife->IsRidden(Visual.Instance)) {
                Wildlife->WithdrawNative(Entity, Visual, MeshInfo);
                continue;
            }
            auto& Info = *MeshInfo;
            const auto& Clips = Visual.Clips;
            const auto& Frame = Row->Frame;
            const FTransform Transform = Row->Sample(Now);
            const float Speed = Frame.Motion.Speed;
            const float WalkSpeed = Frame.Walk;
            const float RunSpeed = Frame.Run;
            const auto Binding = Visual.bSubmitted
                ? Playback.Resolve(MeshIndex, Info, FMythicMassPlaybackPass::FKey(Entity), nullptr)
                : FMythicMassPlaybackPass::FTrack{};
            const int32 Track = Binding.Index;
            auto* Player = Binding.bDrawable ? Binding.Player : nullptr;
            Visual.RowEventPlayback.Advance(Chunk.GetDeltaTimeSeconds(), RowEventTuning);
            Visual.RowEventPlayback.Ingest(Frame.Events, ServerTime, RowEventTuning);
            const FMythicMassRowEventEval EventEval = Player
                ? Visual.RowEventPlayback.Evaluate(Player->GetNumLayers(), Player->GetSequences(), RowEventTuning)
                : FMythicMassRowEventEval{};
            const float WalkBlend = FMath::SmoothStep(WalkSpeed * Gait.WalkStart, WalkSpeed * Gait.WalkFull, Speed);
            const float RunBlend = FMath::SmoothStep(WalkSpeed, FMath::Lerp(WalkSpeed, RunSpeed, Gait.RunFull), Speed);
            Visual.WalkWeight = FMath::FInterpTo(Visual.WalkWeight, WalkBlend, Chunk.GetDeltaTimeSeconds(), Gait.WalkResponse);
            Visual.RunWeight = FMath::FInterpTo(Visual.RunWeight, RunBlend, Chunk.GetDeltaTimeSeconds(), Gait.RunResponse);
            const float GaitWeight = EventEval.bSuppressLocomotion ? 0.f : FMath::Lerp(Visual.WalkWeight, 1.f, Visual.RunWeight);
            const bool bMoving = GaitWeight > ZERO_ANIMWEIGHT_THRESH;
            FMassRepresentationAnimationFragment Animation;
            Animation.AnimData.SequenceIndex = EventEval.bOverrideBaseLayer ? EventEval.BaseSequenceIndex : 0;
            Animation.AnimData.Position = EventEval.bOverrideBaseLayer ? EventEval.BasePosition : Visual.Phase * Clips.IdleLength;
            Animation.AnimData.BlendTime = 0.f;
            Animation.AnimData.PlayRate = EventEval.bOverrideBaseLayer ? EventEval.BasePlayRate : 1.f;
            Animation.AnimData.LoopMode = EventEval.bOverrideBaseLayer
                ? EAnimSequenceTrackLoopMode::Clamp : EAnimSequenceTrackLoopMode::Loop;
            FMassRepresentationAnimationManualLayersFragment Attention;
            FMassRepresentationAnimationBlendSpaceLayersFragment Locomotion;
            if (bMoving) {
                auto& Layer = Locomotion.BlendSpaceLayers.AddDefaulted_GetRef();
                Layer.LayerIndex = 2;
                const float RunShare = Visual.RunWeight / GaitWeight;
                const float Cycle = FMath::Lerp(Clips.WalkLength, Clips.RunLength, RunShare);
                Layer.Data.BlendPosition = FVector2f(FMath::Lerp(Clips.WalkInput, Clips.RunInput, RunShare), 0.f);
                Layer.Data.Position = Visual.Phase * Cycle;
                const bool bRunLeads = RunShare > .5f;
                const float LeaderSpeed = bRunLeads ? RunSpeed : WalkSpeed;
                const float LeaderRate = LeaderSpeed > 0.f ? Speed / LeaderSpeed : 0.f;
                Layer.Data.PlayRate = LeaderRate * Animation.AnimData.PlayRate * Cycle / (bRunLeads ? Clips.RunLength : Clips.WalkLength);
                Layer.Data.BlendTime = 0.f;
            }
            for (const FMythicMassRowEventEval::FLayer& LayerEval : EventEval.ManualLayers) {
                FMassManualLayerData& LayerData = Attention.ManualLayers.AddDefaulted_GetRef();
                LayerData.LayerIndex = LayerEval.LayerIndex;
                LayerData.Data.SequenceIndex = LayerEval.SequenceIndex;
                LayerData.Data.Position = LayerEval.Position;
                LayerData.Data.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
            }
            if (Player) {
                const bool bSwitchBase = (EventEval.bOverrideBaseLayer != Visual.bWasRowEventBaseOverride)
                    || (EventEval.bOverrideBaseLayer && EventEval.BaseEventSequence != Visual.ActiveBaseEventSequence)
                    || Player->GetSequenceIndex(Track, 0) != Animation.AnimData.SequenceIndex;
                if (bSwitchBase && Player->SetAutoPlayData(Track, 0, Animation.AnimData)) {
                    Visual.bWasRowEventBaseOverride = EventEval.bOverrideBaseLayer;
                    Visual.ActiveBaseEventSequence = EventEval.bOverrideBaseLayer ? EventEval.BaseEventSequence : 0;
                }
                if (!FMath::IsNearlyEqual(Player->GetPlayRate(Track, 0), Animation.AnimData.PlayRate, .01f))
                    Player->SetPlayRate(Track, 0, Animation.AnimData.PlayRate);
                const FMythicMassRowEventEval::FLayer* LayerOne = EventEval.ManualLayers.FindByPredicate(
                    [](const FMythicMassRowEventEval::FLayer& Entry) { return Entry.LayerIndex == 1; });
                SetWeight(*Player, Track, 1, LayerOne ? LayerOne->Weight : 0.f);
                if (!Locomotion.BlendSpaceLayers.IsEmpty()) {
                    const auto& Layer = Locomotion.BlendSpaceLayers[0].Data;
                    if (Player->GetBlendSpaceIndex(Track, 2) != Layer.BlendSpaceIndex)
                        Player->SetBlendSpaceData(Track, 2, Layer);
                    else if (!FMath::IsNearlyEqual(Player->GetPlayRate(Track, 2), Layer.PlayRate, .01f))
                        Player->SetPlayRate(Track, 2, Layer.PlayRate);
                }
                SetWeight(*Player, Track, 2, GaitWeight);
            }
            const auto* Resolved = Player && VisComponent ? VisComponent->FindResolvedAnimState(Entity) : nullptr;
            const bool bDraw = Resolved && Resolved->AnimSequence.IsValid();
            FTransform DrawTransform = Transform;
            FTransform Previous = Visual.LastTransform;
            MythicMassVisualHandoff::SetDrawVisibility(bDraw, Visual.bNativeVisible, DrawTransform, Previous);
            Wildlife->PendingWithdrawals.Remove(Entity);
            UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(Entity, Info, DrawTransform, Previous, 0.f);
            UMassConsumeInstancedSkinnedMeshAnimationProcessor::UpdateMeshAnimation(Entity, Info, Animation, &Locomotion, &Attention, 0.f);
            Visual.bSubmitted = true;
            Visual.bNativeVisible = bDraw;
            Visual.LastTransform = Transform;
            Submitted += bDraw;
        }
    });
    TRACE_COUNTER_SET(MythicMassWildlifeRequests, Playback.Requests);
    TRACE_COUNTER_SET(MythicMassWildlifeResolves, Playback.ResolvedBatches);
    TRACE_COUNTER_SET(MythicMassDrawn, Submitted);
    Wildlife->SubmittedCount = Submitted;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeGroundPlaybackTest, "Mythic.LivingWorld.Integration.WildlifeGroundPlayback",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeGroundPlaybackTest::RunTest(const FString&) {
    const auto& Kinds = MythicPedFactory::GetKinds();
    for (const auto& Pair : Kinds.Presentation) {
        const auto& Row = *Pair.Value;
        const auto* Provider = Row.Provider.LoadSynchronous();
        if (!TestNotNull(TEXT("Each kind has a Mass animation provider"), Provider)) return false;
        FMythicNpcMeshClips Clips;
        if (!TestTrue(TEXT("Two positive movement rates are usable in Mass"), ConfigureGait(*Provider, Clips))) return false;
        TestNearlyEqual(TEXT("The walking stride uses the authored speed"), Clips.WalkInput, Row.WalkSpeed);
        TestNearlyEqual(TEXT("The running stride uses the authored speed"), Clips.RunInput, Row.RunSpeed);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeAdmissionTest, "Mythic.LivingWorld.Integration.WildlifeAdmission",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeAdmissionTest::RunTest(const FString&) {
    const double ProviderRetrySeconds = UMythicPopulationSettings::Get().SpeciesPresentation.ProviderRetrySeconds;
    UMythicMassWildlifeSubsystem::FProviderLoad Load;
    int32 Requests = 0;
    int32 Remaining = 1;
    const auto Reject = [&]() -> TSharedPtr<FStreamableHandle> { ++Requests; return nullptr; };
    Load.Request(0., false, Remaining, Reject);
    Remaining = 1;
    Load.Request(ProviderRetrySeconds - 1., false, Remaining, Reject);
    TestEqual(TEXT("An unavailable species observes the retry delay"), Requests, 1);
    Remaining = 0;
    Load.Request(ProviderRetrySeconds, false, Remaining, Reject);
    TestEqual(TEXT("An overdue retry respects the view's load budget"), Requests, 1);
    Remaining = 1;
    Load.Request(ProviderRetrySeconds, false, Remaining, Reject);
    TestEqual(TEXT("A rejected request is retried once eligible"), Requests, 2);
    Load.Handle = UAssetManager::GetStreamableManager().RequestSyncLoad(FSoftObjectPath(UObject::StaticClass()));
    Remaining = 1;
    if (TestTrue(TEXT("A completed streamable handle is available"), Load.Handle && Load.Handle->HasLoadCompleted())) {
        Load.Request(2. * ProviderRetrySeconds, true, Remaining, Reject);
        TestEqual(TEXT("A successful resident provider keeps its handle"), Requests, 2);
        Load.Request(2. * ProviderRetrySeconds, false, Remaining, Reject);
        TestEqual(TEXT("A completed handle with no provider retries"), Requests, 3);
    }

    FTransform Native = FTransform::Identity;
    FTransform Previous = Native;
    MythicMassVisualHandoff::SetDrawVisibility(false, false, Native, Previous);
    TestTrue(TEXT("A warming instance has no draw or velocity"), Native.GetScale3D().IsZero() && Previous.GetScale3D().IsZero());
    Native = FTransform::Identity;
    MythicMassVisualHandoff::SetDrawVisibility(true, false, Native, Previous);
    TestTrue(TEXT("The first ready draw starts at the current transform"), Native.Equals(Previous) && !Native.GetScale3D().IsZero());
    return true;
}
#endif
