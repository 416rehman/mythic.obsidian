#include "Mass/MythicMassHumanoids.h"
#include "Replication/MythicNpcReplication.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Mass/MythicMassHumanoidPlayback.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassPalette.h"
#include "Mass/MythicMassPelvis.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/EntityFragments.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassCharacterTrajectoryTypes.h"
#include "MassMovementFragments.h"
#include "MassSpringMovementFragments.h"
#include "MassCommandBuffer.h"
#include "MassCommonTypes.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "MassSimulationSubsystem.h"
#include "Mass/MythicMassVisualHandoff.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "MassCharacterTrajectoryGenerationProcessors.h"
#include "MassSpringMovementProcessors.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#endif
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"

TRACE_DECLARE_INT_COUNTER(MythicMassPartRequests, TEXT("Mythic/MassHumanoids/PlaybackRequests"));
TRACE_DECLARE_INT_COUNTER(MythicMassPartResolves, TEXT("Mythic/MassHumanoids/ResolvedDescriptors"));
TRACE_DECLARE_INT_COUNTER(MythicMassPeople, TEXT("Mythic/MassHumanoids/SubmittedPeople"));
TRACE_DECLARE_INT_COUNTER(MythicMassParts, TEXT("Mythic/MassHumanoids/SubmittedParts"));
TRACE_DECLARE_INT_COUNTER(MythicMassReplacedPeople, TEXT("Mythic/MassHumanoids/ReplacedBodies"));
TRACE_DECLARE_INT_COUNTER(MythicMassBatches, TEXT("Mythic/MassHumanoids/MaterialBatches"));
TRACE_DECLARE_INT_COUNTER(MythicMassActiveBatches, TEXT("Mythic/MassHumanoids/ActiveMaterialBatches"));
TRACE_DECLARE_INT_COUNTER(MythicMassReadyParts, TEXT("Mythic/MassHumanoids/ReadyPaletteTracks"));
TRACE_DECLARE_INT_COUNTER(MythicMassCustomFloats, TEXT("Mythic/MassHumanoids/SubmittedCustomFloats"));
TRACE_DECLARE_INT_COUNTER(MythicMassMoving, TEXT("Mythic/MassHumanoids/LocomotionBlends"));
TRACE_DECLARE_INT_COUNTER(MythicMassBracing, TEXT("Mythic/MassHumanoids/BraceLayers"));
TRACE_DECLARE_INT_COUNTER(MythicMassRowEventLayers, TEXT("Mythic/MassHumanoids/RowEventLayers"));

namespace {

struct FPendingModularVisual {
    FMythicMassHumanoidVisual Visual;
    FMythicMassPresentationMotion Motion;
};

TArray<FMassEntityHandle> CreateModularVisuals(FMassEntityManager& Manager, TArrayView<FPendingModularVisual> Pending) {
    return MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::ModularVisual, Pending.Num(),
        [&](TConstArrayView<FMassEntityHandle> Entities) {
            for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                const auto Entity = Entities[Index];
                auto& Row = Pending[Index];
                const auto& Transform = Row.Motion.NetworkTransform;
                Manager.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(Transform);
                Manager.GetFragmentDataChecked<FMassDesiredMovementFragment>(Entity).DesiredFacing = Transform.GetRotation();
                Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity) = MoveTemp(Row.Visual);
                Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity) = MoveTemp(Row.Motion);
            }
        });
}

FTransform SettleAtSample(const FTransform& Previous, const FTransform& Goal, float Delta, float& Remaining) {
    if (Delta >= Remaining || Remaining <= 0.f) {
        Remaining = 0.f;
        return Goal;
    }
    FTransform Result;
    Result.Blend(Previous, Goal, Delta / Remaining);
    Remaining -= Delta;
    return Result;
}

bool TransferGroundedVisual(FMassEntityManager& Manager, TMap<FMythicEntityPresentationInstance,FMassEntityHandle>& Visible,
    const FMythicMassHumanoidSample& Previous, const FMythicMassHumanoidSample& Current) {
    const auto Entity = Visible.FindRef(Previous.Instance);
    if (Previous.bEmbodied || !Current.bEmbodied || Current.bNeedsBody || Previous.ReplacementInstance != Current.Instance
        || !Entity.IsSet() || Visible.Contains(Current.Instance) || !Previous.Outfit.SameLook(Current.Outfit)) return false;
    auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
    if (!Visual.bTracksReady || Visual.bEmbodied || Visual.bReplacedParts || Visual.ReturnStart >= 0.
        || Visual.Revision != Previous.Outfit.Revision || Visual.OutfitIncarnation != Previous.Outfit.Incarnation) return false;
    Visible.Remove(Previous.Instance);
    Visible.Add(Current.Instance, Entity);
    Visual.Instance = Visual.BodyInstance = Current.Instance;
    Visual.Revision = Current.Outfit.Revision;
    Visual.OutfitIncarnation = Current.Outfit.Incarnation;
    Visual.MotionEpoch = Current.MotionEpoch;
    return true;
}

bool AdvanceReturnHeight(FMythicMassPresentationMotion& Motion, float BlendAlpha, float Speed, float Delta, bool bPoseCurrent, float& DrawOffsetZ) {
    const float Step = FMath::Max(UMythicPopulationSettings::Get().ModularPresentation.MinReturnHeightSpeedCmS, Speed) * FMath::Min(Delta, .05f);
    const float Target = FMath::Lerp(Motion.ReturnFromZ, Motion.HandoffOffsetZ, BlendAlpha);
    const bool bReveal = bPoseCurrent && Motion.bReturnDrawMatched && FMath::Abs(Motion.LastDrawOffsetZ - Target) <= Step + 1.f;
    DrawOffsetZ = Motion.LastDrawOffsetZ + FMath::Clamp(Target - Motion.LastDrawOffsetZ, -Step, Step);
    Motion.bReturnDrawMatched = bPoseCurrent && BlendAlpha >= 1.f && FMath::IsNearlyEqual(DrawOffsetZ, Target, 1.f);
    return bReveal;
}

void AdvanceBrace(FMythicMassPresentationMotion& Motion, bool bLocalBrace, float Delta, double ServerTime) {
    const FMythicModularPresentationTuning& Tuning = UMythicPopulationSettings::Get().ModularPresentation;
    Motion.BraceTime = bLocalBrace ? Tuning.BraceStartSeconds : Motion.BraceTime + Delta;
    if (Motion.LastBraceServerTime <= Motion.ConsumedBraceServerTime || ServerTime < Motion.LastBraceServerTime) return;
    Motion.ConsumedBraceServerTime = Motion.LastBraceServerTime;
    const float Position = Tuning.BraceStartSeconds + float(ServerTime - Motion.LastBraceServerTime);
    if (Position < Tuning.BraceLengthSeconds) Motion.BraceTime = FMath::Min(Motion.BraceTime, Position);
}

bool CanReplace(const AMythicNPCCharacter& Body, const FMythicEntityPresentationInstance& Instance) {
    const auto* Public = Body.GetEntityPresentationComponent_Implementation();
    const auto* Driver = Body.GetMesh();
    if (!Public || !Public->GetPublicIdentitySnapshot().IsActive() || Public->GetPublicIdentitySnapshot().Instance != Instance
        || Body.IsHidden() || !Driver || Driver->IsSimulatingPhysics() || !Body.LifeComponent
        || Body.LifeComponent->IsDead() || Body.LifeComponent->IsDowned()
        || (Driver->GetAnimInstance() && Driver->GetAnimInstance()->IsAnyMontagePlaying())) return false;
    for (const auto& Fact : Public->GetObservableFactsView()) {
        if (Fact.Subject == Instance.Handle && Fact.EmbodimentGeneration == Instance.EmbodimentGeneration
            && (Fact.ValueTag == MythicEntityPresentationTags::ObservableBehaviorFighting
                || Fact.ValueTag == MythicEntityPresentationTags::ObservableBehaviorSurrendering
                || Fact.ValueTag == MythicEntityPresentationTags::ObservableLifeDying)) return false;
    }
    return true;
}

void RestoreBodyParts(FMythicMassHumanoidVisual& Visual) {
    if (Visual.bReplacedParts) {
        if (auto* Renderer = Visual.Renderer.Get()) Renderer->SetMassPartsReplaced(false);
        Visual.bReplacedParts = false;
    }
}

bool HideSubmittedParts(FMassInstancedSkinnedMeshInfoArrayView& Infos, const FMythicMassHumanoidVisual& Visual, FMassEntityHandle Entity) {
    bool bUpdateQueued = false;
    for (const auto& Mesh : Visual.Meshes) {
        if (Infos.IsValidIndex(Mesh.ToIndex())) bUpdateQueued |= MythicMassVisualHandoff::HidePrimitive(Infos[Mesh.ToIndex()], Entity);
    }
    return bUpdateQueued;
}

bool HideSubmittedParts(UWorld& World, const FMythicMassHumanoidVisual& Visual, FMassEntityHandle Entity) {
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) return false;
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    return HideSubmittedParts(Infos, Visual, Entity);
}

