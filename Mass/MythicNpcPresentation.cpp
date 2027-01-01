#include "Mass/MythicNpcPresentation.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendSpace.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcTemplates.h"
#include "MassCommandBuffer.h"
#include "MassCommonTypes.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassSimulationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "SkeletalRenderPublic.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseFallSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

TRACE_DECLARE_INT_COUNTER(MythicMassPartRequests, TEXT("Mythic/NpcPresentation/PlaybackRequests"));
TRACE_DECLARE_INT_COUNTER(MythicMassPartResolves, TEXT("Mythic/NpcPresentation/ResolvedDescriptors"));
TRACE_DECLARE_INT_COUNTER(MythicMassBodyCount, TEXT("Mythic/NpcPresentation/SubmittedInstances"));
TRACE_DECLARE_INT_COUNTER(MythicMassOutsideView, TEXT("Mythic/NpcPresentation/OutsideView"));
TRACE_DECLARE_INT_COUNTER(MythicMassParts, TEXT("Mythic/NpcPresentation/SubmittedParts"));
TRACE_DECLARE_INT_COUNTER(MythicMassReadyInstances, TEXT("Mythic/NpcPresentation/ReadyInstances"));
TRACE_DECLARE_INT_COUNTER(MythicMassBatches, TEXT("Mythic/NpcPresentation/MaterialBatches"));
TRACE_DECLARE_INT_COUNTER(MythicMassActiveBatches, TEXT("Mythic/NpcPresentation/ActiveMaterialBatches"));
TRACE_DECLARE_INT_COUNTER(MythicMassReadyParts, TEXT("Mythic/NpcPresentation/ReadyTracks"));
TRACE_DECLARE_INT_COUNTER(MythicMassCustomFloats, TEXT("Mythic/NpcPresentation/SubmittedCustomFloats"));
TRACE_DECLARE_INT_COUNTER(MythicMassMoving, TEXT("Mythic/NpcPresentation/LocomotionBlends"));
TRACE_DECLARE_INT_COUNTER(MythicMassRowEventLayers, TEXT("Mythic/NpcPresentation/RowEventLayers"));

namespace {
struct FPendingVisual {
    FMythicNpcVisual Visual;
    FMythicMassPresentationMotion Motion;
};

TArray<FMassEntityHandle> CreateVisuals(FMassEntityManager& Manager, TArrayView<FPendingVisual> Pending) {
    return MythicNpcSpawner::CreateEntities(Manager, EMythicNpcTemplate::Visual, Pending.Num(),
        [&](TConstArrayView<FMassEntityHandle> Entities) {
            for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                const auto Entity = Entities[Index];
                auto& Row = Pending[Index];
                Manager.GetFragmentDataChecked<FMythicNpcVisual>(Entity) = MoveTemp(Row.Visual);
                Manager.GetFragmentDataChecked<FMythicMassPresentationMotion>(Entity) = MoveTemp(Row.Motion);
            }
        });
}

bool IsLoadedAt(UWorld& World, const FMythicNpcFrame& Frame) {
    if (auto* Partition = World.GetSubsystem<UWorldPartitionSubsystem>(); Partition && World.GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Frame.Motion.Location);
        Source.bUseGridLoadingRange = false;
        Source.Radius = Frame.ContactRadius;
        return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

bool HidePrimitive(FMassInstancedSkinnedMeshInfo& Info, FMassEntityHandle Entity) {
    const auto* Range = Info.GetLODSignificanceRange(0.f);
    if (!Range || !Range->InstancedSkinnedMeshSharedDataPtr) return false;
    bool bUpdateQueued = false;
    for (const auto& Key : Range->SkinnedMeshComponentRefs) {
        auto* Shared = Range->InstancedSkinnedMeshSharedDataPtr->GetAndMarkDirty(Key);
        auto* Component = Shared ? Shared->GetMutableInstancedSkinnedMeshComponent() : nullptr;
        bUpdateQueued |= Shared && Shared->GetEntitiesRequiringUpdate().Contains(Entity);
        const auto* Id = Shared ? Shared->GetEntityToPrimitiveIdMap().Find(Entity) : nullptr;
        FTransform Current;
        if (Id && Component && Component->GetInstanceTransform(*Id, Current)) {
            Current.SetScale3D(FVector::ZeroVector);
            Component->SetInstanceTransforms(*Id, Current, Current);
        }
    }
    return bUpdateQueued;
}

int32 FindSlot(const USkeletalMesh& Mesh, FName Name) {
    return Mesh.GetMaterials().IndexOfByPredicate([Name](const FSkeletalMaterial& Slot) { return Slot.MaterialSlotName == Name; });
}

}

void MythicNpcPlayback::SetDrawVisibility(bool bVisible, bool bWasVisible, FTransform& Current, FTransform& Previous) {
    if (!bVisible) Current.SetScale3D(FVector::ZeroVector);
    if (!bVisible || !bWasVisible) Previous = Current;
}

