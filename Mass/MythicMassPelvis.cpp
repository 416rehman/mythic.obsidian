#include "Mass/MythicMassPelvis.h"

#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributesContainer.h"
#include "Animation/BlendSpace.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/MemStack.h"

namespace {
const FName PelvisBone(TEXT("pelvis"));

FVector SamplePelvis(const UAnimSequence& Sequence, float Phase, const FBoneContainer& Bones, const FTransform& RefRoot) {
    FCompactPose Pose;
    Pose.SetBoneContainer(&Bones);
    FBlendedCurve Curve;
    Curve.InitFrom(Bones);
    UE::Anim::FStackAttributeContainer Attributes;
    FAnimationPoseData PoseData(Pose, Curve, Attributes);
    Sequence.GetAnimationPose(PoseData, FAnimExtractContext(double(Phase) * Sequence.GetPlayLength()));

    // Fitted providers lock the root to the mesh reference pose. World movement comes from Mass.
    FTransform ComponentPose = RefRoot;
    for (int32 Index = 1; Index < Bones.GetCompactPoseNumBones(); ++Index) {
        ComponentPose = Pose[FCompactPoseBoneIndex(Index)] * ComponentPose;
    }
    return ComponentPose.GetTranslation();
}
}

bool MythicMassPelvis::SampleOffset(const USkeletalMeshComponent& RichHead, const UAnimSequence& Idle, const UBlendSpace& Gait,
                                   FVector2f BlendInput, float IdlePhase, float GaitPhase, float GaitWeight,
                                   const FTransform& NativeBasis, float& OutOffsetZ) {
    USkeletalMesh* Mesh = RichHead.GetSkeletalMeshAsset();
    const int32 Pelvis = RichHead.GetBoneIndex(PelvisBone);
    if (!Mesh || Pelvis == INDEX_NONE || !RichHead.GetComponentSpaceTransforms().IsValidIndex(Pelvis)) return false;

    const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
    TArray<FBoneIndexType,TInlineAllocator<8>> Chain;
    for (int32 Bone = Pelvis; Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone)) {
        Chain.Insert(static_cast<FBoneIndexType>(Bone), 0);
    }
    FMemMark Mark(FMemStack::Get());
    FBoneContainer Bones(Chain, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Mesh);
    const FTransform& RefRoot = Ref.GetRefBonePose()[0];
    FVector NativePelvis = FVector::ZeroVector;
    const float Weight = FMath::Clamp(GaitWeight, 0.f, 1.f);
    if (Weight < 1.f) NativePelvis = (1.f - Weight) * SamplePelvis(Idle, IdlePhase, Bones, RefRoot);
    if (Weight > 0.f) {
        TArray<FBlendSampleData> Samples;
        int32 Triangle = INDEX_NONE;
        if (!Gait.GetSamplesFromBlendInput(FVector(BlendInput.X, BlendInput.Y, 0.), Samples, Triangle, true)) return false;
        for (const FBlendSampleData& Sample : Samples) {
            if (!Sample.Animation) return false;
            NativePelvis += Weight * Sample.TotalWeight * SamplePelvis(*Sample.Animation, GaitPhase, Bones, RefRoot);
        }
    }
    const double Offset = RichHead.GetBoneTransform(Pelvis).GetLocation().Z - NativeBasis.TransformPosition(NativePelvis).Z;
    if (!FMath::IsFinite(Offset)) return false;
    OutOffsetZ = static_cast<float>(Offset);
    return true;
}