bool IsCellReady(UWorld& World, const FVector& Location) {
    if (auto* WP = World.GetSubsystem<UWorldPartitionSubsystem>(); WP && World.GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Location);
        Source.bUseGridLoadingRange = false;
        Source.Radius = 100.f;
        return WP->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

bool HasGroundedDraw(FMassInstancedSkinnedMeshInfo& Info, FMassEntityHandle Entity, const FMythicMassHumanoidSample& Sample) {
    const auto* Data = FMythicMassPlaybackPass::GetPartData(Info);
    const auto* Component = Data ? Data->GetInstancedSkinnedMeshComponent() : nullptr;
    const auto* Id = Data ? Data->GetEntityToPrimitiveIdMap().Find(Entity) : nullptr;
    FTransform Draw;
    return Id && Component && Component->GetInstanceTransform(*Id, Draw, true)
        && Draw.GetLocation().Equals(Sample.Location, 1.) && Draw.GetRotation().AngularDistance(Sample.Rotation.Quaternion()) <= FMath::DegreesToRadians(1.)
        && Draw.GetScale3D().Equals(FVector(Sample.Scale), .001);
}

bool ReadNativePose(const FMythicMassPlaybackPass::FTrack& Binding, const FMythicMassHumanoidVisual& Visual,
    FMythicMassGroundPose& Pose) {
    const auto* Player = Binding.Player;
    const int32 Track = Binding.Index;
    if (!Player || !Visual.Idle.IsValid() || !Visual.Gait.IsValid() || Player->GetSequenceIndex(Track, 0) != 0) return false;
    Pose.IdlePhase = MythicMassGroundPose::Phase(Player->GetPosition(Track, 0).TargetPosition, Visual.Idle->GetPlayLength());
    Pose.GaitWeight = Player->GetBlendSpaceIndex(Track, 1) == 0 ? Player->GetLayerWeight(Track, 1) : 0.f;
    if (Pose.GaitWeight > ZERO_ANIMWEIGHT_THRESH) {
        Pose.BlendInput = Player->GetBlendSpacePosition(Track, 1);
        const float Cycle = MythicMassGroundPose::CycleLength(*Visual.Gait, Pose.BlendInput);
        if (Cycle <= UE_SMALL_NUMBER) return false;
        Pose.GaitPhase = MythicMassGroundPose::Phase(Player->GetPosition(Track, 1).TargetPosition, Cycle);
        Pose.GaitRate = Player->GetPlayRate(Track, 1);
    }
    return true;
}

int32 FindSlot(const USkeletalMesh& Mesh, FName Name) {
    return Mesh.GetMaterials().IndexOfByPredicate([Name](const FSkeletalMaterial& Slot) { return Slot.MaterialSlotName == Name; });
}
}

bool UMythicMassHumanoidSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UMythicMassHumanoidSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer) return;
    if (auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->OnPresentationRegistered.AddUObject(this, &ThisClass::OnRegistered);
        Registry->OnPresentationUnregistered.AddUObject(this, &ThisClass::OnUnregistered);
        TArray<UMythicEntityPresentationComponent*> Registered;
        Registry->GetRegisteredComponents(Registered);
        for (auto* Component : Registered) OnRegistered(Component->GetPublicIdentitySnapshot().Instance, Component);
    }
    if (auto* Simulation = World.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &ThisClass::Refresh);
    }
    FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::FinishWithdrawals);
}

void UMythicMassHumanoidSubsystem::OnWorldEndPlay(UWorld& World) {
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    PendingBraces.Reset();
    PendingRowEvents.Reset();
    PendingWithdrawals.Reset();
    Keep.Reset();
    WithdrawStationary();
    StationaryResources.Reset();
    if (auto* Simulation = World.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
    }
    if (auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->OnPresentationRegistered.RemoveAll(this);
        Registry->OnPresentationUnregistered.RemoveAll(this);
    }
    if (auto* Mass = World.GetSubsystem<UMassEntitySubsystem>()) {
        auto& Manager = Mass->GetMutableEntityManager();
        for (const auto& Pair : Visible) {
            if (Manager.IsEntityValid(Pair.Value)) {
                auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Pair.Value);
                HideSubmittedParts(World, Visual, Pair.Value);
                RestoreBodyParts(Visual);
                Manager.Defer().DestroyEntity(Pair.Value);
            }
        }
    }
    Visible.Reset();
    Bodies.Reset();
    Parts.Reset();
    Super::OnWorldEndPlay(World);
}

void UMythicMassHumanoidSubsystem::OnRegistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component) {
    if (auto* NPC = Cast<AMythicNPCCharacter>(Component->GetOwner()); NPC && !NPC->IsA<AMythicCreatureCharacter>()) {
        Bodies.Add(Instance, NPC);
    }
}

void UMythicMassHumanoidSubsystem::OnBodyAppearanceReady(AMythicNPCCharacter& Body, UMythicAppearanceRenderer& Renderer) {
    const auto* Public = Body.GetEntityPresentationComponent_Implementation();
    if (!Public || !Public->GetPresentationInstance().IsValid() || Body.IsHidden()) return;
    const auto Instance = Public->GetPresentationInstance();
    FMassEntityHandle Entity = FindVisual(Instance);
    bool bMatchingOutfit = true;
    if (!Entity.IsSet()) {
        const auto* Interest = GetWorld()->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
        if (!Interest) return;
        for (const auto& Viewer : FMythicMassViewers::Read(*GetWorld()).All()) {
            if (Entity.IsSet()) break;
            if (!Viewer.bLocal) continue;
            const auto* View = Interest->Views.FindRef(Viewer.Controller.Get()).Get();
            if (!View) continue;
            for (const auto& Row : View->GetVisible()) {
                if (Row.ReplacementInstance == Instance) {
                    Entity = FindVisual(Row.Instance);
                    bMatchingOutfit = Row.Outfit.SameLook(Renderer.GetRenderedState());
                    break;
                }
            }
        }
    }
    if (!Entity.IsSet()) return;
    auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (!Manager.IsEntityValid(Entity)) return;
    auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
    if (Visual.ReturnStart >= 0.) return;
    if (!bMatchingOutfit || !CanReplace(Body, Instance)) {
        if (HideSubmittedParts(*GetWorld(), Visual, Entity)) PendingWithdrawals.Add(Entity, Visual.Meshes);
        RestoreBodyParts(Visual);
        Visual.bPaletteSubmitted = Visual.bTracksReady = false;
        Visual.ReturnStart = GetWorld()->GetTimeSeconds();
        return;
    }
    if (!Visual.bTracksReady || !Renderer.SetMassPartsReplaced(true)) return;
    Visual.Body = &Body;
    Visual.BodyInstance = Instance;
    Visual.Renderer = &Renderer;
    Visual.bEmbodied = Visual.bReplacedParts = true;
    if (Visual.Instance != Instance) {
        Visual.ReturnStart = GetWorld()->GetTimeSeconds();
        Renderer.WakeMassParts();
    }
}

void UMythicMassHumanoidSubsystem::OnUnregistered(const FMythicEntityPresentationInstance& Instance, UMythicEntityPresentationComponent* Component) {
    if (Component && Bodies.FindRef(Instance).Get() == Component->GetOwner()) Bodies.Remove(Instance);
    if (const auto* Entity = Visible.Find(Instance); Entity && !GetWorld()->bIsTearingDown) {
        auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        if (Manager.IsEntityValid(*Entity)) {
            auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(*Entity);
            if (!Component || Visual.Body.Get() != Component->GetOwner()) return;
            if (!Visual.MotionEpoch) {
                if (HideSubmittedParts(*GetWorld(), Visual, *Entity)) PendingWithdrawals.Add(*Entity, Visual.Meshes);
                Visual.bPaletteSubmitted = Visual.bTracksReady = false;
            }
            RestoreBodyParts(Visual);
            if (Visual.MotionEpoch) {
                Visual.bEmbodied = false;
                Visual.Body.Reset();
                Visual.Renderer.Reset();
            }
        }
    }
}

void UMythicMassHumanoidSubsystem::FinishWithdrawals(UWorld* World, ELevelTick, float) {
    if (PendingWithdrawals.IsEmpty() || World != GetWorld()) return;
    auto* Representation = World->GetSubsystem<UMassRepresentationSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (Representation && Mass) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        const auto& Manager = Mass->GetEntityManager();
        for (const auto& Entry : PendingWithdrawals) {
            const auto* Visual = Manager.IsEntityValid(Entry.Key) ? Manager.GetFragmentDataPtr<FMythicMassHumanoidVisual>(Entry.Key) : nullptr;
            if (Visual && Visual->bTracksReady) continue;
            for (const auto& Mesh : Entry.Value) {
                if (!Infos.IsValidIndex(Mesh.ToIndex())) continue;
                MythicMassVisualHandoff::HidePrimitive(Infos[Mesh.ToIndex()], Entry.Key);
                Infos[Mesh.ToIndex()].RemoveInstance(Entry.Key, 0.f);
            }
        }
    }
    PendingWithdrawals.Reset();
}

bool UMythicMassHumanoidSubsystem::ShowStationary(const FCandidate& Candidate, int32& Loads, int32& Batches) {
    if (Stationary.Contains(Candidate.Instance)) return true;
    const auto& Frame = Candidate.Live->Frame;
    if (Frame.PublicIdentity.IsNone()) return false;
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) return false;
    auto& Resource = StationaryResources.FindOrAdd(Frame.PublicIdentity);
    if (!Resource.Mesh.IsValid()) {
        if (!Resource.Load) {
            if (Loads <= 0) return false;
            const auto Path = UAssetManager::Get().GetPrimaryAssetPath(Frame.Cover());
            if (!Path.IsValid()) return false;
            Resource.Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(Path);
            --Loads;
            return false;
        }
        if (Batches <= 0 || !Resource.Load->HasLoadCompleted()) return false;
        auto* Cover = Cast<UMythicEntityIdentityDefinition>(Resource.Load->GetLoadedAsset());
        if (!Cover || !Cover->StationaryMesh || Cover->StationaryMesh->IsCompiling()) return false;
        FStaticMeshInstanceVisualizationDesc Desc;
        auto& Part = Desc.Meshes.AddDefaulted_GetRef();
        Part.Mesh = Cover->StationaryMesh;
        Part.bCastShadows = true;
        Part.bRequiresExternalInstanceIDTracking = true;
        Resource.Mesh = Representation->FindOrAddStaticMeshDesc(Desc);
        --Batches;
        return false;
    }
    auto Infos = Representation->GetMutableInstancedStaticMeshInfos();
    const int32 Index = Resource.Mesh.ToIndex();
    if (!Infos.IsValidIndex(Index)) return false;
    auto* Range = Infos[Index].GetLODSignificanceRange(0.f);
    if (!Range) return false;
    Range->AddInstance(Candidate.Agent, Candidate.Transform);
    Stationary.Add(Candidate.Instance, {Candidate.Agent, Resource.Mesh});
    return true;
}

void UMythicMassHumanoidSubsystem::WithdrawStationary() {
    if (Stationary.IsEmpty()) return;
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) return;
    auto Infos = Representation->GetMutableInstancedStaticMeshInfos();
    for (auto It = Stationary.CreateIterator(); It; ++It) {
        if (Keep.Contains(It.Key())) continue;
        const int32 Index = It.Value().Mesh.ToIndex();
        if (Infos.IsValidIndex(Index)) Infos[Index].RemoveInstance(It.Value().Agent, 0.f);
        It.RemoveCurrent();
    }
}