bool MythicNpcPlayback::ConfigureGait(const UAnimSequenceTransformProviderData& Provider, FMythicNpcGait& Gait) {
    if (!Provider.IsEnabled() || Provider.GetSequences().IsEmpty() || Provider.GetBlendSpaces().IsEmpty()) return false;
    const auto* Space = Provider.GetBlendSpaces()[0].BlendSpace.Get();
    if (!Space) return false;
    const auto& Layers = Provider.GetLayers();
    const auto IsAdditive = [](const auto& Entry) { return Entry.Sequence && Entry.Sequence->IsValidAdditive(); };
    const int32 LongLegs = Provider.GetSequences().IndexOfByPredicate(IsAdditive);
    const int32 ShortLegs = Provider.GetSequences().FindLastByPredicate(IsAdditive);
    for (int32 Index = 1; Index < Layers.Num(); ++Index) {
        const auto& Layer = Layers[Index];
        if (Layer.BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Additive
            && !Layer.BoneMaskProfileName.IsNone() && LongLegs != ShortLegs) {
            Gait.BodyLayer = Index;
            Gait.LongLegsSequence = LongLegs;
            Gait.ShortLegsSequence = ShortLegs;
            Gait.BodyLength = Provider.GetSequencePlayLength(LongLegs);
        }
        if (Layer.BlendMode != EAnimSequenceTransformProviderLayerBlendMode::Override
            || !Layer.BoneMaskProfileName.IsNone() || Layer.Weight != 1.f) continue;
        if (Gait.Layer != INDEX_NONE) return false;
        Gait.Layer = Index;
    }
    Gait.Sequences = Provider.GetSequences().Num();
    Gait.IdleLength = Provider.GetSequencePlayLength(0);
    // Several speeds can share a sequence. The blend samples own their rates.
    for (const FBlendSample& Sample : Space->GetBlendSamples()) {
        const float Speed = Sample.SampleValue.X;
        if (Speed <= 0.f || !Sample.Animation || Sample.RateScale <= 0.f) continue;
        const float Duration = Sample.Animation->GetPlayLength() / Sample.RateScale;
        if (Gait.WalkInput == 0.f || Speed < Gait.WalkInput) {
            Gait.WalkInput = Speed;
            Gait.WalkLength = Duration;
        }
        if (Speed > Gait.RunInput) {
            Gait.RunInput = Speed;
            Gait.RunLength = Duration;
        }
    }
    return Gait.Layer != INDEX_NONE && Gait.IdleLength > 0.f && Gait.RunInput > Gait.WalkInput
        && Gait.WalkLength > 0.f && Gait.RunLength > 0.f;
}

bool FMythicNpcVisual::NeedsTracks(TConstArrayView<FMythicMassViewer> Viewers, const FMythicNpcFrame& Frame,
    const UMythicPopulationSettings& Settings) const {
    const float Lead = Settings.PreparationLookaheadSeconds + (bSubmitted ? Settings.Presentation.RefreshIntervalSeconds : 0.f);
    for (const auto& Viewer : Viewers) {
        if (Viewer.bLocal && Frame.Intersects(Viewer, Lead)) return true;
    }
    return false;
}

bool FMythicNpcVisual::Matches(const FMythicNpcFrame& Frame) const {
    return Instance == Frame.Instance && Kind == Frame.KindId && Coat == Frame.Coat && Rig == Frame.Rig
        && OutfitIncarnation == Frame.Outfit.Incarnation && Revision == Frame.Outfit.Revision;
}

bool UMythicNpcPresentationSubsystem::FCandidate::operator<(const FCandidate& Other) const {
    const auto& A = View->Frame;
    const auto& B = Other.View->Frame;
    if (A.Motion.bHasSlot != B.Motion.bHasSlot) return A.Motion.bHasSlot;
    if (DistanceSquared != Other.DistanceSquared) return DistanceSquared < Other.DistanceSquared;
    return GetTypeHash(A.Instance) < GetTypeHash(B.Instance);
}

bool UMythicNpcPresentationSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UMythicNpcPresentationSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() != NM_DedicatedServer) {
        if (auto* Simulation = InWorld.GetSubsystem<UMassSimulationSubsystem>()) {
            Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &ThisClass::Refresh);
        }
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::FinishWithdrawals);
    }
}

void UMythicNpcPresentationSubsystem::OnWorldEndPlay(UWorld& World) {
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    if (auto* Simulation = World.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
    }
    Keep.Reset();
    WithdrawStationary();
    if (auto* Mass = World.GetSubsystem<UMassEntitySubsystem>(); Mass && !Visible.IsEmpty()) {
        auto& Manager = Mass->GetMutableEntityManager();
        if (auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>()) {
            auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
            for (const auto& Pair : Visible) {
                if (Manager.IsEntityValid(Pair.Value)) {
                    Withdraw(Infos, Pair.Value, Manager.GetFragmentDataChecked<FMythicNpcVisual>(Pair.Value));
                    Manager.Defer().DestroyEntity(Pair.Value);
                }
            }
        }
    }
    Visible.Reset();
    PendingWithdrawals.Reset();
    Riding.Reset();
    Super::OnWorldEndPlay(World);
}

void UMythicNpcPresentationSubsystem::Deinitialize() {
    Parts.Reset();
    Meshes.Reset();
    Loads.Reset();
    StationaryResources.Reset();
    Super::Deinitialize();
}

bool UMythicNpcPresentationSubsystem::IsDrawn(const FMythicEntityPresentationInstance& Instance) const {
    if (Stationary.Contains(Instance)) return true;
    const auto* Entity = Visible.Find(Instance);
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Entity) return false;
    const auto& Manager = Mass->GetEntityManager();
    return Manager.IsEntityActive(*Entity) && Manager.GetFragmentDataChecked<FMythicNpcVisual>(*Entity).bNativeVisible;
}

void UMythicNpcPresentationSubsystem::BeginRide(FMythicEntityPresentationInstance Instance, const AActor& Seat) {
    Riding.Add(Instance, &Seat);
    Hide(Instance);
}

void UMythicNpcPresentationSubsystem::EndRide(FMythicEntityPresentationInstance Instance, const AActor& Seat) {
    // A remount can reach a remote viewer before the old seat closes.
    const auto* Occupant = Riding.Find(Instance);
    if (Occupant && Occupant->Get(true) == &Seat) Riding.Remove(Instance);
}

