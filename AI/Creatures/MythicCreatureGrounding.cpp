#include "AI/Creatures/MythicCreatureGrounding.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace {
constexpr float FullDistance = 1400.0f;
constexpr float FadeDistance = 2000.0f;
constexpr double TraceInterval = 0.027;
constexpr double ContactLifetime = 0.22;
constexpr double StationaryContactLifetime = 0.55;
constexpr float InterpolationSpeed = 13.0f;
constexpr float MinFloorNormalZ = 0.68f;
constexpr float MinWeight = 0.015f;

TAutoConsoleVariable<int32> GroundTraceBudget(TEXT("mythic.Creature.FootIK.TraceBudget"), 16,
    TEXT("Maximum visual creature foot traces allowed per frame. Zero disables foot grounding."));

bool ConsumeGroundTrace() {
    static uint64 Frame = MAX_uint64;
    static int32 Remaining = 0;
    if (Frame != GFrameCounter) {
        Frame = GFrameCounter;
        Remaining = GroundTraceBudget.GetValueOnGameThread();
    }
    if (Remaining <= 0) {
        return false;
    }
    --Remaining;
    return true;
}
}

void FMythicCreatureGrounding::SetMesh(const USkeletalMeshComponent &Mesh) {
    USkeletalMesh *Asset = Mesh.GetSkeletalMeshAsset();
    if (CachedMesh.Get() == Asset) {
        return;
    }
    CachedMesh = Asset;
    Legs.Reset();
    NextLegIndex = 0;
    bHasPlacement = false;
    bApply = false;
    if (!Asset) {
        return;
    }

    const FReferenceSkeleton &Skeleton = Asset->GetRefSkeleton();
    int32 LimbBones[4] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
    bool bHasWings = false;
    for (int32 BoneIndex = 0; BoneIndex < Skeleton.GetNum(); ++BoneIndex) {
        const FString Name = Skeleton.GetBoneName(BoneIndex).ToString();
        if (Name.EndsWith(TEXT("-L-Foot"))) {
            LimbBones[0] = BoneIndex;
        } else if (Name.EndsWith(TEXT("-R-Foot"))) {
            LimbBones[1] = BoneIndex;
        } else if (Name.EndsWith(TEXT("-L-Hand"))) {
            LimbBones[2] = BoneIndex;
        } else if (Name.EndsWith(TEXT("-R-Hand"))) {
            LimbBones[3] = BoneIndex;
        }
        bHasWings |= Name.StartsWith(TEXT("Chicken_"));
    }
    for (int32 Limb = 0; Limb < (bHasWings ? 2 : 4); ++Limb) {
        const int32 BoneIndex = LimbBones[Limb];
        if (BoneIndex == INDEX_NONE || Skeleton.GetParentIndex(BoneIndex) <= 0) {
            continue;
        }
        FLeg &Leg = Legs.AddDefaulted_GetRef();
        Leg.MeshBone = BoneIndex;
        Leg.Solver.IKBone.BoneName = Skeleton.GetBoneName(BoneIndex);
        Leg.Solver.EffectorLocationSpace = BCS_ComponentSpace;
        Leg.Solver.JointTargetLocationSpace = BCS_ComponentSpace;
        Leg.Solver.bAllowStretching = false;
        Leg.Solver.bMaintainEffectorRelRot = false;
    }
    LegTransforms.Reserve(3);
}

int32 FMythicCreatureGrounding::GetActiveLegCount() const {
    int32 Count = 0;
    for (const FLeg &Leg : Legs) {
        Count += Leg.Blend > MinWeight;
    }
    return Count;
}