const UMythicMassHumanoidSubsystem::FPartResource* UMythicMassHumanoidSubsystem::ResolvePart(
    const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Definition, int32& LoadBudget, int32& BatchBudget) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* ProviderRef = Settings.PartProviders.Find(Definition.Mesh);
    if (!ProviderRef || ProviderRef->IsNull() || !Definition.Socket.IsNone()) return nullptr;
    auto& Resource = Parts.FindOrAdd(Definition.Id);
    if (Resource.Mesh.IsValid()) return &Resource;
    if (Resource.Load && !Resource.Load->HasLoadCompleted() && !Resource.Load->WasCanceled()) return nullptr;

    auto* Mesh = Definition.Mesh.Get();
    auto* Provider = ProviderRef->Get();
    TArray<FSoftObjectPath> Assets{Definition.Mesh.ToSoftObjectPath(), ProviderRef->ToSoftObjectPath()};
    for (const auto& Binding : Definition.Materials) {
        TSoftObjectPtr<UMaterialInterface> Base = Binding.Material;
        if (Base.IsNull() && Mesh) {
            const int32 Slot = FindSlot(*Mesh, Binding.Slot);
            if (Slot == INDEX_NONE) return nullptr;
            Base = Mesh->GetMaterials()[Slot].MaterialInterface.Get();
        }
        if (Base.IsNull()) continue;
        Assets.AddUnique(Base.ToSoftObjectPath());
        if (!Binding.Channel.IsNone()) {
            const auto* Variant = Settings.PaletteMaterials.Find(Base);
            if (!Variant || Variant->IsNull()) return nullptr;
            Assets.AddUnique(Variant->ToSoftObjectPath());
        }
    }
    if (Assets.ContainsByPredicate([](const FSoftObjectPath& Path) { return !Path.ResolveObject(); })) {
        if (LoadBudget <= 0) return nullptr;
        const double Now = GetWorld()->GetTimeSeconds();
        if (Resource.Load && Now < Resource.RetryAfter) {
            TArray<FSoftObjectPath> Requested;
            Resource.Load->GetRequestedAssets(Requested);
            if (!Assets.ContainsByPredicate([&](const FSoftObjectPath& Path) { return !Requested.Contains(Path); })) return nullptr;
        }
        Resource.Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(Assets);
        Resource.RetryAfter = Now + 10.;
        --LoadBudget;
        return nullptr;
    }
    if (BatchBudget <= 0 || !Mesh || !Provider || Provider->IsCompiling() || !Provider->IsEnabled()
        || Provider->GetSkinnedAsset() != Mesh || Provider->GetNumLayers() < 3 || Provider->GetSequences().Num() < 4
        || Provider->GetBlendSpaces().IsEmpty() || !Mesh->GetResourceForRendering()
        || !Mesh->GetResourceForRendering()->HasUnifiedBoneMap()) return nullptr;
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation || !MythicMassPalette::GetSlotMasks(Catalog, Definition, Resource.SlotMasks)) return nullptr;

    FSkinnedMeshInstanceVisualizationDesc Desc;
    auto& Part = Desc.Meshes.AddDefaulted_GetRef();
    Part.Asset = Mesh;
    Part.TransformProvider = Provider;
    for (const auto& Slot : Mesh->GetMaterials()) Part.MaterialOverrides.Add(Slot.MaterialInterface);
    TSet<int32> Assigned;
    Resource.Materials.Reset();
    for (const auto& Binding : Definition.Materials) {
        const int32 Slot = FindSlot(*Mesh, Binding.Slot);
        if (Slot == INDEX_NONE) return nullptr;
        if (Assigned.Contains(Slot)) continue;
        Assigned.Add(Slot);
        auto* Base = Binding.Material.IsNull() ? Mesh->GetMaterials()[Slot].MaterialInterface.Get() : Binding.Material.Get();
        if (!Base) return nullptr;
        Part.MaterialOverrides[Slot] = Base;
        const uint16 Mask = Resource.SlotMasks.FindRef(Binding.Slot);
        if (!Mask) continue;
        const auto* Variant = Settings.PaletteMaterials.Find(TSoftObjectPtr<UMaterialInterface>(Base));
        auto* Parent = Variant ? Cast<UMaterialInstance>(Variant->Get()) : nullptr;
        if (!Parent || Parent->Parent != Base) return nullptr;
        auto* Material = UMaterialInstanceDynamic::Create(Parent, this);
        Material->SetScalarParameterValue(MythicMassPalette::SlotMaskParameter, Mask);
        Part.MaterialOverrides[Slot] = Material;
        Resource.Materials.Emplace(Material);
    }
    --BatchBudget;
    Resource.Mesh = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
    if (!Resource.Mesh.IsValid()) return nullptr;
    Resource.Provider = Provider;
    ++Stats.MaterialBatches;
    return &Resource;
}

void UMythicMassHumanoidSubsystem::QueueReplicatedBrace(const FMythicMassHumanoidSample& Sample) {
    if (!Visible.Contains(Sample.Instance)) return;
    const auto* Pending = PendingBraces.Find(Sample.Instance);
    if (Pending && Pending->ServerTime >= Sample.LastBraceServerTime) return;
    PendingBraces.Add(Sample.Instance, {Sample.Outfit.Incarnation, Sample.MotionEpoch, Sample.LastBraceServerTime});
}

void UMythicMassHumanoidSubsystem::QueueReplicatedRowEvents(const FMythicMassHumanoidSample& Sample) {
    if (!Visible.Contains(Sample.Instance) || Sample.RowEvents.Events.IsEmpty()) return;
    const uint32 LatestSequence = Sample.RowEvents.LatestSequence();
    const int32 MaxEvents = UMythicPopulationSettings::Get().RowEvents.MaxEventsPerRow;
    if (FPendingRowEvents* Existing = PendingRowEvents.Find(Sample.Instance);
        Existing && Existing->MotionEpoch == Sample.MotionEpoch && Existing->OutfitIncarnation == Sample.Outfit.Incarnation) {
        if (LatestSequence > Existing->Channel.LatestSequence()) {
            Existing->Channel.MergeFrom(Sample.RowEvents, MaxEvents);
        }
        return;
    }
    PendingRowEvents.Add(Sample.Instance, {Sample.Outfit.Incarnation, Sample.MotionEpoch, Sample.RowEvents});
}

bool UMythicMassHumanoidSubsystem::FCandidate::IsEngaged() const {
    return Live ? Live->Frame.Motion.bHasSlot : Sample && Sample->bEngaged;
}