void UMythicNpcPresentationSubsystem::Hide(const FMythicEntityPresentationInstance& Instance) {
    const auto* Entity = Visible.Find(Instance);
    if (!Entity) return;
    auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Mass || !Representation) return;
    auto& Manager = Mass->GetMutableEntityManager();
    if (!Manager.IsEntityActive(*Entity)) return;
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    Withdraw(Infos, *Entity, Manager.GetFragmentDataChecked<FMythicNpcVisual>(*Entity));
}

void UMythicNpcPresentationSubsystem::Withdraw(FMassInstancedSkinnedMeshInfoArrayView& Infos,
    FMassEntityHandle Entity, FMythicNpcVisual& Visual) {
    if (!Visual.bSubmitted) return;
    for (const auto Mesh : Visual.Meshes) {
        if (!Infos.IsValidIndex(Mesh.ToIndex())) continue;
        auto& Info = Infos[Mesh.ToIndex()];
        if (!Info.IsValid()) continue;
        if (HidePrimitive(Info, Entity)) PendingWithdrawals.FindOrAdd(Entity).AddUnique(Mesh);
        Info.RemoveInstance(Entity, 0.f);
    }
    Visual.bSubmitted = Visual.bNativeVisible = false;
}

void UMythicNpcPresentationSubsystem::FinishWithdrawals(UWorld* World, ELevelTick, float) {
    if (World != GetWorld() || PendingWithdrawals.IsEmpty()) return;
    if (auto* Representation = World->GetSubsystem<UMassRepresentationSubsystem>()) {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        // A seat or corpse can take over between submission and the PostPhysics flush.
        for (const auto& [Entity, Removed] : PendingWithdrawals) {
            for (const auto Mesh : Removed) {
                if (!Infos.IsValidIndex(Mesh.ToIndex())) continue;
                auto& Info = Infos[Mesh.ToIndex()];
                if (!Info.IsValid()) continue;
                HidePrimitive(Info, Entity);
                Info.RemoveInstance(Entity, 0.f);
            }
        }
    }
    PendingWithdrawals.Reset();
}

FSoftObjectPath UMythicNpcPresentationSubsystem::FindStationarySource(const FMythicNpcFrame& Frame) {
    if (const auto* Crop = Frame.Crop ? USeedFragment::FindCrop(Frame.Crop->Seed) : nullptr) {
        return Crop->FindMesh(Frame.Crop->Stage, Frame.Crop->bWithered).ToSoftObjectPath();
    }
    return Frame.PublicIdentity.IsNone() ? FSoftObjectPath() : UAssetManager::Get().GetPrimaryAssetPath(Frame.Cover());
}

bool UMythicNpcPresentationSubsystem::ShowStationary(const FCandidate& Candidate, FStreamBudget& Budget) {
    const auto& Frame = Candidate.View->Frame;
    const auto Source = FindStationarySource(Frame);
    if (!Source.IsValid()) return false;
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    if (!Representation) return false;
    auto& Resource = StationaryResources.FindOrAdd(Source);
    if (!Resource.Mesh.IsValid()) {
        if (Resource.Load.IsPending()) return false;
        const auto& Handle = Resource.Load.Handle;
        auto* Loaded = Handle && !Handle->WasCanceled() ? Handle->GetLoadedAsset() : nullptr;
        if (!Loaded) {
            Resource.Load.Request(GetWorld()->GetTimeSeconds(), Budget.Loads, {&Source, 1});
            return false;
        }
        const auto* Cover = Cast<UMythicEntityIdentityDefinition>(Loaded);
        auto* Mesh = Cover ? Cover->StationaryMesh.Get() : Cast<UStaticMesh>(Loaded);
        if (Budget.Batches <= 0 || !Mesh || Mesh->IsCompiling()) return false;
        FStaticMeshInstanceVisualizationDesc Desc;
        auto& Part = Desc.Meshes.AddDefaulted_GetRef();
        Part.Mesh = Mesh;
        Part.bCastShadows = true;
        Part.bRequiresExternalInstanceIDTracking = true;
        Resource.Mesh = Representation->FindOrAddStaticMeshDesc(Desc);
        --Budget.Batches;
        return false;
    }
    auto Infos = Representation->GetMutableInstancedStaticMeshInfos();
    const int32 Index = Resource.Mesh.ToIndex();
    if (!Infos.IsValidIndex(Index)) return false;
    auto* Range = Infos[Index].GetLODSignificanceRange(0.f);
    if (!Range) return false;
    auto Pose = Frame.Pose();
    // A crop stands on the soil, which is where players aim.
    if (Frame.Crop) Pose.AddToTranslation(FVector::UpVector * Frame.AnchorHeight);
    if (const auto* Old = Stationary.Find(Frame.Instance); Old && Infos.IsValidIndex(Old->Mesh.ToIndex())) {
        Infos[Old->Mesh.ToIndex()].RemoveInstance(Old->Agent, 0.f);
    }
    Range->AddInstance(Candidate.Agent, Pose);
    Stationary.Add(Frame.Instance, {Candidate.Agent, Resource.Mesh, Source});
    return true;
}