void FMythicCreatureGrounding::Sample(const AMythicCreatureCharacter &Creature, const USkeletalMeshComponent &Mesh,
    float DeltaSeconds, float StrikeWeight) {
    UWorld *World = Mesh.GetWorld();
    if (Legs.IsEmpty() || !World) {
        return;
    }

    const FVector Location = Creature.GetActorLocation();
    const double Time = World->GetTimeSeconds();
    if (!bHasPlacement || FVector::DistSquared(LastLocation, Location) > FMath::Square(350.0)) {
        for (FLeg &Leg : Legs) {
            Leg.SampleTime = -1.0;
            Leg.Blend = 0.0f;
        }
        SmoothedNormal = FVector::UpVector;
        SmoothedBodyOffset = 0.0f;
        NextTraceTime = Time + TraceInterval * static_cast<double>(Creature.GetUniqueID() % 8) / 8.0;
        bHasPlacement = true;
    }
    LastLocation = Location;

    float GroundWeight = 0.0f;
    const auto *Life = Creature.LifeComponent;
    if (World->GetNetMode() != NM_DedicatedServer && Mesh.GetPredictedLODLevel() <= 1 && Mesh.WasRecentlyRendered(0.15f)
        && !Creature.IsHidden() && Creature.GetActorEnableCollision() && Creature.GetCharacterMovement()->IsMovingOnGround()
        && (!Life || !Life->IsDead()) && StrikeWeight < 1.0f) {
        if (const APlayerController *Viewer = World->GetFirstPlayerController()) {
            FVector ViewLocation;
            FRotator ViewRotation;
            Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation);
            const double DistanceSq = FVector::DistSquared(ViewLocation, Location);
            GroundWeight = static_cast<float>(1.0 - FMath::SmoothStep(FMath::Square(static_cast<double>(FullDistance)),
                FMath::Square(static_cast<double>(FadeDistance)), DistanceSq)) * (1.0f - StrikeWeight);
        }
    }

    if (GroundWeight > MinWeight && Time >= NextTraceTime && ConsumeGroundTrace()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureFootIK_Trace);
        FLeg &Leg = Legs[NextLegIndex];
        NextLegIndex = (NextLegIndex + 1) % Legs.Num();
        NextTraceTime = Time + TraceInterval;

        const FTransform &MeshTransform = Mesh.GetComponentTransform();
        const FVector Paw = Mesh.GetBoneTransform(Leg.MeshBone, MeshTransform).GetLocation();
        const double LocalBottom = Mesh.GetSkeletalMeshAsset()->GetBounds().GetBox().Min.Z;
        const double FlatFloor = MeshTransform.TransformPosition(FVector(0.0, 0.0, LocalBottom)).Z;
        const UCapsuleComponent &Capsule = *Creature.GetCapsuleComponent();
        const double Reach = FMath::Clamp(Capsule.GetScaledCapsuleHalfHeight() * 0.70, 12.0, 65.0);
        const FVector Start(Paw.X, Paw.Y, FlatFloor + Reach);
        const FVector End(Paw.X, Paw.Y, FlatFloor - Reach);

        FHitResult Hit;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicCreatureFootIK), false, &Creature);
        FCollisionResponseParams Response(Capsule.GetCollisionResponseToChannels());
        Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
        if (World->LineTraceSingleByChannel(Hit, Start, End, Capsule.GetCollisionObjectType(), Query, Response)
            && !Hit.bStartPenetrating && Hit.ImpactNormal.Z >= MinFloorNormalZ) {
            Leg.SampleTime = Time;
            Leg.TargetGroundOffset = static_cast<float>(MeshTransform.InverseTransformVector(FVector(0.0, 0.0,
                Hit.ImpactPoint.Z - FlatFloor)).Z);
            Leg.Normal = MeshTransform.InverseTransformVectorNoScale(Hit.ImpactNormal);
        } else {
            Leg.SampleTime = -1.0;
        }
    }

    FVector Normal = FVector::ZeroVector;
    const bool bStanding = Creature.GetVelocity().SizeSquared2D() < FMath::Square(20.0);
    const double SampleLifetime = bStanding ? StationaryContactLifetime : ContactLifetime;
    float WeightSum = 0.0f;
    float OffsetSum = 0.0f;
    float LowestOffset = 0.0f;
    bApply = false;
    const float Delta = FMath::Min(DeltaSeconds, 0.075f);
    for (FLeg &Leg : Legs) {
        const bool bFresh = Leg.SampleTime >= 0.0 && Time - Leg.SampleTime <= SampleLifetime;
        const float TargetWeight = bFresh ? GroundWeight : 0.0f;
        Leg.GroundOffset = FMath::FInterpTo(Leg.GroundOffset, bFresh ? Leg.TargetGroundOffset : 0.0f, Delta,
            InterpolationSpeed);
        Leg.Blend = FMath::FInterpTo(Leg.Blend, TargetWeight, Delta, InterpolationSpeed);
        Normal += Leg.Normal * Leg.Blend + FVector::UpVector * (1.0f - Leg.Blend);
        WeightSum += Leg.Blend;
        OffsetSum += Leg.GroundOffset * Leg.Blend;
        LowestOffset = FMath::Min(LowestOffset, Leg.GroundOffset * Leg.Blend);
        bApply |= Leg.Blend > MinWeight;
    }
    SmoothedNormal = FMath::VInterpTo(SmoothedNormal, Normal.GetSafeNormal(), Delta, InterpolationSpeed);
    const float LoweringLimit = (bStanding ? 0.32f : 0.18f) * Creature.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()
        / FMath::Max(0.1f, static_cast<float>(FMath::Abs(Mesh.GetComponentScale().Z)));
    const float Average = WeightSum > MinWeight ? OffsetSum / WeightSum : 0.0f;
    const float BodyTarget = FMath::Clamp(FMath::Lerp(Average, LowestOffset, 0.62f), -LoweringLimit, 0.0f)
        * FMath::Clamp(WeightSum / Legs.Num(), 0.0f, 1.0f);
    SmoothedBodyOffset = FMath::FInterpTo(SmoothedBodyOffset, BodyTarget, Delta, InterpolationSpeed);
}