void UMythicMassHumanoidSubsystem::Refresh(float) {
    if (!PendingBraces.IsEmpty() || !PendingRowEvents.IsEmpty()) {
        if (auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>()) {
            auto& Manager = Mass->GetMutableEntityManager();
            if (Manager.RequiresDeferredCommands()) return;
            for (const auto& [Instance, Cue] : PendingBraces) {
                const auto Entity = FindVisual(Instance);
                if (!Manager.IsEntityValid(Entity)) continue;
                auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
                if (Visual.MotionEpoch == Cue.MotionEpoch && Visual.OutfitIncarnation == Cue.OutfitIncarnation) {
                    auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity);
                    Motion.LastBraceServerTime = FMath::Max(Motion.LastBraceServerTime, Cue.ServerTime);
                }
            }
            const int32 MaxEvents = UMythicPopulationSettings::Get().RowEvents.MaxEventsPerRow;
            for (const auto& [Instance, Cue] : PendingRowEvents) {
                const auto Entity = FindVisual(Instance);
                if (!Manager.IsEntityValid(Entity)) continue;
                const auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
                if (Visual.MotionEpoch == Cue.MotionEpoch && Visual.OutfitIncarnation == Cue.OutfitIncarnation) {
                    auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity);
                    Motion.ReplicatedRowEvents.MergeFrom(Cue.Channel, MaxEvents);
                }
            }
        }
        PendingBraces.Reset();
        PendingRowEvents.Reset();
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextRefreshTime) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassHumanoids_Views);
    UWorld& World = *GetWorld();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto* Interest = World.GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    if (!Mass || !Registry || !Catalog || !Interest || Mass->GetEntityManager().RequiresDeferredCommands()) return;
    const auto& Settings = UMythicPopulationSettings::Get();
    const FMythicModularPresentationTuning& PresentationTuning = Settings.ModularPresentation;
    NextRefreshTime = Now + PresentationTuning.RefreshIntervalSeconds;
    auto& Manager = Mass->GetMutableEntityManager();
    if (const auto* Live = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        for (const auto& [Entity, View] : Live->GetViews()) {
            const auto& Frame = View.Frame;
            if (Frame.IsCreature() || Live->HasCorpse(Frame.Instance)
                || (!Visible.Contains(Frame.Instance) && !IsCellReady(World, Frame.Motion.Location))) continue;
            Candidates.Add(Frame.Instance, {Frame.Instance, nullptr, nullptr, &Frame.Outfit, View.Sample(Now), 0., nullptr, &View, Entity});
        }
    }
    const auto Policy = Settings.ModularView();
    const int32 Limit = Policy.Limit;
    const auto& Viewers = FMythicMassViewers::Read(World);
    const auto Cameras = Viewers.LocalEyes();
    for (const auto& Viewer : Viewers.All()) {
        if (!Viewer.bLocal || !Viewer.bTracksBody) continue;
        if (const auto* View = Interest->Views.FindRef(Viewer.Controller.Get()).Get()) {
            for (const auto& Row : View->GetVisible()) {
                if (Row.ReplacementInstance.IsValid()) {
                    Replacements.Add(Row.ReplacementInstance, &Row);
                    const auto* Replacement = Registry->ResolvePresentationComponent(Row.ReplacementInstance);
                    auto* Actor = Replacement ? Cast<AMythicNPCCharacter>(Replacement->GetOwner()) : nullptr;
                    auto* Renderer = Actor ? Actor->GetAmbientAppearanceRenderer() : nullptr;
                    if (Actor && !Actor->IsHidden() && Renderer && Renderer->IsVisualReady() && !Renderer->IsUsingFallback()) {
                        if (Visible.Contains(Row.Instance)) OnBodyAppearanceReady(*Actor, *Renderer);
                        continue;
                    }
                    if (const auto* NewVisual = Visible.Find(Row.ReplacementInstance);
                        NewVisual && Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(*NewVisual).bTracksReady) continue;
                }
                if (IsCellReady(World, Row.Location)) {
                    Candidates.Add(Row.Instance, {Row.Instance, nullptr, nullptr, &Row.Outfit,
                        FTransform(Row.Rotation, Row.Location, FVector(Row.Scale)), 0., &Row});
                }
            }
        }
    }
    for (const auto& Pair : Bodies) {
        auto* Body = Pair.Value.Get();
        if (!Body) continue;
        if (!CanReplace(*Body, Pair.Key)) {
            Candidates.Remove(Pair.Key);
            continue;
        }
        auto* Renderer = Body->GetAmbientAppearanceRenderer();
        if (!Renderer || !Renderer->IsVisualReady() || Renderer->IsUsingFallback()) continue;
        auto& Candidate = Candidates.FindOrAdd(Pair.Key);
        Candidate.Instance = Pair.Key;
        Candidate.Body = Body;
        Candidate.Renderer = Renderer;
        Candidate.Outfit = &Renderer->GetRenderedState();
        Candidate.Transform = Body->GetMesh()->GetComponentTransform();
    }
    for (const auto& [NewInstance, Previous] : Replacements) {
        if (!Visible.Contains(Previous->Instance)) continue;
        const auto* New = Candidates.Find(NewInstance);
        if (!New) continue;
        const auto NewEntity = Visible.FindRef(NewInstance);
        if (NewEntity.IsSet() && Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(NewEntity).bTracksReady) {
            Candidates.Remove(Previous->Instance);
            continue;
        }
        const bool bNear = Cameras.ContainsByPredicate([&](const FVector& Camera) {
            return FVector::DistSquared(Camera, New->Transform.GetLocation()) < Policy.ExitSquared;
        });
        if (!bNear && New->Sample && TransferGroundedVisual(Manager, Visible, *Previous, *New->Sample)) {
            Candidates.Remove(Previous->Instance);
        } else {
            // The previous draw owns the shared look until the surrounding pawn or its ready tracks take over.
            Candidates.Remove(NewInstance);
        }
    }
    Replacements.Reset();
    Sorted.Reserve(Candidates.Num());
    for (auto& Pair : Candidates) {
        auto& Candidate = Pair.Value;
        double Distance = TNumericLimits<double>::Max();
        for (const FVector& Camera : Cameras) Distance = FMath::Min(Distance, FVector::DistSquared(Camera, Candidate.Transform.GetLocation()));
        const float MinimumSquared = Policy.NearestSquared(Visible.Contains(Candidate.Instance));
        const bool bWaitingForPawn = !Candidate.Body && Candidate.Sample && (!Candidate.Sample->bEmbodied || (Candidate.Sample->bNeedsBody && Visible.Contains(Candidate.Instance)));
        const bool bStationary = Candidate.Live && Candidate.Live->Frame.IsStationary();
        if ((bStationary || !Candidate.Outfit->Parts.IsEmpty()) && Candidate.Outfit->Parts.Num() <= MythicAppearanceLimits::Parts
            && (Candidate.Live || bWaitingForPawn || Distance >= MinimumSquared) && Distance < Policy.MaxSquared
            && !(Candidate.Body && Candidate.Sample && Candidate.Sample->bNeedsBody)) {
            Candidate.Distance = Distance;
            Sorted.Add(&Candidate);
        } else if (Candidate.Body && Candidate.Renderer) {
            const auto* Existing = Visible.Find(Candidate.Instance);
            if (Existing) {
                auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(*Existing);
                if (Visual.bTracksReady && Visual.ReturnStart < 0. && Candidate.Renderer->SetMassPartsReplaced(true)) {
                    Visual.Body = Candidate.Body;
                    Visual.BodyInstance = Candidate.Instance;
                    Visual.Renderer = Candidate.Renderer;
                    Visual.bEmbodied = Visual.bReplacedParts = true;
                    Visual.ReturnStart = Now;
                    Candidate.Renderer->WakeMassParts();
                }
            }
        }
    }
    Sorted.Sort([](const FCandidate& A, const FCandidate& B) {
        return A.IsEngaged() != B.IsEngaged() ? A.IsEngaged() : A.Distance < B.Distance;
    });
    Keep.Reset();
    for (const auto& Pair : Visible) {
        const auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Pair.Value);
        if (Keep.Num() < Limit && Visual.ReturnStart >= 0. && Visual.bReplacedParts && Visual.Body.IsValid() && CanReplace(*Visual.Body, Visual.BodyInstance)
            && Now - Visual.ReturnStart < PresentationTuning.MaxBodyReturnSeconds) Keep.Add(Pair.Key);
    }
    int32 Loads = PresentationTuning.MaxPartLoadsPerRefresh;
    int32 Batches = PresentationTuning.MaxNewBatchesPerRefresh;
    const int32 Prefix = FMath::Min(Limit, Sorted.Num());
    const int32 Tail = Sorted.Num() - Prefix;
    const int32 Window = FMath::Min(Tail, PresentationTuning.MaxCandidateAttempts);
    const int32 Start = Tail ? CandidateCursor % Tail : 0;
    FMemMark Mark(FMemStack::Get());
    TArray<FPendingModularVisual, TMemStackAllocator<>> Pending;
    for (int32 Index = 0; Index < Sorted.Num() && Keep.Num() + Pending.Num() < Limit; ++Index) {
        const auto& Candidate = *Sorted[Index];
        const auto* Existing = Visible.Find(Candidate.Instance);
        if (Index >= Prefix && (Index - Prefix + Tail - Start) % Tail >= Window && !Existing && !Stationary.Contains(Candidate.Instance)) continue;
        if (Candidate.Live && Candidate.Live->Frame.IsStationary()) {
            if (ShowStationary(Candidate, Loads, Batches)) Keep.Add(Candidate.Instance);
            continue;
        }
        auto* Prior = Existing ? &Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(*Existing) : nullptr;
        if (Prior && Prior->ReturnStart >= 0.) continue;
        const uint32 Epoch = Candidate.Sample ? Candidate.Sample->MotionEpoch : 0;
        const float Speed = Candidate.Live ? Candidate.Live->Frame.Motion.Speed : Candidate.Sample ? Candidate.Sample->SpeedCmS : 0.f;
        const float Brace = Candidate.Sample ? Candidate.Sample->LastBraceServerTime : -1.f;
        if (Prior && Prior->OutfitIncarnation == Candidate.Outfit->Incarnation && Prior->Revision == Candidate.Outfit->Revision) {
            auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(*Existing);
            if (!Candidate.Body && Speed == 0.f && (Prior->Body.IsValid() || Motion.NetworkSpeed != 0.f || !Motion.NetworkTransform.Equals(Candidate.Transform))) {
                Motion.RestingTimeLeft = PresentationTuning.RefreshIntervalSeconds;
            }
            if (Prior->Body != Candidate.Body) RestoreBodyParts(*Prior);
            Prior->Body = Candidate.Body;
            Prior->BodyInstance = Candidate.Instance;
            Prior->bEmbodied = Candidate.Body != nullptr;
            Prior->Renderer = Candidate.Renderer;
            Motion.Agent = Candidate.Agent;
            Motion.NetworkTransform = Candidate.Transform;
            Motion.NetworkSpeed = Speed;
            Motion.LastBraceServerTime = Epoch == Prior->MotionEpoch ? FMath::Max(Motion.LastBraceServerTime, Brace) : Brace;
            if (Epoch && Prior->MotionEpoch != Epoch) {
                Motion.LastTransform = Candidate.Transform;
                Manager.GetFragmentDataChecked<FTransformFragment>(*Existing).SetTransform(Candidate.Transform);
                Manager.GetFragmentDataChecked<FSpringMovementRuntime>(*Existing) = {};
                Prior->bTracksReady = false;
                Prior->bPaletteSubmitted = false;
                Motion.bEntryOffsetCaptured = false;
                Motion.ReplicatedRowEvents.Reset();
                Motion.RowEventPlayback.Reset();
                Motion.ActiveBaseEventSequence = 0;
                Motion.ActiveManualLayerMask = 0;
                Motion.bWasRowEventBaseOverride = false;
            }
            if (Candidate.Sample) {
                Motion.ReplicatedRowEvents.MergeFrom(Candidate.Sample->RowEvents, Settings.RowEvents.MaxEventsPerRow);
            }
            Prior->MotionEpoch = Epoch;
            Keep.Add(Candidate.Instance);
            continue;
        }
        FMythicMassHumanoidVisual Next;
        TArray<const FMythicAppearancePart*, TInlineAllocator<MythicAppearanceLimits::Parts>> Definitions;
        for (const auto& Row : Candidate.Outfit->Parts) {
            const auto* Part = Catalog->FindPart(Row.Part);
            const auto* Resource = Part ? ResolvePart(*Catalog, *Part, Loads, Batches) : nullptr;
            if (!Resource) continue;
            const auto* Provider = Resource->Provider.Get();
            if (!Provider) break;
            auto* Idle = Provider->GetSequences()[0].Sequence.Get();
            auto* Gait = Provider->GetBlendSpaces()[0].BlendSpace.Get();
            if (!Idle || !Gait || (Next.Idle.IsValid() && (Idle != Next.Idle.Get() || Gait != Next.Gait.Get()))) break;
            Next.Idle = Idle;
            Next.Gait = Gait;
            Definitions.Add(Part);
            Next.Meshes.Add(Resource->Mesh);
        }
        if (Next.Meshes.Num() != Candidate.Outfit->Parts.Num()) continue;
        // A missing part keeps the complete outfit on its existing renderer. Wait for all
        // resources before encoding, since resolving another part can grow the resource map.
        Next.Palettes.Reserve(Definitions.Num());
        for (int32 PartIndex = 0; PartIndex < Definitions.Num(); ++PartIndex) {
            const auto& Part = *Definitions[PartIndex];
            const auto& Row = Candidate.Outfit->Parts[PartIndex];
            if (!MythicMassPalette::Encode(*Catalog, Part, Row, Parts.FindChecked(Part.Id).SlotMasks, EncodedPalette)) break;
            Next.Palettes.Emplace(EncodedPalette);
        }
        if (Next.Palettes.Num() != Next.Meshes.Num()) continue;
        Next.Body = Candidate.Body;
        Next.BodyInstance = Candidate.Instance;
        Next.bEmbodied = Candidate.Body != nullptr;
        Next.Renderer = Candidate.Renderer;
        Next.Revision = Candidate.Outfit->Revision;
        Next.Instance = Candidate.Instance;
        FMythicMassPresentationMotion Motion;
        Motion.Agent = Candidate.Agent;
        Motion.LastTransform = Candidate.Transform;
        Motion.NetworkTransform = Candidate.Transform;
        Next.OutfitIncarnation = Candidate.Outfit->Incarnation;
        Motion.NetworkSpeed = Speed;
        Motion.LastBraceServerTime = Brace;
        if (Candidate.Sample) {
            Motion.ReplicatedRowEvents = Candidate.Sample->RowEvents;
        }
        Next.MotionEpoch = Epoch;
        Motion.Phase = Candidate.Outfit->AmbientAnimationPhase / 256.f;
        if (Prior) {
            HideSubmittedParts(World, *Prior, *Existing);
            RestoreBodyParts(*Prior);
            *Prior = MoveTemp(Next);
            Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(*Existing) = MoveTemp(Motion);
            Manager.GetFragmentDataChecked<FTransformFragment>(*Existing).SetTransform(Candidate.Transform);
            Manager.GetFragmentDataChecked<FSpringMovementRuntime>(*Existing) = {};
            Keep.Add(Candidate.Instance);
        } else {
            Pending.Add({MoveTemp(Next), MoveTemp(Motion)});
        }
    }
    for (const auto Entity : CreateModularVisuals(Manager, Pending)) {
        if (!Manager.IsEntityValid(Entity)) continue;
        const auto& Instance = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity).Instance;
        Visible.Add(Instance, Entity);
        Keep.Add(Instance);
    }
    Sorted.Reset();
    Candidates.Reset();
    CandidateCursor = Tail ? (Start + Window) % Tail : 0;
    WithdrawStationary();
    for (auto It = Visible.CreateIterator(); It; ++It) {
        if (!Keep.Contains(It.Key())) {
            auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(It.Value());
            HideSubmittedParts(World, Visual, It.Value());
            RestoreBodyParts(Visual);
            Manager.DestroyEntity(It.Value());
            It.RemoveCurrent();
        }
    }
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) return;
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    TArray<FMythicMassHumanoidAck,TMemStackAllocator<>> Rendered;
    for (const auto& Viewer : Viewers.All()) {
        if (!Viewer.bLocal) continue;
        auto* View = Interest->Views.FindRef(Viewer.Controller.Get()).Get();
        if (!View) continue;
        Rendered.Reset(View->GetVisible().Num());
        for (const auto& Row : View->GetVisible()) {
            if (const auto* Entity = Visible.Find(Row.Instance)) {
                const auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(*Entity);
                const bool bAtRestingPose = Row.bEmbodied || Row.ReplacementInstance.IsValid() || (!Visual.bEmbodied && Visual.bTracksReady && !Visual.Meshes.IsEmpty()
                    && Infos.IsValidIndex(Visual.Meshes[0].ToIndex()) && HasGroundedDraw(Infos[Visual.Meshes[0].ToIndex()], *Entity, Row));
                if (bAtRestingPose && Visual.bTracksReady && (!Visual.bEmbodied || Visual.bReplacedParts) && Visual.MotionEpoch == Row.MotionEpoch
                    && Visual.OutfitIncarnation == Row.Outfit.Incarnation && Visual.Revision == Row.Outfit.Revision) {
                    Rendered.Add(FMythicMassHumanoidAck::FromSample(Row));
                }
            }
        }
        View->SubmitRendered(Rendered);
    }
}