void UMythicNpcPresentationSubsystem::WithdrawStationary() {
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

bool UMythicNpcPresentationSubsystem::FAssetLoad::IsPending() const {
    return Handle && !Handle->WasCanceled() && !Handle->HasLoadCompleted();
}

void UMythicNpcPresentationSubsystem::FAssetLoad::Request(double Now, int32& Remaining, TConstArrayView<FSoftObjectPath> Paths) {
    if (Remaining <= 0 || IsPending()) return;
    if (Now < RetryAfter) {
        if (!Handle || Handle->WasCanceled()) return;
        // Loading a mesh can reveal more materials. Only those new paths bypass the retry delay.
        TArray<FSoftObjectPath> Requested;
        Handle->GetRequestedAssets(Requested);
        if (!Paths.ContainsByPredicate([&](const FSoftObjectPath& Path) { return !Requested.Contains(Path); })) return;
    }
    --Remaining;
    RetryAfter = Now + UMythicPopulationSettings::Get().Presentation.ProviderRetrySeconds;
    Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
}

const UMythicNpcPresentationSubsystem::FMeshResource* UMythicNpcPresentationSubsystem::ResolveMesh(
    FMythicKindId Kind, uint8 Coat, FStreamBudget& Budget) {
    const TPair<FMythicKindId, uint8> Key(Kind, Coat);
    if (const auto* Cached = Meshes.Find(Key)) return Cached;
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    const auto* Soft = Kinds.FindProvider(Kind, Coat);
    if (!Soft) return nullptr;
    if (!Soft->IsValid()) {
        const auto Path = Soft->ToSoftObjectPath();
        Loads.FindOrAdd(Path).Request(GetWorld()->GetTimeSeconds(), Budget.Loads, {&Path, 1});
    }
    auto* Provider = Soft->Get();
    if (Budget.Batches <= 0 || !Provider || Provider->IsCompiling() || !Provider->GetSkinnedAsset()) return nullptr;
    const auto* RenderData = Provider->GetSkinnedAsset()->GetResourceForRendering();
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    FMeshResource Resource;
    if (!RenderData || !RenderData->HasUnifiedBoneMap() || !Representation || !MythicNpcPlayback::ConfigureGait(*Provider, Resource.Gait)) return nullptr;

    FSkinnedMeshInstanceVisualizationDesc Desc;
    auto& Mesh = Desc.Meshes.AddDefaulted_GetRef();
    Mesh.Asset = Provider->GetSkinnedAsset();
    Mesh.TransformProvider = Provider;
    if (Coat) {
        const auto* Profile = Kinds.FindPresentation(Kind);
        const auto* Materials = Profile ? Profile->Variation.FindCoat(Coat) : nullptr;
        if (!Materials) return nullptr;
        Mesh.MaterialOverrides = Materials->Materials;
    }
    --Budget.Batches;
    Resource.Mesh = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
    if (!Resource.Mesh.IsValid()) return nullptr;
    ++Stats.MaterialBatches;
    return &Meshes.Add(Key, Resource);
}

const UMythicNpcPresentationSubsystem::FPartResource* UMythicNpcPresentationSubsystem::ResolvePart(
    const UMythicAppearanceCatalog& Catalog, const FMythicAppearancePart& Definition, FStreamBudget& Budget) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* ProviderRef = Settings.PartProviders.Find(Definition.Mesh);
    if (!ProviderRef || ProviderRef->IsNull() || !Definition.Socket.IsNone()) return nullptr;
    auto& Resource = Parts.FindOrAdd(Definition.Id);
    if (Resource.Mesh.IsValid()) return &Resource;
    if (Resource.Load.IsPending()) return nullptr;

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
        Resource.Load.Request(GetWorld()->GetTimeSeconds(), Budget.Loads, Assets);
        return nullptr;
    }
    if (Budget.Batches <= 0 || !Mesh || !Provider || Provider->IsCompiling() || Provider->GetSkinnedAsset() != Mesh
        || !Mesh->GetResourceForRendering() || !Mesh->GetResourceForRendering()->HasUnifiedBoneMap()) return nullptr;
    FMythicNpcGait Gait;
    if (!MythicNpcPlayback::ConfigureGait(*Provider, Gait)) return nullptr;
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
        Settings.BaseCloth.Apply(*Material, Definition.Id, Binding.Slot);
        Part.MaterialOverrides[Slot] = Material;
        Resource.Materials.Emplace(Material);
    }
    if (const auto* Shape = UMythicBodyShapeData::Find(Mesh)) {
        for (auto& Override : Part.MaterialOverrides) {
            auto* Material = Cast<UMaterialInstanceDynamic>(Override);
            if (!Material && Override) {
                Material = UMaterialInstanceDynamic::Create(Override, this);
                Override = Material;
                Resource.Materials.Emplace(Material);
            }
            if (Material) Shape->Bind(*Material);
        }
    }
    --Budget.Batches;
    Resource.Mesh = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
    if (!Resource.Mesh.IsValid()) return nullptr;
    Resource.Provider = Provider;
    Resource.Gait = Gait;
    ++Stats.MaterialBatches;
    return &Resource;
}

