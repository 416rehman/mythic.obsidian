#pragma once

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "MassRepresentationFragments.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Misc/MemStack.h"

// Mass can remap an instance or recycle a track when it consumes a batch. No pointer or
// index borrowed from the visualization component may outlive this processor execution.
class FMythicMassPlaybackPass {
    using FShared = FMassInstancedSkinnedMeshComponentSharedData;
    struct FBatch {
        const FShared* Shared;
        const UInstancedSkinnedMeshComponent* Component;
        UAnimSequenceTransformProviderDataInstance* Player;
        int32 CustomFloats;
        bool bResolved;
        bool bDrawable;
        bool bActive;
    };
    FMemMark Mark{FMemStack::Get()};
    FBatch* Batches;

public:
    struct FTrack {
        UAnimSequenceTransformProviderDataInstance* Player = nullptr;
        int32 Index = INDEX_NONE;
        bool bDrawable = false;
    };

    explicit FMythicMassPlaybackPass(int32 Count)
        : Batches(Count ? NewZeroed<FBatch>(FMemStack::Get(), Count) : nullptr) {}

    struct FKey {
        FMassEntityHandle Entity;
        Experimental::FHashType Hash;
        explicit FKey(FMassEntityHandle InEntity)
            : Entity(InEntity), Hash(FShared::FEntityToTrackIdMap::ComputeHash(Entity)) {}
    };

    static const FShared* GetPartData(FMassInstancedSkinnedMeshInfo& Info) {
        const auto* Range = Info.GetLODSignificanceRange(0.f);
        if (!Range || Range->SkinnedMeshComponentRefs.IsEmpty() || !Range->InstancedSkinnedMeshSharedDataPtr) return nullptr;
        return Range->InstancedSkinnedMeshSharedDataPtr->GetDataForKey(Range->SkinnedMeshComponentRefs[0]);
    }

    FTrack Resolve(int32 Descriptor, FMassInstancedSkinnedMeshInfo& Info, const FKey& Key, int32 RequiredFloats) {
        FBatch& Batch = Batches[Descriptor];
        if (!Batch.bResolved) {
            Batch.bResolved = true;
            ++ResolvedBatches;
            Batch.Shared = GetPartData(Info);
            Batch.Component = Batch.Shared ? Batch.Shared->GetInstancedSkinnedMeshComponent() : nullptr;
            if (Batch.Component) {
                Batch.Player = Cast<UAnimSequenceTransformProviderDataInstance>(Batch.Component->GetTransformProvider());
                Batch.bDrawable = Batch.Component->IsVisible() && Batch.Component->IsRenderStateCreated();
                Batch.CustomFloats = Batch.Component->GetNumCustomDataFloats();
            }
        }
        ++Requests;
        if (!Batch.Player) return {};

        // Different parts use the same entity key but independent maps and track allocators.
        const auto& Tracks = Batch.Shared->GetEntityToTrackMap();
        const auto TrackId = Tracks.FindIdByHash(Key.Hash, Key.Entity);
        if (!TrackId.IsValid()) return {};
        FTrack Result{Batch.Player, Tracks.GetByElementId(TrackId).Value};
        if (!Batch.bDrawable || Batch.CustomFloats != RequiredFloats) return Result;
        const auto& Primitives = Batch.Shared->GetEntityToPrimitiveIdMap();
        const auto PrimitiveId = Primitives.FindIdByHash(Key.Hash, Key.Entity);
        if (!PrimitiveId.IsValid()) return Result;
        int32 BoundTrack = INDEX_NONE;
        if (!Batch.Component->GetInstanceAnimationIndex(Primitives.GetByElementId(PrimitiveId).Value, BoundTrack)
            || BoundTrack != Result.Index) return Result;
        Result.bDrawable = true;
        if (!Batch.bActive) {
            Batch.bActive = true;
            ++ActiveBatches;
        }
        return Result;
    }

    int32 Requests = 0;
    int32 ResolvedBatches = 0;
    int32 ActiveBatches = 0;
};

struct FMythicArmWeights;
struct FMythicMassPresentationMotion;
struct FMythicMassRowEventEval;
struct FMythicNpcFrame;
struct FMythicNpcGait;
struct FMythicNpcPresentationTuning;

namespace MythicNpcPlayback {
void SetDrawVisibility(bool bVisible, bool bWasVisible, FTransform& Current, FTransform& Previous);
bool ConfigureGait(const UAnimSequenceTransformProviderData& Provider, FMythicNpcGait& Gait);

struct FAnimation {
    FMassRepresentationAnimationFragment Animation;
    FMassRepresentationAnimationBlendSpaceLayersFragment Locomotion;
    FMassRepresentationAnimationManualLayersFragment Gestures;
    const FMythicMassRowEventEval& Events;
    const FMythicNpcGait& Gait;
    float GaitWeight = 0.f;
    float ArmWeight = 0.f;
    FAnimSequenceTrackAutoPlayData BodyPose;
    float BodyWeight = 0.f;

    FAnimation(const FMythicMassRowEventEval& InEvents, const FMythicNpcFrame& Frame, const FMythicNpcGait& InGait, FMythicArmWeights ArmClearance,
        FMythicMassPresentationMotion& Motion, const FMythicNpcPresentationTuning& Tuning, float Delta);
    bool Apply(const FMythicMassPlaybackPass::FTrack& Binding, uint32 PreviousBase) const;

private:
    bool ApplyBody(const FMythicMassPlaybackPass::FTrack& Binding) const;
};
}
