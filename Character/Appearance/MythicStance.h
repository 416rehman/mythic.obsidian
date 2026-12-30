// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;

/** An optional floor contact for a stationary outfit. Owned by the local camera for the duration of its blend. */
class FMythicPortraitStance {
public:
    FMythicPortraitStance(const USkeletalMesh &Rig, FName LeftFoot, FName RightFoot);
    void Fit(TArray<FTransform> &Pose) const;

    FPlane Ground = FPlane(0., 0., 1., 0.);
    FVector Forward = FVector::ForwardVector;
    double Blend = 0.;

    struct FLeg {
        int32 Hip = INDEX_NONE;
        int32 Knee = INDEX_NONE;
        int32 Ankle = INDEX_NONE;
        FVector Sole = FVector::ZeroVector;
        TArray<int32> ThighBranches;
        TArray<int32> ShinBranches;
        TArray<int32> Toes;

        void Fit(TArrayView<FTransform> Pose, const FPlane &Plane, const FVector &Facing, double Weight) const;
    };

private:
    FLeg Left;
    FLeg Right;
};