bool UMythicNpcPresentationSubsystem::ResolveAppearance(const FMythicNpcFrame& Frame, FMythicNpcVisual& Visual, FStreamBudget& Budget) {
    Visual.Kind = Frame.KindId;
    Visual.Coat = Frame.Coat;
    Visual.Rig = Frame.Rig;
    Visual.Instance = Frame.Instance;
    Visual.Revision = Frame.Outfit.Revision;
    Visual.OutfitIncarnation = Frame.Outfit.Incarnation;
    if (Frame.Rig == EMythicNpcRig::SingleMesh) {
        const auto* Resource = ResolveMesh(Visual.Kind, Visual.Coat, Budget);
        if (!Resource) return false;
        Visual.Gait = Resource->Gait;
        Visual.Meshes.Add(Resource->Mesh);
        return true;
    }

    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& Outfit = Frame.Outfit.Parts;
    if (!Catalog || Outfit.IsEmpty() || Outfit.Num() > MythicAppearanceLimits::Parts) return false;
    const UAnimSequence* Idle = nullptr;
    const UBlendSpace* Gait = nullptr;
    TArray<const FMythicAppearancePart*, TInlineAllocator<MythicAppearanceLimits::Parts>> Definitions;
    for (const auto& Row : Outfit) {
        const auto* Part = Catalog->FindPart(Row.Part);
        if (!Part) return false;
        const auto* Resource = ResolvePart(*Catalog, *Part, Budget);
        if (!Resource) continue;
        const auto* Provider = Resource->Provider.Get();
        if (!Provider) return false;
        if (Definitions.IsEmpty()) {
            Idle = Provider->GetSequences()[0].Sequence.Get();
            Gait = Provider->GetBlendSpaces()[0].BlendSpace.Get();
            Visual.Gait = Resource->Gait;
            Visual.ArmClearance = Settings.Presentation.ArmClearanceFor(Part->Frame, Settings.BodyShapes.ArmWeight(Frame.Outfit.Body));
        }
        if (!Idle || Idle != Provider->GetSequences()[0].Sequence.Get() || Gait != Provider->GetBlendSpaces()[0].BlendSpace.Get()
            || !Visual.Gait.SharesLayers(Resource->Gait)) return false;
        Definitions.Add(Part);
        Visual.Meshes.Add(Resource->Mesh);
    }
    // Finish resolving all parts before reading slot masks. The resource map can grow during resolution.
    if (Definitions.Num() != Outfit.Num()) return false;
    TArray<const USkinnedAsset*, TInlineAllocator<MythicAppearanceLimits::Parts>> Worn;
    for (const auto* Part : Definitions) Worn.Add(Part->Mesh.Get());
    Visual.Palettes.Reserve(Definitions.Num());
    for (int32 Index = 0; Index < Definitions.Num(); ++Index) {
        const auto& Part = *Definitions[Index];
        if (!MythicMassPalette::Encode(*Catalog, Part, Outfit[Index], Frame.Outfit.Body, Parts.FindChecked(Part.Id).SlotMasks, EncodedPalette)) return false;
        if (const auto* Shape = UMythicBodyShapeData::Find(Worn[Index])) {
            Shape->Encode(Frame.Outfit.Body, Shape->FindCovers(Worn), MakeArrayView(EncodedPalette).RightChop(MythicMassPalette::BodyOffset));
        }
        Visual.Palettes.Emplace(EncodedPalette);
    }
    return true;
}

void UMythicNpcPresentationSubsystem::Refresh(float) {
    UWorld& World = *GetWorld();
    const double Now = World.GetTimeSeconds();
    if (Now < NextRefreshTime) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPresentation_Views);
    const auto& Settings = UMythicPopulationSettings::Get();
    NextRefreshTime = Now + Settings.Presentation.RefreshIntervalSeconds;
    if (!FApp::CanEverRender() || !IsGPUSkinSceneExtensionEnabled() || World.GetFeatureLevel() < ERHIFeatureLevel::SM5) return;

    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    const auto* Live = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Falls = World.GetSubsystem<UMythicCorpseFallSubsystem>();
    if (!Mass || !Live || !Representation || Mass->GetEntityManager().RequiresDeferredCommands()) return;
    auto& Manager = Mass->GetMutableEntityManager();
    const auto& Viewers = FMythicMassViewers::Read(World);
    const double MaxSquared = FMath::Square(Settings.MaxDistance);
    Pending.Reset();
    Keep.Reset();
    for (const auto& [Agent, View] : Live->GetViews()) {
        const auto& Frame = View.Frame;
        if (Falls && Falls->IsShown(Frame.Instance)) continue;
        const double Distance = Viewers.LocalEyeDistanceSquared(Frame.Motion.Location);
        if (Distance > MaxSquared) continue;
        if (Frame.IsStationary()) {
            if (const auto* Existing = Stationary.Find(Frame.Instance)) {
                const auto Source = FindStationarySource(Frame);
                // A crop stays as it was until the mesh of its next stage has loaded.
                if (Existing->Agent == Agent && (Existing->Source == Source || Frame.Crop)) Keep.Add(Frame.Instance);
                if (Existing->Agent != Agent || Existing->Source == Source) continue;
            }
        } else if (const auto* Entity = Visible.Find(Frame.Instance); Entity && Manager.IsEntityActive(*Entity)) {
            // Keep a complete outfit while its replacement streams.
            auto& Visual = Manager.GetFragmentDataChecked<FMythicNpcVisual>(*Entity);
            Keep.Add(Frame.Instance);
            Visual.Agent = Agent;
            if (Visual.Matches(Frame)) continue;
        }
        Pending.Add({Agent, &View, Distance});
    }
    FStreamBudget Budget{Settings.Presentation.MaxLoadsPerRefresh, Settings.Presentation.MaxNewBatchesPerRefresh};
    FMemMark Mark(FMemStack::Get());
    TArray<FPendingVisual, TMemStackAllocator<>> Ready;
    Pending.Sort();
    const double PoseTime = UMythicClockSubsystem::Now(World);
    for (const auto& Candidate : Pending) {
        const auto& Frame = Candidate.View->Frame;
        if (!IsLoadedAt(World, Frame)) continue;
        if (Frame.IsStationary()) {
            if (ShowStationary(Candidate, Budget)) Keep.Add(Frame.Instance);
            continue;
        }
        FPendingVisual Next;
        if (!ResolveAppearance(Frame, Next.Visual, Budget)) continue;
        Next.Visual.Agent = Candidate.Agent;
        Next.Motion.LastTransform = Candidate.View->Sample(PoseTime);
        Next.Motion.Phase = Frame.Phase / (float(MAX_uint8) + 1.f);
        Ready.Add(MoveTemp(Next));
    }
    Pending.Reset();
    WithdrawStationary();

    // Resolution can register descriptors and invalidate the representation arrays.
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    const auto Release = [&](FMassEntityHandle Entity) {
        if (!Manager.IsEntityValid(Entity)) return;
        Withdraw(Infos, Entity, Manager.GetFragmentDataChecked<FMythicNpcVisual>(Entity));
        Manager.DestroyEntity(Entity);
    };
    if (!Ready.IsEmpty()) {
        for (const auto Entity : CreateVisuals(Manager, Ready)) {
            const auto Instance = Manager.GetFragmentDataChecked<FMythicNpcVisual>(Entity).Instance;
            if (const auto* Old = Visible.Find(Instance)) Release(*Old);
            Visible.Add(Instance, Entity);
            Keep.Add(Instance);
        }
    }
    for (auto It = Visible.CreateIterator(); It; ++It) {
        if (Keep.Contains(It.Key())) continue;
        Release(It.Value());
        It.RemoveCurrent();
    }
    if (Visible.IsEmpty()) {
        const int32 Batches = Stats.MaterialBatches;
        Stats = {};
        Stats.MaterialBatches = Batches;
    }
}

