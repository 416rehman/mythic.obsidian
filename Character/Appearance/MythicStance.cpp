// Copyright Stellar Games. All Rights Reserved.

#include "Character/Appearance/MythicStance.h"

#include "Engine/SkeletalMesh.h"
#include "TwoBoneIK.h"

namespace {
    FMythicPortraitStance::FLeg ReadLeg(const USkeletalMesh &Rig, FName Foot) {
        const auto &Skeleton = Rig.GetRefSkeleton();
        FMythicPortraitStance::FLeg Leg;
        Leg.Ankle = Skeleton.FindBoneIndex(Foot);
        if (Leg.Ankle == INDEX_NONE) return Leg;
        Leg.Knee = Skeleton.GetParentIndex(Leg.Ankle);
        if (Leg.Knee == INDEX_NONE) return Leg;
        Leg.Hip = Skeleton.GetParentIndex(Leg.Knee);
        if (Leg.Hip == INDEX_NONE) return Leg;

        const auto &Bind = Skeleton.GetRefBonePose();
        FTransform Neutral = Bind[Leg.Ankle];
        for (int32 Bone = Leg.Knee; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone)) {
            Neutral *= Bind[Bone];
        }
        const double Height = Neutral.GetLocation().Z - Bind[0].GetLocation().Z;
        if (Height <= 0.) return Leg;
        Leg.Sole = Neutral.InverseTransformVector(FVector::UpVector * Height);
        for (int32 Child = Leg.Hip + 1; Child < Skeleton.GetNum(); ++Child) {
            if (Child == Leg.Ankle || Child == Leg.Knee) continue;
            if (Skeleton.BoneIsChildOf(Child, Leg.Ankle)) Leg.Toes.Add(Child);
            else if (Skeleton.BoneIsChildOf(Child, Leg.Knee)) Leg.ShinBranches.Add(Child);
            else if (Skeleton.BoneIsChildOf(Child, Leg.Hip)) Leg.ThighBranches.Add(Child);
        }
        return Leg;
    }
}

FMythicPortraitStance::FMythicPortraitStance(const USkeletalMesh &Rig, FName LeftFoot, FName RightFoot)
    : Left(ReadLeg(Rig, LeftFoot)), Right(ReadLeg(Rig, RightFoot)) {}

void FMythicPortraitStance::Fit(TArray<FTransform> &Pose) const {
    if (Blend <= 0. || Ground.Z <= UE_DOUBLE_SMALL_NUMBER) return;
    Left.Fit(Pose, Ground, Forward, Blend);
    Right.Fit(Pose, Ground, Forward, Blend);
}

void FMythicPortraitStance::FLeg::Fit(TArrayView<FTransform> Pose, const FPlane &Plane, const FVector &Facing, double Weight) const {
    if (Weight <= 0. || Plane.Z <= UE_DOUBLE_SMALL_NUMBER) return;
    if (!Pose.IsValidIndex(Hip) || !Pose.IsValidIndex(Knee) || !Pose.IsValidIndex(Ankle) || Sole.IsNearlyZero()) return;
    FTransform &Upper = Pose[Hip];
    FTransform &Lower = Pose[Knee];
    FTransform &Foot = Pose[Ankle];
    const FVector Up = Foot.TransformVector(Sole);
    const FVector Normal = Plane.GetNormal();
    const double Distance = Plane.PlaneDot(Foot.GetLocation());
    if (!FMath::IsFinite(Distance)) return;

    double Lift = (Up.Size() - Distance) / Plane.Z;
    if (Lift < 0.) {
        const double Reach = FVector::Distance(Upper.GetLocation(), Lower.GetLocation())
            + FVector::Distance(Lower.GetLocation(), Foot.GetLocation());
        const FVector Target = Foot.GetLocation() + FVector::UpVector * Lift;
        if (FVector::DistSquared(Upper.GetLocation(), Target) > Reach * Reach) {
            // A long step down can still put the toe through an uphill face. Tilt the boot in place.
            const bool bBuried = Toes.ContainsByPredicate([&](int32 Bone) {
                return Pose.IsValidIndex(Bone) && Plane.PlaneDot(Pose[Bone].GetLocation()) < 0.;
            });
            if (!bBuried) return;
            Lift = 0.;
        }
    }

    // Keep the boot's heading. Solve the knee in the leg's existing bend plane, without stretching the shin.
    const FTransform BeforeHip = Upper;
    const FTransform BeforeKnee = Lower;
    const FTransform Before = Foot;
    const FVector Heel = Foot.GetLocation() + FVector::UpVector * (Lift * Weight);
    const FVector Axis = (Foot.GetLocation() - Upper.GetLocation()).GetSafeNormal();
    const FVector Bend = FVector::VectorPlaneProject(Lower.GetLocation() - Upper.GetLocation(), Axis);
    const FVector Pole = Lower.GetLocation() + Bend.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Facing) * (Upper.GetLocation() - Lower.GetLocation()).Size();
    AnimationCore::SolveTwoBoneIK(Upper, Lower, Foot, Pole, Heel, false, 1., 1.);
    const FQuat Angle = FQuat::FindBetweenNormals(Up.GetSafeNormal(), Normal);
    Foot.SetRotation(FQuat::Slerp(FQuat::Identity, Angle, Weight) * Before.GetRotation());
    const auto Follow = [Pose](const TArray<int32> &Children, const FTransform &Old, const FTransform &New) {
        for (const int32 Bone : Children) {
            if (Pose.IsValidIndex(Bone)) Pose[Bone] = Pose[Bone].GetRelativeTransform(Old) * New;
        }
    };
    Follow(ThighBranches, BeforeHip, Upper);
    Follow(ShinBranches, BeforeKnee, Lower);
    Follow(Toes, Before, Foot);
}
