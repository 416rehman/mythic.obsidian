#pragma once

#include "Animation/AnimNodeBase.h"
#include "BoneControllers/AnimNode_TwoBoneIK.h"

class AMythicCreatureCharacter;
class USkeletalMesh;
class USkeletalMeshComponent;

struct FMythicCreatureGrounding final : FAnimNode_Base {
    FPoseLink Source;

    void SetMesh(const USkeletalMeshComponent &Mesh);
    void Sample(const AMythicCreatureCharacter &Creature, const USkeletalMeshComponent &Mesh, float DeltaSeconds,
        float StrikeWeight);
    int32 GetActiveLegCount() const;

private:
    struct FLeg {
        FAnimNode_TwoBoneIK Solver;
        int32 MeshBone = INDEX_NONE;
        float GroundOffset = 0.0f;
        float TargetGroundOffset = 0.0f;
        float Blend = 0.0f;
        FVector Normal = FVector::UpVector;
        double SampleTime = -1.0;
    };

    virtual void Initialize_AnyThread(const FAnimationInitializeContext &Context) override;
    virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext &Context) override;
    virtual void Update_AnyThread(const FAnimationUpdateContext &Context) override;
    virtual void Evaluate_AnyThread(FPoseContext &Output) override;

    TArray<FLeg, TInlineAllocator<4>> Legs;
    TArray<FBoneTransform> LegTransforms;
    TWeakObjectPtr<USkeletalMesh> CachedMesh;
    double NextTraceTime = 0.0;
    FVector LastLocation = FVector::ZeroVector;
    FVector SmoothedNormal = FVector::UpVector;
    float SmoothedBodyOffset = 0.0f;
    int32 NextLegIndex = 0;
    bool bHasPlacement = false;
    bool bApply = false;
};