MythicNpcPlayback::FAnimation::FAnimation(const FMythicMassRowEventEval& InEvents, const FMythicNpcFrame& Frame, const FMythicNpcGait& InGait,
    FMythicArmWeights ArmClearance, FMythicMassPresentationMotion& Motion, const FMythicNpcPresentationTuning& Tuning, float Delta)
    : Events(InEvents), Gait(InGait) {
    auto& Base = Animation.AnimData;
    const int32 Pose = Frame.bSeated && Tuning.SeatedSequence < Gait.Sequences ? Tuning.SeatedSequence : 0;
    Base.SequenceIndex = Events.bOverrideBaseLayer ? Events.BaseSequenceIndex : Pose;
    Base.Position = Events.bOverrideBaseLayer ? Events.BasePosition : Motion.Phase * Gait.IdleLength;
    Base.PlayRate = Events.BasePlayRate;
    Base.BlendTime = Events.bOverrideBaseLayer ? 0.f : Tuning.LocomotionBlendSeconds;
    Base.LoopMode = Events.bOverrideBaseLayer ? EAnimSequenceTrackLoopMode::Clamp : EAnimSequenceTrackLoopMode::Loop;
    for (const auto& Event : Events.ManualLayers) {
        auto& Layer = Gestures.ManualLayers.AddDefaulted_GetRef();
        Layer.LayerIndex = Event.LayerIndex;
        Layer.Data.SequenceIndex = Event.SequenceIndex;
        Layer.Data.Position = Event.Position;
        Layer.Data.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
    }

    const float Speed = Frame.Motion.Speed;
    const float Walk = Frame.Walk;
    const float Run = Frame.Run;
    const float WalkBlend = FMath::SmoothStep(Walk * Tuning.WalkStart, Walk * Tuning.WalkFull, Speed);
    const float RunBlend = FMath::SmoothStep(Walk, FMath::Lerp(Walk, Run, Tuning.RunFull), Speed);
    Motion.WalkWeight = FMath::FInterpTo(Motion.WalkWeight, WalkBlend, Delta, Tuning.WalkResponse);
    Motion.RunWeight = FMath::FInterpTo(Motion.RunWeight, RunBlend, Delta, Tuning.RunResponse);
    const float MovingWeight = FMath::Lerp(Motion.WalkWeight, 1.f, Motion.RunWeight);
    const float ArmTarget = Events.ArmClearance * FMath::Lerp(ArmClearance.Standing, ArmClearance.Moving, Events.bSuppressLocomotion ? 1.f : MovingWeight);
    Motion.ArmWeight = FMath::FInterpTo(Motion.ArmWeight.Get(ArmTarget), ArmTarget, Delta, Tuning.ArmResponse);
    ArmWeight = *Motion.ArmWeight;
    const FMythicBodyLayer Body(Frame.Outfit.Body.Legs, ArmWeight);
    // Tracks store half floats. Round here so a settled weight compares equal and uploads nothing.
    BodyWeight = FFloat16(Body.Weight).GetFloat();
    BodyPose.SequenceIndex = Body.bShortLegs ? Gait.ShortLegsSequence : Gait.LongLegsSequence;
    BodyPose.Position = Gait.BodyLength * Body.Progress;
    BodyPose.PlayRate = 0.f;
    BodyPose.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
    if (Frame.bSeated || Events.bSuppressLocomotion || Events.ClaimsLayer(Gait.Layer)) return;

    GaitWeight = MovingWeight;
    if (GaitWeight <= ZERO_ANIMWEIGHT_THRESH) return;
    const float RunShare = Motion.RunWeight / GaitWeight;
    const float Cycle = FMath::Lerp(Gait.WalkLength, Gait.RunLength, RunShare);
    const bool bRunLeads = Motion.RunWeight > GaitWeight - Motion.RunWeight;
    const float LeaderSpeed = bRunLeads ? Run : Walk;
    const float LeaderPeriod = bRunLeads ? Gait.RunLength : Gait.WalkLength;
    auto& Layer = Locomotion.BlendSpaceLayers.AddDefaulted_GetRef();
    Layer.LayerIndex = Gait.Layer;
    Layer.Data.BlendSpaceIndex = 0;
    Layer.Data.BlendPosition = FVector2f(FMath::Lerp(Gait.WalkInput, Gait.RunInput, RunShare), 0.f);
    Layer.Data.Position = Motion.Phase * Cycle;
    Layer.Data.PlayRate = LeaderSpeed > 0.f ? Speed * Cycle / (LeaderSpeed * LeaderPeriod) : 0.f;
    Layer.Data.BlendTime = Tuning.LocomotionBlendSeconds;
}