void FMythicCreatureGrounding::Initialize_AnyThread(const FAnimationInitializeContext &Context) {
    Source.Initialize(Context);
    for (FLeg &Leg : Legs) {
        Leg.Solver.Initialize_AnyThread(Context);
    }
}

void FMythicCreatureGrounding::CacheBones_AnyThread(const FAnimationCacheBonesContext &Context) {
    Source.CacheBones(Context);
    for (FLeg &Leg : Legs) {
        Leg.Solver.CacheBones_AnyThread(Context);
    }
}

void FMythicCreatureGrounding::Update_AnyThread(const FAnimationUpdateContext &Context) {
    Source.Update(Context);
}

void FMythicCreatureGrounding::Evaluate_AnyThread(FPoseContext &Output) {
    Source.Evaluate(Output);
    if (!bApply) {
        return;
    }

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureFootIK_Solve);
    FComponentSpacePoseContext Components(Output.AnimInstanceProxy);
    Components.Pose.InitPose(Output.Pose);
    const FBoneContainer &Bones = Output.Pose.GetBoneContainer();
    TArray<FCompactPoseBoneIndex, TInlineAllocator<4>> PawIndices;
    TArray<float, TInlineAllocator<4>> AuthoredHeights;
    for (FLeg &Leg : Legs) {
        const FCompactPoseBoneIndex Paw = Leg.Blend > MinWeight && Leg.Solver.IsValidToEvaluate(Bones.GetSkeletonAsset(), Bones)
            ? Leg.Solver.IKBone.GetCompactPoseIndex(Bones) : FCompactPoseBoneIndex(INDEX_NONE);
        PawIndices.Add(Paw);
        AuthoredHeights.Add(Paw.IsValid() ? static_cast<float>(Components.Pose.GetComponentSpaceTransform(Paw).GetLocation().Z) : 0.0f);
    }

    const FCompactPoseBoneIndex RootIndex(0);
    FTransform Root = Components.Pose.GetComponentSpaceTransform(RootIndex);
    // Lean partway into the terrain so the two-bone chains retain their reach across a slope.
    const FVector TiltNormal = FMath::Lerp(FVector::UpVector, SmoothedNormal, 0.70).GetSafeNormal();
    const FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector, TiltNormal);
    Root.SetRotation((Tilt * Root.GetRotation()).GetNormalized());
    Root.AddToTranslation(FVector(0.0, 0.0, SmoothedBodyOffset));
    const FBoneTransform RootChange(RootIndex, Root);
    Components.Pose.SafeSetCSBoneTransforms(MakeArrayView(&RootChange, 1));

    TArray<FBoneTransform, TInlineAllocator<12>> GroundedBones;
    for (int32 Index = 0; Index < Legs.Num(); ++Index) {
        const FCompactPoseBoneIndex Paw = PawIndices[Index];
        if (!Paw.IsValid()) {
            continue;
        }
        FLeg &Leg = Legs[Index];
        FVector Effector = Components.Pose.GetComponentSpaceTransform(Paw).GetLocation();
        Effector.Z = FMath::Lerp(Effector.Z, static_cast<double>(AuthoredHeights[Index] + Leg.GroundOffset),
            static_cast<double>(Leg.Blend));
        Leg.Solver.EffectorLocation = Effector;
        Leg.Solver.JointTargetLocation = Components.Pose.GetComponentSpaceTransform(Bones.GetParentBoneIndex(Paw)).GetLocation();
        LegTransforms.Reset();
        Leg.Solver.EvaluateSkeletalControl_AnyThread(Components, LegTransforms);
        GroundedBones.Append(LegTransforms);
    }

    if (!GroundedBones.IsEmpty()) {
        GroundedBones.Sort([](const FBoneTransform &A, const FBoneTransform &B) { return A.BoneIndex < B.BoneIndex; });
        Components.Pose.SafeSetCSBoneTransforms(GroundedBones);
    }
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Components.Pose), Output.Pose);
}