UMythicMassHumanoidProcessor::UMythicMassHumanoidProcessor() : Query(*this) {
    ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);
    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Representation;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::CharacterTrajectoryGeneration);
    bRequiresGameThreadExecution = true;
}

void UMythicMassHumanoidProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
    Query.AddRequirement<FMythicMassHumanoidVisual>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FMythicMassPresentationMotion>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FSpringMovementRuntime>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FCharacterTrajectoryFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicMassHumanoidProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassHumanoids_Animation);
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    auto* Population = GetWorld()->GetSubsystem<UMythicMassHumanoidSubsystem>();
    if (!Representation || !Population) return;
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    FMythicMassPlaybackPass Playback(Infos.Num(), MythicMassPalette::NumFloats);
    const auto* VisComponent = Representation->GetVisualizationComponent();
    FMythicMassHumanoidStats Frame;
    const auto* GameState = GetWorld()->GetGameState();
    const auto* Live = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const double WorldTime = GetWorld()->GetTimeSeconds();
    const double ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : WorldTime;
    const FMythicMassRowEventTuning& RowEventTuning = UMythicPopulationSettings::Get().RowEvents;
    Frame.MaterialBatches = Population->Stats.MaterialBatches;
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        auto Visuals = Chunk.GetMutableFragmentView<FMythicMassHumanoidVisual>();
        auto Motions = Chunk.GetMutableFragmentView<FMythicMassPresentationMotion>();
        auto Transforms = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Desired = Chunk.GetMutableFragmentView<FMassDesiredMovementFragment>();
        const auto Springs = Chunk.GetFragmentView<FSpringMovementRuntime>();
        const auto Trajectories = Chunk.GetFragmentView<FCharacterTrajectoryFragment>();
        for (int32 Index = 0; Index < Visuals.Num(); ++Index) {
            auto& Visual = Visuals[Index];
            auto& Motion = Motions[Index];
            auto* Body = Visual.Body.Get();
            const auto* Row = Live && Motion.Agent.IsSet() ? Live->Find(Motion.Agent) : nullptr;
            if (Motion.Agent.IsSet() && (!Row || Row->Frame.Instance != Visual.Instance || Live->HasCorpse(Visual.Instance))) {
                HideSubmittedParts(Infos, Visual, Chunk.GetEntity(Index));
                Visual.bTracksReady = Visual.bPaletteSubmitted = false;
                RestoreBodyParts(Visual);
                continue;
            }
            auto* Renderer = Visual.Renderer.Get();
            if (Visual.bEmbodied && (!Body || !Renderer || !CanReplace(*Body, Visual.BodyInstance) || !Renderer->IsVisualReady()
                || Renderer->IsUsingFallback() || (Visual.BodyInstance == Visual.Instance &&
                    (Renderer->GetRenderedState().Revision != Visual.Revision || Renderer->GetRenderedState().Incarnation != Visual.OutfitIncarnation)))) {
                Visual.bTracksReady = false;
                Visual.bPaletteSubmitted = false;
                RestoreBodyParts(Visual);
                continue;
            }
            const bool bAllBuilt = !Visual.Meshes.ContainsByPredicate([&](auto H){
                return !Infos.IsValidIndex(H.ToIndex()) || !Infos[H.ToIndex()].IsValid();
            });
            if (!bAllBuilt) { Visual.bTracksReady = false; Visual.bPaletteSubmitted = false; RestoreBodyParts(Visual); continue; }
            const bool bReturning = Visual.ReturnStart >= 0.;
            if (bReturning && !Visual.bReplacedParts) continue;
            const FMythicModularPresentationTuning& PresentationTuning = UMythicPopulationSettings::Get().ModularPresentation;
            const bool bEntering = Body && Renderer && !Visual.bReplacedParts && !bReturning;
            auto* RichAnim = Body && (bEntering || bReturning) ? Body->GetMesh()->GetAnimInstance() : nullptr;
            auto* RichHead = Renderer && (bEntering || bReturning) ? Renderer->GetWorldPoseDriver() : nullptr;
            if (bEntering) {
                if (WorldTime < Motion.NextPoseCheck) continue;
                if (!RichAnim || !RichHead || !MythicMassGroundPose::Read(*RichAnim, *Visual.Idle, *Visual.Gait, Motion.EntryPose)) {
                    Motion.NextPoseCheck = WorldTime + PresentationTuning.RefreshIntervalSeconds;
                    Visual.bTracksReady = false;
                    Visual.bPaletteSubmitted = false;
                    continue;
                }
                Motion.HandoffTime = 0.f;
            }
            const auto Entity = Chunk.GetEntity(Index);
            const FMythicMassPlaybackPass::FKey PlaybackKey(Entity);
            auto ResolveTrack = [&](int32 Part) {
                const int32 Descriptor = Visual.Meshes[Part].ToIndex();
                return Playback.Resolve(Descriptor, Infos[Descriptor], PlaybackKey);
            };
            const auto FirstTrack = Visual.Meshes.IsEmpty() ? FMythicMassPlaybackPass::FTrack{} : ResolveTrack(0);
            if (bReturning && RichAnim && RichHead && !Motion.bReturnAligned && !Visual.Meshes.IsEmpty()) {
                FMythicMassGroundPose Native;
                if (ReadNativePose(FirstTrack, Visual, Native)) {
                    if (!Motion.bReturnSeeded) {
                        // The hidden driver froze its locomotion while replaced, so its clocks must take the native phase.
                        if (MythicMassGroundPose::ApplyToReturningBody(*RichAnim, *Visual.Idle, *Visual.Gait, Native)) {
                            Motion.ReturnRevision = RichHead->GetBoneTransformRevisionNumber();
                            Motion.bReturnSeeded = true;
                        }
                    } else if (Motion.ReturnRevision != RichHead->GetBoneTransformRevisionNumber()
                        && MythicMassGroundPose::Read(*RichAnim, *Visual.Idle, *Visual.Gait, Motion.EntryPose)) {
                        Motion.ReturnFromPose = Native;
                        Motion.ReturnFromZ = Motion.LastDrawOffsetZ;
                        Motion.HandoffTime = 0.f;
                        Motion.bReturnAligned = true;
                    }
                }
            }
            auto& Intent = Desired[Index];
            const auto& Spring = Springs[Index];
            FTransform Transform = Body ? Body->GetMesh()->GetComponentTransform() : Motion.NetworkTransform;
            if (Body) {
                Intent.DesiredVelocity = Body->GetVelocity();
            } else if (Row) {
                Transform = Motion.NetworkTransform = Row->Sample(WorldTime);
                Motion.NetworkSpeed = Row->Frame.Motion.Speed;
                Intent.DesiredVelocity = (Transform.GetLocation() - Motion.LastTransform.GetLocation())
                    / FMath::Max(Chunk.GetDeltaTimeSeconds(), UE_SMALL_NUMBER);
            } else if (Motion.NetworkSpeed == 0.f) {
                Transform = SettleAtSample(Motion.LastTransform, Motion.NetworkTransform, Chunk.GetDeltaTimeSeconds(), Motion.RestingTimeLeft);
                Intent.DesiredVelocity = FVector::ZeroVector;
            } else {
                const FVector Previous = Motion.LastTransform.GetLocation();
                const FVector ToGoal = Motion.NetworkTransform.GetLocation() - Previous;
                Intent.DesiredVelocity = (ToGoal / PresentationTuning.RefreshIntervalSeconds).GetClampedToMaxSize(FMath::Max(100.f, 2.f * Motion.NetworkSpeed));
                const FVector Step = Spring.CurrentPosition - Previous;
                const double Alpha = ToGoal.SizeSquared() > 1. ? FMath::Clamp(FVector::DotProduct(Step, ToGoal) / ToGoal.SizeSquared(), 0., 1.) : 1.;
                Transform.SetLocation(Previous + Alpha * ToGoal);
                Transform.SetRotation(Spring.CurrentFacing);
            }
            Intent.DesiredFacing = Body ? Transform.GetRotation() : Motion.NetworkTransform.GetRotation();
            Transforms[Index].SetTransform(Transform);
            float Speed = Body ? Body->GetVelocity().Size2D() : Motion.NetworkSpeed;
            const auto& Samples = Trajectories[Index].Trajectory.Samples;
            if (!Body && !Row && Samples.Num() >= 2) {
                const auto& Current = Samples.Last(1);
                const auto& Ahead = Samples.Last();
                const float Interval = Ahead.TimeInSeconds - Current.TimeInSeconds;
                if (Interval > UE_SMALL_NUMBER) {
                    // End the stride when the spring reaches the last authoritative ground sample.
                    Speed = FMath::Min(Speed, float(FVector::Dist2D(Current.Position, Ahead.Position) / Interval));
                }
            }
            const auto* Movement = Body ? Body->GetCharacterMovement() : nullptr;
            const bool bFalling = Movement && Movement->IsFalling();
            const float Delta = Chunk.GetDeltaTimeSeconds();
            const bool bLocalBrace = Movement && Movement->IsMovingOnGround() && (Motion.bWasFalling || FMythicMassHumanoidSample::IsHardStop(Motion.PreviousSpeed, Speed));
            AdvanceBrace(Motion, bLocalBrace, Delta, ServerTime);
            Motion.RowEventPlayback.Advance(Delta, RowEventTuning);
            Motion.RowEventPlayback.Ingest(Row ? Row->Frame.Events : Motion.ReplicatedRowEvents, ServerTime, RowEventTuning);
            const FMythicMassRowEventEval EventEval = FirstTrack.Player
                ? Motion.RowEventPlayback.Evaluate(FirstTrack.Player->GetNumLayers(), FirstTrack.Player->GetSequences(), RowEventTuning)
                : FMythicMassRowEventEval{};
            Motion.bWasFalling = bFalling;
            Motion.PreviousSpeed = Speed;
            const float BlendAlpha = FMath::Clamp(Motion.HandoffTime / PresentationTuning.PoseHandoffSeconds, 0.f, 1.f);
            const bool bCrossing = bEntering || Motion.bReturnAligned || Motion.HandoffTime < PresentationTuning.PoseHandoffSeconds;
            const bool bSeek = (bEntering || Motion.bReturnAligned) && !EventEval.bOverrideBaseLayer;
            const float TargetGaitWeight = (!EventEval.bSuppressLocomotion && Speed > UE_SMALL_NUMBER) ? 1.f : 0.f;
            float GaitWeight = Motion.bReturnAligned ? FMath::Lerp(Motion.ReturnFromPose.GaitWeight, Motion.EntryPose.GaitWeight, BlendAlpha)
                : (bCrossing ? FMath::Lerp(Motion.EntryPose.GaitWeight, TargetGaitWeight, BlendAlpha) : TargetGaitWeight);
            if (EventEval.bSuppressLocomotion) {
                GaitWeight = 0.f;
            }
            const bool bMoving = GaitWeight > ZERO_ANIMWEIGHT_THRESH;
            const bool bBracing = Motion.BraceTime < PresentationTuning.BraceLengthSeconds;
            FMassRepresentationAnimationFragment Animation;
            Animation.AnimData.SequenceIndex = EventEval.bOverrideBaseLayer ? EventEval.BaseSequenceIndex : 0;
            Animation.AnimData.Position = EventEval.bOverrideBaseLayer ? EventEval.BasePosition : Motion.Phase;
            Animation.AnimData.PlayRate = EventEval.BasePlayRate;
            Animation.AnimData.BlendTime = EventEval.bOverrideBaseLayer ? 0.f : PresentationTuning.LocomotionBlendSeconds;
            Animation.AnimData.LoopMode = EventEval.bOverrideBaseLayer
                ? EAnimSequenceTrackLoopMode::Clamp : EAnimSequenceTrackLoopMode::Loop;
            FMassRepresentationAnimationBlendSpaceLayersFragment Locomotion;
            if (bMoving) {
                auto& Layer = Locomotion.BlendSpaceLayers.AddDefaulted_GetRef();
                Layer.LayerIndex = 1;
                Layer.Data.BlendSpaceIndex = 0;
                const float FastestSample = Visual.Gait->GetBlendParameter(0).Max;
                Layer.Data.BlendPosition = FVector2f(FMath::Min(Speed, FastestSample), 0.f);
                Layer.Data.Position = Motion.Phase;
                Layer.Data.PlayRate = FastestSample > 0.f ? FMath::Max(Speed / FastestSample, 1.f) : 1.f;
                Layer.Data.BlendTime = PresentationTuning.LocomotionBlendSeconds;
            }
            if (bCrossing && bMoving) {
                auto& Data = Locomotion.BlendSpaceLayers[0].Data;
                Data.BlendPosition = Motion.bReturnAligned ? Motion.EntryPose.BlendInput
                    : FMath::Lerp(Motion.EntryPose.BlendInput, Data.BlendPosition, BlendAlpha);
                Data.PlayRate = Motion.bReturnAligned ? Motion.EntryPose.GaitRate : FMath::Lerp(Motion.EntryPose.GaitRate, Data.PlayRate, BlendAlpha);
            }
            if (bSeek) {
                auto CrossingPhase = [&](float From, float To, float Length, float Rate) {
                    if (!Motion.bReturnAligned) return To;
                    const float Difference = FMath::UnwindDegrees((To - From) * 360.f) / 360.f;
                    return MythicMassGroundPose::Phase(From + BlendAlpha * Difference + Motion.HandoffTime * Rate / FMath::Max(Length, UE_SMALL_NUMBER), 1.f);
                };
                const float IdleLength = Visual.Idle->GetPlayLength();
                Animation.AnimData.Position = IdleLength * CrossingPhase(Motion.ReturnFromPose.IdlePhase, Motion.EntryPose.IdlePhase, IdleLength, 1.f);
                Animation.AnimData.BlendTime = 0.f;
                if (bMoving) {
                    auto& Data = Locomotion.BlendSpaceLayers[0].Data;
                    const float Cycle = MythicMassGroundPose::CycleLength(*Visual.Gait, Data.BlendPosition);
                    Data.Position = Cycle * CrossingPhase(Motion.ReturnFromPose.GaitPhase, Motion.EntryPose.GaitPhase, Cycle, Data.PlayRate);
                    Data.BlendTime = 0.f;
                }
                if (RichHead && bEntering && !Motion.bEntryOffsetCaptured) {
                    Motion.HandoffOffsetZ = 0.f;
                    Motion.bEntryOffsetCaptured = MythicMassPelvis::SampleOffset(*RichHead, *Visual.Idle, *Visual.Gait, Motion.EntryPose.BlendInput, Motion.EntryPose.IdlePhase,
                        Motion.EntryPose.GaitPhase, Motion.EntryPose.GaitWeight, Transform, Motion.HandoffOffsetZ);
                }
            }
            FMassRepresentationAnimationManualLayersFragment Gesture;
            uint8 NextManualLayerMask = 0;
            for (const FMythicMassRowEventEval::FLayer& LayerEval : EventEval.ManualLayers) {
                auto& Layer = Gesture.ManualLayers.AddDefaulted_GetRef();
                Layer.LayerIndex = LayerEval.LayerIndex;
                Layer.Data.SequenceIndex = LayerEval.SequenceIndex;
                Layer.Data.Position = LayerEval.Position;
                Layer.Data.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
                if (LayerEval.LayerIndex >= 0 && LayerEval.LayerIndex < 8) {
                    NextManualLayerMask |= static_cast<uint8>(1u << LayerEval.LayerIndex);
                }
            }
            const bool bUseBraceLayer = bBracing && !EventEval.bOverrideBaseLayer && !EventEval.ClaimsLayer(2);
            if (bUseBraceLayer) {
                auto& Layer = Gesture.ManualLayers.AddDefaulted_GetRef();
                Layer.LayerIndex = 2;
                Layer.Data.SequenceIndex = 3;
                Layer.Data.Position = Motion.BraceTime;
                NextManualLayerMask |= static_cast<uint8>(1u << 2);
            }
            const bool bNeedsAutoPlaySwitch = bSeek
                || (EventEval.bOverrideBaseLayer != Motion.bWasRowEventBaseOverride)
                || (EventEval.bOverrideBaseLayer && EventEval.BaseEventSequence != Motion.ActiveBaseEventSequence);
            bool bAppliedAutoPlay = true;
            const bool bWasVisible = Visual.bTracksReady;
            bool bAllReady = Visual.bPaletteSubmitted;
            for (int32 PartIndex = 0; PartIndex < Visual.Meshes.Num(); ++PartIndex) {
                const auto Binding = PartIndex == 0 ? FirstTrack : ResolveTrack(PartIndex);
                if (Binding.bDrawable) {
                    auto* Player = Binding.Player;
                    const int32 Track = Binding.Index;
                    const int32 Base = Player->GetSequenceIndex(Track, 0);
                    const bool bReady = Player->GetSequences().IsValidIndex(Base) && Player->GetSequences()[Base].Sequence.Get() != nullptr;
                    bAllReady &= bReady;
                    Frame.ReadyPartTracks += bReady;
                    if (bNeedsAutoPlaySwitch) {
                        const bool bSet = Player->SetAutoPlayData(Track, 0, Animation.AnimData);
                        bAllReady &= bSet;
                        bAppliedAutoPlay &= bSet;
                    }
                    if (bSeek && bMoving) {
                        bAllReady &= Player->SetBlendSpaceData(Track, 1, Locomotion.BlendSpaceLayers[0].Data);
                    }
                    if (EventEval.bSuppressLocomotion) {
                        if (!FMath::IsNearlyZero(Player->GetLayerWeight(Track, 1), .002f)) {
                            Player->SetLayerWeight(Track, 1, 0.f);
                        }
                    } else if (bMoving && !FMath::IsNearlyEqual(Player->GetLayerWeight(Track, 1), GaitWeight, .002f)) {
                        Player->SetLayerWeight(Track, 1, GaitWeight);
                    }
                    if (bMoving && !bSeek && Player->GetBlendSpaceIndex(Track, 1) == 0) {
                        const float Rate = Locomotion.BlendSpaceLayers[0].Data.PlayRate;
                        if (!FMath::IsNearlyEqual(Player->GetPlayRate(Track, 1), Rate, .002f)) Player->SetPlayRate(Track, 1, Rate);
                    }
                    for (const FMythicMassRowEventEval::FLayer& LayerEval : EventEval.ManualLayers) {
                        if (LayerEval.LayerIndex < Player->GetNumLayers()) {
                            Player->SetLayerWeight(Track, LayerEval.LayerIndex, LayerEval.Weight);
                        }
                    }
                    if (bUseBraceLayer) {
                        const float Weight = FMath::Min(1.f, (PresentationTuning.BraceLengthSeconds - Motion.BraceTime) / FMath::Max(PresentationTuning.BraceBlendOutSeconds, UE_SMALL_NUMBER));
                        Player->SetLayerWeight(Track, 2, Weight);
                    }
                    const uint8 StaleLayers = static_cast<uint8>(Motion.ActiveManualLayerMask & ~NextManualLayerMask);
                    for (int32 LayerBit = 1; LayerBit < 8; ++LayerBit) {
                        if ((StaleLayers & (1u << LayerBit)) != 0 && LayerBit < Player->GetNumLayers()) {
                            Player->SetLayerWeight(Track, LayerBit, 0.f);
                        }
                    }
                } else {
                    bAllReady = bAppliedAutoPlay = false;
                }
            }
            if (bAppliedAutoPlay && !Visual.Meshes.IsEmpty()) {
                Motion.bWasRowEventBaseOverride = EventEval.bOverrideBaseLayer;
                Motion.ActiveBaseEventSequence = EventEval.bOverrideBaseLayer ? EventEval.BaseEventSequence : 0;
            }
            Motion.ActiveManualLayerMask = NextManualLayerMask;
            Visual.bPaletteSubmitted = true;
            const auto* Resolved = bAllReady && VisComponent ? VisComponent->FindResolvedAnimState(Entity) : nullptr;
            Visual.bTracksReady = Resolved && Resolved->AnimSequence.IsValid();
            float DrawOffsetZ = (1.f - BlendAlpha) * Motion.HandoffOffsetZ;
            if (Motion.bReturnAligned && RichHead && Visual.bTracksReady && !Visual.Meshes.IsEmpty()) {
                const uint32 Revision = RichHead->GetBoneTransformRevisionNumber();
                if (Revision != Motion.ReturnRevision) {
                    FMythicMassGroundPose Native;
                    if (ReadNativePose(FirstTrack, Visual, Native)
                        && MythicMassPelvis::SampleOffset(*RichHead, *Visual.Idle, *Visual.Gait, Native.BlendInput, Native.IdlePhase,
                            Native.GaitPhase, Native.GaitWeight, Transform, Motion.HandoffOffsetZ)) Motion.ReturnRevision = Revision;
                }
                if (AdvanceReturnHeight(Motion, BlendAlpha, Speed, Delta, Revision == Motion.ReturnRevision, DrawOffsetZ)) {
                    for (const auto& Mesh : Visual.Meshes) {
                        auto& Info = Infos[Mesh.ToIndex()];
                        MythicMassVisualHandoff::HidePrimitive(Info, Entity);
                        Info.RemoveInstance(Entity, 0.f);
                    }
                    Visual.bTracksReady = Visual.bPaletteSubmitted = false;
                    RestoreBodyParts(Visual);
                    continue;
                }
            }
            FTransform DrawTransform = Transform;
            DrawTransform.AddToTranslation(FVector(0., 0., DrawOffsetZ));
            FTransform PreviousDraw = Motion.LastTransform;
            PreviousDraw.AddToTranslation(FVector(0., 0., Motion.LastDrawOffsetZ));
            if (Renderer && Visual.bTracksReady) Visual.bTracksReady = Visual.bReplacedParts = Renderer->SetMassPartsReplaced(true);
            else RestoreBodyParts(Visual);
            MythicMassVisualHandoff::SetDrawVisibility(Visual.bTracksReady, bWasVisible, DrawTransform, PreviousDraw);
            for (int32 PartIndex = 0; PartIndex < Visual.Meshes.Num(); ++PartIndex) {
                auto& Info = Infos[Visual.Meshes[PartIndex].ToIndex()];
                UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(Entity, Info, DrawTransform, PreviousDraw, 0.f);
                Info.AddBatchedCustomData(Visual.Palettes[PartIndex], 0.f);
                UMassConsumeInstancedSkinnedMeshAnimationProcessor::UpdateMeshAnimation(Entity, Info, Animation, &Locomotion, &Gesture, 0.f);
            }
            Motion.LastTransform = Transform;
            Motion.LastDrawOffsetZ = DrawOffsetZ;
            if (!bEntering || Visual.bReplacedParts) Motion.HandoffTime += Delta;
            ++Frame.Instances;
            Frame.ReplacedBodies += Visual.bReplacedParts;
            Frame.PartInstances += Visual.Meshes.Num();
            Frame.Moving += bMoving;
            Frame.Bracing += bBracing;
            Frame.ActiveRowEvents += !Motion.RowEventPlayback.Active.IsEmpty();
        }
    });
    Frame.ActiveMaterialBatches = Playback.ActiveBatches;
    Population->Stats = Frame;
    TRACE_COUNTER_SET(MythicMassPartRequests, Playback.Requests);
    TRACE_COUNTER_SET(MythicMassPartResolves, Playback.ResolvedBatches);
    TRACE_COUNTER_SET(MythicMassPeople, Frame.Instances);
    TRACE_COUNTER_SET(MythicMassParts, Frame.PartInstances);
    TRACE_COUNTER_SET(MythicMassReplacedPeople, Frame.ReplacedBodies);
    TRACE_COUNTER_SET(MythicMassBatches, Frame.MaterialBatches);
    TRACE_COUNTER_SET(MythicMassActiveBatches, Frame.ActiveMaterialBatches);
    TRACE_COUNTER_SET(MythicMassReadyParts, Frame.ReadyPartTracks);
    TRACE_COUNTER_SET(MythicMassCustomFloats, Frame.PartInstances * MythicMassPalette::NumFloats);
    TRACE_COUNTER_SET(MythicMassMoving, Frame.Moving);
    TRACE_COUNTER_SET(MythicMassBracing, Frame.Bracing);
    TRACE_COUNTER_SET(MythicMassRowEventLayers, Frame.ActiveRowEvents);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReplicatedContactTest, "Mythic.Mass.Humanoids.ReplicatedContactBeforeViewRefresh",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReplicatedContactTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    auto* Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    auto* Presentation = UWorld::GetSubsystem<UMythicMassHumanoidSubsystem>(World);
    auto* Registry = UWorld::GetSubsystem<UMythicEntityPresentationRegistry>(World);
    if (!Mass || !Presentation || !Registry) return false;

    FMythicMassHumanoidArray Array;
    Array.Presentation = Presentation;
    auto& Row = Array.Items.AddDefaulted_GetRef();
    Row.Instance = Registry->AllocateAuthorityInstance(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid()));
    Row.MotionEpoch = 1;
    Row.Outfit.Incarnation = FGuid::NewGuid();
    auto& Manager = Mass->GetMutableEntityManager();
    FPendingModularVisual Pending;
    Pending.Motion.NetworkTransform = FTransform::Identity;
    const auto Created = CreateModularVisuals(Manager, MakeArrayView(&Pending, 1));
    if (!TestTrue(TEXT("Modular visual spawned"), Created.Num() == 1 && Manager.IsEntityValid(Created[0]))) return false;
    const auto Entity = Created[0];
    auto& Visual = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
    auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity);
    Visual.Instance = Row.Instance;
    Visual.MotionEpoch = Row.MotionEpoch;
    Visual.OutfitIncarnation = Row.Outfit.Incarnation;
    Presentation->Visible.Add(Row.Instance, Entity);
    ON_SCOPE_EXIT { Presentation->Visible.Remove(Row.Instance); Manager.DestroyEntity(Entity); };
    const float RefreshInterval = UMythicPopulationSettings::Get().ModularPresentation.RefreshIntervalSeconds;
    Presentation->NextRefreshTime = World->GetTimeSeconds() + RefreshInterval;

    constexpr float Contact = 167.90935f;
    Row.PostReplicatedAdd(Array);
    Row.LastBraceServerTime = Contact;
    Row.PostReplicatedChange(Array);
    Presentation->Refresh(0.f);
    AdvanceBrace(Motion, false, .016f, Contact + .212);
    TestNearlyEqual(TEXT("Replicated contact reaches the current track at source age before the next selection pass"),
        Motion.BraceTime, .292f, .001f);
    Row.PostReplicatedChange(Array);
    TestTrue(TEXT("A repeated movement update does not queue the same contact again"), Presentation->PendingBraces.IsEmpty());

    Row.MotionEpoch++;
    Row.LastBraceServerTime = Contact + 1.f;
    Row.PostReplicatedChange(Array);
    Presentation->Refresh(0.f);
    TestEqual(TEXT("A different movement epoch cannot play a gesture on the previous draw"), Motion.LastBraceServerTime, Contact);

    FMythicMassHumanoidSample Late;
    Late.Instance = Row.Instance;
    Late.MotionEpoch = Visual.MotionEpoch;
    Late.Outfit.Incarnation = Visual.OutfitIncarnation;
    Late.LastBraceServerTime = Contact + 2.f;
    Late.PostReplicatedAdd(Array);
    Presentation->Refresh(0.f);
    AdvanceBrace(Motion, false, 2.f, Contact + 2.6);
    TestTrue(TEXT("An old contact on a newly received row does not restart the expired animation"),
        Motion.ConsumedBraceServerTime == Late.LastBraceServerTime && Motion.BraceTime > .45f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNativeGroundMotionTest, "Mythic.Mass.Humanoids.StockMotionAndGroundReturn",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNativeGroundMotionTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    auto* Mass = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
    if (!Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const FTransform Start(FRotator(8, 170, 4), FVector(-19242.5,-33511.4,-13770.9), FVector(1.1));
    FPendingModularVisual Pending;
    Pending.Motion.NetworkTransform = Start;
    const auto Created = CreateModularVisuals(Manager, MakeArrayView(&Pending, 1));
    if (!TestTrue(TEXT("Modular visual spawned"), Created.Num() == 1 && Manager.IsEntityValid(Created[0]))) return false;
    const auto Entity = Created[0];
    auto& Intent = Manager.GetFragmentDataChecked<FMassDesiredMovementFragment>(Entity);
    Intent.DesiredVelocity = FVector(100,0,-100);
    auto* Movement = NewObject<USpringUpdateProcessor>(World);
    auto* Prediction = NewObject<USpringMovementToCharacterTrajectoryProcessor>(World);
    for (UMassProcessor* Processor : {static_cast<UMassProcessor*>(Movement), static_cast<UMassProcessor*>(Prediction)}) {
        Processor->CallInitialize(World, Manager.AsShared());
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .05f);
        UE::Mass::Executor::Run(*Processor, Context);
    }
    const auto& Spring = Manager.GetFragmentDataChecked<FSpringMovementRuntime>(Entity);
    TestTrue(TEXT("The installed Mass spring processed the actual presentation archetype in all three axes"),
        Spring.CurrentPosition.X > Start.GetLocation().X && Spring.CurrentPosition.Z < Start.GetLocation().Z);
    const auto& Samples = Manager.GetFragmentDataChecked<FCharacterTrajectoryFragment>(Entity).Trajectory.Samples;
    TestTrue(TEXT("The installed Mass trajectory predicted travel on the same native fragment"),
        Samples.Num() >= 3 && Samples.Last().Position.X > Samples.Last(1).Position.X);
    FTransform Draw = Start;
    const float RefreshInterval = UMythicPopulationSettings::Get().ModularPresentation.RefreshIntervalSeconds;
    float Remaining = RefreshInterval;
    const FTransform Ascending(FRotator(-4,179,-3), Start.GetLocation() + FVector(0,0,50), FVector(1.15));
    Draw = SettleAtSample(Draw, Ascending, .03f, Remaining);
    const FTransform Ground(FRotator(-12,-170,7), FVector(-19242.5,-33511.4,-13860.5), FVector(.98,1.03,1.));
    Remaining = RefreshInterval;
    for (const float Delta : {.013f,.020f,.045f,.012f,.090f,.080f}) {
        const FTransform Last = Draw;
        Draw = SettleAtSample(Last, Ground, Delta, Remaining);
        TestTrue(TEXT("The delayed landing reverses smoothly without retaining the old upward velocity"),
            Draw.GetLocation().Z <= Last.GetLocation().Z && Draw.GetLocation().Z >= Ground.GetLocation().Z);
        TestTrue(TEXT("The shortest rotation converges through wrapped yaw and nonzero pitch/roll"),
            Draw.GetRotation().AngularDistance(Ground.GetRotation()) <= Last.GetRotation().AngularDistance(Ground.GetRotation()) + 1.e-6);
    }
    TestTrue(TEXT("Position, orientation and nonuniform scale settle exactly in one sample interval"), Remaining == 0.f && Draw.Equals(Ground));
    auto* Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Registry) return false;
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    FMythicMassHumanoidSample Old, New;
    Old.Instance = Registry->AllocateAuthorityInstance(Id);
    Old.ReplacementInstance = New.Instance = Registry->AllocateAuthorityInstance(Id);
    Old.Outfit.Incarnation = FGuid::NewGuid();
    New.Outfit.Incarnation = FGuid::NewGuid();
    New.bEmbodied = true;
    New.MotionEpoch = 12;
    TMap<FMythicEntityPresentationInstance,FMassEntityHandle> Visible;
    Visible.Add(Old.Instance, Entity);
    auto& Resident = Manager.GetFragmentDataChecked<FMythicMassHumanoidVisual>(Entity);
    Resident.Instance = Old.Instance;
    Resident.OutfitIncarnation = Old.Outfit.Incarnation;
    auto& Motion = Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity);
    Motion.Phase = .32f;
    TestFalse(TEXT("A warming outfit cannot grant its tracks to a replacement"), TransferGroundedVisual(Manager, Visible, Old, New));
    Resident.bTracksReady = true;
    New.Outfit.Frame = TEXT("DifferentFrame");
    TestFalse(TEXT("An incompatible new outfit cannot claim the visible predecessor"), TransferGroundedVisual(Manager, Visible, Old, New));
    New.Outfit.Frame = Old.Outfit.Frame;
    TestTrue(TEXT("A ready matching outfit keeps the same native entity across the two public generations"),
        TransferGroundedVisual(Manager, Visible, Old, New) && Visible.Num() == 1 && !Visible.Contains(Old.Instance)
        && Visible.FindRef(New.Instance) == Entity && Resident.bTracksReady && Resident.MotionEpoch == New.MotionEpoch && Motion.Phase == .32f);
    // A bubble can retire its agent after selection but before the next animation pass.
    Motion.Agent = Manager.ReserveEntity();
    Manager.ReleaseReservedEntity(Motion.Agent);
    auto* Animation = NewObject<UMythicMassHumanoidProcessor>(World);
    Animation->CallInitialize(World, Manager.AsShared());
    UE::Mass::FProcessingContext Context(Manager.AsShared(), 1.f / 60.f);
    UE::Mass::Executor::Run(*Animation, Context);
    TestFalse(TEXT("A retired agent cannot keep its previous draw ready"), Resident.bTracksReady);
    Manager.DestroyEntity(Entity);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassVisualOwnershipTest, "Mythic.Mass.Humanoids.VisualOwnership",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassVisualOwnershipTest::RunTest(const FString&) {
    const FTransform Source(FRotator(0, 20, 0), FVector(200, 100, -750), FVector(1.2));
    FTransform Previous(FVector(192, 96, -750));
    FTransform Draw = Source;
    MythicMassVisualHandoff::SetDrawVisibility(false, false, Draw, Previous);
    TestTrue(TEXT("Track allocation has no visible geometry or velocity"), Draw.GetScale3D().IsZero() && Previous.Equals(Draw));
    Draw = Source;
    MythicMassVisualHandoff::SetDrawVisibility(true, false, Draw, Previous);
    TestTrue(TEXT("A complete outfit appears at its authored scale without velocity from the pending draw"), Draw.Equals(Source) && Previous.Equals(Draw));
    MythicMassVisualHandoff::SetDrawVisibility(false, true, Draw, Previous);
    TestTrue(TEXT("Returning to the body collapses both native transforms in place"), Draw.GetScale3D().IsZero() && Draw.GetLocation().Equals(Source.GetLocation()) && Previous.Equals(Draw));
    Draw = Source;
    MythicMassVisualHandoff::SetDrawVisibility(true, false, Draw, Previous);
    TestTrue(TEXT("A camera reversal restores a fresh whole-body draw"), Previous.Equals(Source));
    FMythicMassPresentationMotion Motion;
    Motion.LastBraceServerTime = 101.41869f;
    AdvanceBrace(Motion, false, .016f, 101.52);
    TestNearlyEqual(TEXT("A native outfit on a still-relevant pawn uses actual authority landing age"), Motion.BraceTime, .18131f, .001f);
    AdvanceBrace(Motion, true, .016f, 101.53);
    TestNearlyEqual(TEXT("A newer local hard stop takes priority"), Motion.BraceTime, .08f);
    AdvanceBrace(Motion, false, .1f, 101.54);
    TestNearlyEqual(TEXT("A previously consumed timestamp cannot restart the gesture"), Motion.BraceTime, .18f);
    Motion.LastBraceServerTime = 102.f;
    AdvanceBrace(Motion, false, 1.f, 103.);
    TestTrue(TEXT("A stale network landing on an ordinary dormant row does not play"), Motion.BraceTime > .45f);
    Motion.LastDrawOffsetZ = Motion.ReturnFromZ = -4.f;
    Motion.HandoffOffsetZ = -20.9f;
    float DrawZ = 0.f;
    for (int32 Frame = 0; Frame < 5; ++Frame) {
        TestFalse(TEXT("The last native frame has to match before changing owner"), AdvanceReturnHeight(Motion, 1.f, 230.f, 1.f/60.f, true, DrawZ));
        TestTrue(TEXT("Downhill correction is bounded each rendered frame"), FMath::Abs(DrawZ - Motion.LastDrawOffsetZ) <= 230.f/60.f + UE_KINDA_SMALL_NUMBER);
        Motion.LastDrawOffsetZ = DrawZ;
    }
    Motion.HandoffOffsetZ = -18.3f;
    TestTrue(TEXT("Fresh evaluated ground height can reveal after a normal stride step"), AdvanceReturnHeight(Motion, 1.f, 230.f, 1.f/60.f, true, DrawZ));
    TestFalse(TEXT("An unverified pose revision cannot release the body"), AdvanceReturnHeight(Motion, 1.f, 230.f, 1.f/60.f, false, DrawZ));
    return true;
}
#endif