bool MythicNpcPlayback::FAnimation::Apply(const FMythicMassPlaybackPass::FTrack& Binding, uint32 PreviousBase) const {
    if (!Binding.bDrawable) return false;
    auto& Player = *Binding.Player;
    const int32 Track = Binding.Index;
    const auto& Base = Animation.AnimData;
    // Mass changes sequences and blend positions. A second hit can restart the very same sequence.
    if (Events.BaseEventSequence != PreviousBase && Player.GetSequenceIndex(Track, 0) == Base.SequenceIndex) {
        if (!Player.SetAutoPlayData(Track, 0, Base)) return false;
    }
    if (!FMath::IsNearlyEqual(Player.GetPlayRate(Track, 0), Base.PlayRate)) Player.SetPlayRate(Track, 0, Base.PlayRate);
    for (const auto& Layer : Locomotion.BlendSpaceLayers) {
        if (Player.GetBlendSpaceIndex(Track, Layer.LayerIndex) != Layer.Data.BlendSpaceIndex) {
            if (!Player.SetBlendSpaceData(Track, Layer.LayerIndex, Layer.Data)) return false;
        } else if (!FMath::IsNearlyEqual(Player.GetPlayRate(Track, Layer.LayerIndex), Layer.Data.PlayRate)) {
            Player.SetPlayRate(Track, Layer.LayerIndex, Layer.Data.PlayRate);
        }
        if (!FMath::IsNearlyEqual(Player.GetLayerWeight(Track, Layer.LayerIndex), GaitWeight)) {
            Player.SetLayerWeight(Track, Layer.LayerIndex, GaitWeight);
        }
    }
    for (const auto& Event : Events.ManualLayers) {
        Player.SetLayerWeight(Track, Event.LayerIndex, Event.Weight);
    }
    return ApplyBody(Binding);
}

bool MythicNpcPlayback::FAnimation::ApplyBody(const FMythicMassPlaybackPass::FTrack& Binding) const {
    if (Gait.BodyLayer == INDEX_NONE) return true;
    auto& Player = *Binding.Player;
    const int32 Track = Binding.Index;
    // Mass clears any manual layer it did not submit and leaves autoplay alone, so a settled pose is set once per track.
    const int32 Playing = Player.GetSequenceIndex(Track, Gait.BodyLayer);
    const bool bPosed = Playing == BodyPose.SequenceIndex
        && FMath::IsNearlyEqual(Player.GetPosition(Track, Gait.BodyLayer).TargetPosition, BodyPose.Position);
    if (bPosed ? Player.GetLayerWeight(Track, Gait.BodyLayer) == BodyWeight : Playing == INDEX_NONE && BodyWeight <= ZERO_ANIMWEIGHT_THRESH) return true;
    if (!bPosed && !Player.SetAutoPlayData(Track, Gait.BodyLayer, BodyPose)) return false;
    Player.SetLayerWeight(Track, Gait.BodyLayer, BodyWeight);
    Player.DirtyTrackLayer(Track, 0);
    return true;
}

UMythicNpcPresentationProcessor::UMythicNpcPresentationProcessor() : Query(*this) {
    ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Standalone | EProcessorExecutionFlags::Client);
    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Representation;
    bRequiresGameThreadExecution = true;
}

void UMythicNpcPresentationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
    Query.AddRequirement<FMythicNpcVisual>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FMythicMassPresentationMotion>(EMassFragmentAccess::ReadWrite);
    Query.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcPresentationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPresentation_Animation);
    auto* Representation = GetWorld()->GetSubsystem<UMassRepresentationSubsystem>();
    auto* Population = GetWorld()->GetSubsystem<UMythicNpcPresentationSubsystem>();
    const auto* Live = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Falls = GetWorld()->GetSubsystem<UMythicCorpseFallSubsystem>();
    if (!Representation || !Population || !Live) return;

    const auto* VisComponent = Representation->GetVisualizationComponent();
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    FMythicMassPlaybackPass Pass(Infos.Num());
    FMythicNpcPresentationStats Stats;
    Stats.MaterialBatches = Population->Stats.MaterialBatches;
    const double PoseTime = UMythicClockSubsystem::Now(*GetWorld());
    const auto* GameState = GetWorld()->GetGameState();
    const double ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto Viewers = FMythicMassViewers::Read(*GetWorld()).All();
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        auto Visuals = Chunk.GetMutableFragmentView<FMythicNpcVisual>();
        auto Motions = Chunk.GetMutableFragmentView<FMythicMassPresentationMotion>();
        const float Delta = Chunk.GetDeltaTimeSeconds();
        for (int32 Index = 0; Index < Visuals.Num(); ++Index) {
            auto& Visual = Visuals[Index];
            auto& Motion = Motions[Index];
            const auto Entity = Chunk.GetEntity(Index);
            const auto* Row = Live->Find(Visual.Agent);
            // A body takes over the row of the NPC under a new entity.
            if (!Row || Row->Frame.Instance != Visual.Instance) Row = Live->FindView(Visual.Instance, &Visual.Agent);
            if (!Row || (Falls && Falls->IsShown(Visual.Instance))
                || Visual.Meshes.IsEmpty()
                || Visual.Meshes.ContainsByPredicate([&](const auto Mesh) {
                    return !Infos.IsValidIndex(Mesh.ToIndex()) || !Infos[Mesh.ToIndex()].IsValid();
                })) {
                Population->Withdraw(Infos, Entity, Visual);
                continue;
            }

            const auto& Tuning = Settings.LayersFor(Visual.Rig);
            Motion.RowEventPlayback.Advance(Delta, Tuning);
            Motion.RowEventPlayback.Ingest(Row->Frame.Events, ServerTime, Tuning);
            if (!Visual.NeedsTracks(Viewers, Row->Frame, Settings)) {
                // Mass drops an omitted primitive but only an explicit removal returns its animation track.
                Population->Withdraw(Infos, Entity, Visual);
                ++Stats.OutsideView;
                continue;
            }

            const FMythicMassPlaybackPass::FKey Key(Entity);
            const int32 Floats = Visual.Palettes.IsEmpty() ? 0 : MythicMassPalette::NumFloats;
            const auto ResolveTrack = [&](int32 Part) {
                if (!Visual.bSubmitted) return FMythicMassPlaybackPass::FTrack{};
                const int32 Descriptor = Visual.Meshes[Part].ToIndex();
                return Pass.Resolve(Descriptor, Infos[Descriptor], Key, Floats);
            };
            const auto First = ResolveTrack(0);
            const auto Events = First.Player
                ? Motion.RowEventPlayback.Evaluate(First.Player->GetNumLayers(), First.Player->GetSequences(), Tuning)
                : FMythicMassRowEventEval{};
            MythicNpcPlayback::FAnimation Playback(Events, Row->Frame, Visual.Gait, Visual.ArmClearance, Motion, Settings.Presentation, Delta);
            // Nobody saw the arms move, so a body that comes into view starts in its current pose instead of easing into it.
            if (!First.bDrawable) Motion.ArmWeight.Reset();

            bool bReady = true;
            for (int32 Part = 0; Part < Visual.Meshes.Num(); ++Part) {
                const auto Binding = Part ? ResolveTrack(Part) : First;
                const bool bPlaying = Playback.Apply(Binding, Motion.ActiveBaseEventSequence);
                Stats.ReadyPartTracks += bPlaying;
                bReady &= bPlaying;
            }
            if (bReady) Motion.ActiveBaseEventSequence = Events.BaseEventSequence;
            const auto* State = bReady && VisComponent ? VisComponent->FindResolvedAnimState(Entity) : nullptr;
            // Retain the nearby pose so dismount can show the Mass body in the same frame.
            const bool bDraw = State && State->AnimSequence.IsValid() && !Population->IsRidden(Visual.Instance);
            const FTransform Transform = Row->Sample(PoseTime);
            FTransform Draw = Transform;
            FTransform Previous = Motion.LastTransform;
            MythicNpcPlayback::SetDrawVisibility(bDraw, Visual.bNativeVisible, Draw, Previous);
            Population->PendingWithdrawals.Remove(Entity);
            for (int32 Part = 0; Part < Visual.Meshes.Num(); ++Part) {
                auto& Info = Infos[Visual.Meshes[Part].ToIndex()];
                UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(Entity, Info, Draw, Previous, 0.f);
                if (Floats) Info.AddBatchedCustomData(Visual.Palettes[Part], 0.f);
                UMassConsumeInstancedSkinnedMeshAnimationProcessor::UpdateMeshAnimation(Entity, Info,
                    Playback.Animation, &Playback.Locomotion, &Playback.Gestures, 0.f);
            }
            Visual.bSubmitted = true;
            Visual.bNativeVisible = bDraw;
            Motion.LastTransform = Transform;
            ++Stats.Instances;
            Stats.Ready += bDraw;
            Stats.PartInstances += Visual.Meshes.Num();
            Stats.PaletteInstances += Visual.Palettes.Num();
            Stats.Moving += !Playback.Locomotion.BlendSpaceLayers.IsEmpty();
            Stats.ActiveRowEvents += !Motion.RowEventPlayback.Active.IsEmpty();
        }
    });
    Stats.ActiveMaterialBatches = Pass.ActiveBatches;
    Population->Stats = Stats;
    TRACE_COUNTER_SET(MythicMassPartRequests, Pass.Requests);
    TRACE_COUNTER_SET(MythicMassPartResolves, Pass.ResolvedBatches);
    TRACE_COUNTER_SET(MythicMassBodyCount, Stats.Instances);
    TRACE_COUNTER_SET(MythicMassParts, Stats.PartInstances);
    TRACE_COUNTER_SET(MythicMassOutsideView, Stats.OutsideView);
    TRACE_COUNTER_SET(MythicMassReadyInstances, Stats.Ready);
    TRACE_COUNTER_SET(MythicMassBatches, Stats.MaterialBatches);
    TRACE_COUNTER_SET(MythicMassActiveBatches, Stats.ActiveMaterialBatches);
    TRACE_COUNTER_SET(MythicMassReadyParts, Stats.ReadyPartTracks);
    TRACE_COUNTER_SET(MythicMassCustomFloats, Stats.PaletteInstances * MythicMassPalette::NumFloats);
    TRACE_COUNTER_SET(MythicMassMoving, Stats.Moving);
    TRACE_COUNTER_SET(MythicMassRowEventLayers, Stats.ActiveRowEvents);
}
