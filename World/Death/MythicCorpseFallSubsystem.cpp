#include "World/Death/MythicCorpseFallSubsystem.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendProfile.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceMeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcPresentation.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicCorpseFallSubsystem)

namespace {
bool StandsUpright(const USkinnedMeshComponent& Pose) {
    const auto& Bones = FMythicCorpseConfig::Get().Bones;
    const FVector Axis = Pose.GetBoneLocation(Bones.Head) - Pose.GetBoneLocation(Bones.Pelvis);
    return Axis.Z > 30.f && Axis.Z > Axis.Size2D();
}

template <typename T>
T* MakeMesh(UWorld& World) {
    auto* Mesh = NewObject<T>(World.GetWorldSettings(), NAME_None, RF_Transient);
    Mesh->SetMobility(EComponentMobility::Movable);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCanEverAffectNavigation(false);
    return Mesh;
}

/** Culling uses the bounds of each worn part, so these must follow the bones. */
void ShowPose(UPoseableMeshComponent& Pose) {
    Pose.MarkRefreshTransformDirty();
    Pose.InvalidateCachedBounds();
    Pose.RefreshBoneTransforms();
}

/** Heavy people rest on a thicker trunk, so they do not sink into the ground. */
void Thicken(USkeletalMeshComponent& Rig, float Girth) {
    const auto& Skeleton = Rig.GetSkeletalMeshAsset()->GetRefSkeleton();
    const auto& Bones = FMythicCorpseConfig::Get().Bones;
    const int32 Pelvis = Skeleton.FindBoneIndex(Bones.Pelvis);
    for (int32 Bone = Skeleton.FindBoneIndex(Bones.Chest); Bone != INDEX_NONE && Bone >= Pelvis; Bone = Skeleton.GetParentIndex(Bone)) {
        if (auto* Limb = Rig.GetBodyInstance(Skeleton.GetBoneName(Bone), false)) Limb->UpdateBodyScale(Limb->Scale3D * Girth);
    }
}

/** False when no body of the rig can move. */
bool Launch(USkeletalMeshComponent& Rig, const FVector& LinearVelocity, const FVector& AngularVelocity) {
    struct FLimb {
        FBodyInstance* Body;
        FVector Center;
    };
    TArray<FLimb, TInlineAllocator<24>> Limbs;
    double Mass = 0.;
    FVector Weighted = FVector::ZeroVector;
    for (const USkeletalBodySetup* Setup : Rig.GetPhysicsAsset()->SkeletalBodySetups) {
        auto* Body = Setup ? Rig.GetBodyInstance(Setup->BoneName, false) : nullptr;
        const int32 Bone = Setup ? Rig.GetBoneIndex(Setup->BoneName) : INDEX_NONE;
        if (!Body || !Body->IsInstanceSimulatingPhysics() || Bone == INDEX_NONE) continue;
        const FTransform Posed = Rig.GetBoneTransform(Bone);
        const FTransform Current = Body->GetUnrealWorldTransform();
        if (FVector::Distance(Posed.GetLocation(), Current.GetLocation()) > .5 || !Posed.GetRotation().Equals(Current.GetRotation(), .002)) {
            Body->SetBodyTransform(Posed, ETeleportType::TeleportPhysics);
        }
        const double BodyMass = Body->GetBodyMass();
        Limbs.Add({Body, Body->GetCOMPosition()});
        Weighted += Limbs.Last().Center * BodyMass;
        Mass += BodyMass;
    }
    if (Mass <= UE_SMALL_NUMBER) return false;
    const FVector Center = Weighted / Mass;
    // One shared spin lets the whole body tumble before the joints respond to the ground.
    for (const auto& Limb : Limbs) {
        Limb.Body->SetLinearVelocity(LinearVelocity + FVector::CrossProduct(AngularVelocity, Limb.Center - Center), false);
        Limb.Body->SetAngularVelocityInRadians(AngularVelocity, false);
    }
    return true;
}
}

TArray<FMythicFallFit> FMythicFallFit::For(const FMythicNpcFrame& Frame, USkeletalMesh& Mesh) {
    TArray<FMythicFallFit> Fits;
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto* Part = Catalog && !Frame.Outfit.Parts.IsEmpty() ? Catalog->FindPart(Frame.Outfit.Parts[0].Part) : nullptr;
    // The crowd has just played this layer, so it is loaded.
    const auto* Found = Part ? Settings.PartProviders.Find(Part->Mesh) : nullptr;
    const auto* Provider = Found ? Found->Get() : nullptr;
    FMythicNpcGait Gait;
    if (!Provider || !MythicNpcPlayback::ConfigureGait(*Provider, Gait) || Gait.BodyLayer == INDEX_NONE) return Fits;

    const auto& Body = Frame.Outfit.Body;
    const FMythicBodyLayer Layer(Body.Legs, Settings.Presentation.ArmClearanceFor(Part->Frame, Settings.BodyShapes.ArmWeight(Body)).Moving);
    const int32 Sequence = Layer.bShortLegs ? Gait.ShortLegsSequence : Gait.LongLegsSequence;
    auto* Clip = Cast<UAnimSequence>(Provider->GetSequences()[Sequence].Sequence.Get());
#if WITH_EDITOR
    // Until this is done, the editor returns source keys, which hold additive sizes in another form.
    if (Clip) Clip->WaitOnExistingCompression();
#endif
    // The clip holds no size for bones outside this mask.
    const auto* Mask = Mesh.GetSkeleton()->GetBlendProfile(Provider->GetLayers()[Gait.BodyLayer].BoneMaskProfileName);
    if (!Clip || !Clip->IsCompressedDataValid() || !Mask) return Fits;
    const FAnimExtractContext Time(double(Gait.BodyLength * Layer.Progress));
    for (const auto& Entry : Mask->ProfileEntries) {
        const FName Name = Entry.BoneReference.BoneName;
        const int32 Source = Clip->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(Name);
        const int32 Bone = Mesh.GetRefSkeleton().FindBoneIndex(Name);
        if (Entry.BlendScale <= 0.f || Source == INDEX_NONE || Bone == INDEX_NONE) continue;
        FTransform Change = FTransform::Identity;
        Clip->GetBoneTransform(Change, FSkeletonPoseBoneIndex(Source), Time, false);
        Fits.Add({Bone, FQuat::Slerp(FQuat::Identity, Change.GetRotation(), Layer.Weight),
            FMath::Lerp(FVector::OneVector, Change.GetScale3D(), double(Layer.Weight))});
    }
    return Fits;
}

void FMythicCorpseFall::Destroy() {
    for (auto& Part : Parts) {
        if (Part) Part->DestroyComponent();
    }
    if (Pose) Pose->DestroyComponent();
    if (Rig) Rig->DestroyComponent();
    Parts.Reset();
    Pose = nullptr;
    Rig = nullptr;
}

bool UMythicCorpseFallSubsystem::ShouldCreateSubsystem(UObject* Outer) const {
    return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

bool UMythicCorpseFallSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UMythicCorpseFallSubsystem::GetStatId() const {
    RETURN_QUICK_DECLARE_CYCLE_STAT(UMythicCorpseFallSubsystem, STATGROUP_Tickables);
}

void UMythicCorpseFallSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    // A load at the moment of death would come too late for the fall.
    for (const auto& [Frame, Rig] : FMythicCorpseConfig::Get().Rigs) {
        Loaded.Add(Rig.Mesh.LoadSynchronous());
        Loaded.Add(Rig.Stance.LoadSynchronous());
    }
}

void UMythicCorpseFallSubsystem::Deinitialize() {
    for (auto& [Body, Fall] : Falls) Fall.Destroy();
    Falls.Reset();
    Waiting.Reset();
    Super::Deinitialize();
}

void UMythicCorpseFallSubsystem::Hide(const FMythicEntityPresentationInstance& Body) {
    Waiting.Remove(Body);
    if (auto* Fall = Falls.Find(Body)) {
        Fall->Destroy();
        Falls.Remove(Body);
    }
}

double UMythicCorpseFallSubsystem::GetViewDistanceSquared(const FVector& Location) const {
    double Closest = TNumericLimits<double>::Max();
    for (const ULocalPlayer* Player : GetWorld()->GetGameInstance()->GetLocalPlayers()) {
        const auto* Controller = Player ? Player->GetPlayerController(GetWorld()) : nullptr;
        if (!Controller) continue;
        FVector Eye;
        FRotator Facing;
        Controller->GetPlayerViewPoint(Eye, Facing);
        Closest = FMath::Min(Closest, FVector::DistSquared(Eye, Location));
    }
    return Closest;
}

void UMythicCorpseFallSubsystem::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpseFalls);
    const auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    int32 Moving = 0;
    for (auto It = Falls.CreateIterator(); It; ++It) {
        auto& Fall = It.Value();
        if (Fall.Rig) Simulate(It.Key(), Fall, DeltaSeconds);
        else if (Fall.Topple) MoveTopple(It.Key(), Fall, DeltaSeconds);
        else if (GetViewDistanceSquared(Fall.Start) > FMath::Square(FMythicCorpseConfig::Get().KeepDistance)) {
            Fall.Destroy();
            It.RemoveCurrent();
            continue;
        }
        if (Fall.IsMoving()) ++Moving;
    }
    for (const auto& Body : Waiting) {
        const auto* View = Views->FindView(Body);
        if (!View || Moving >= FMythicCorpseConfig::Get().MaxFalls || Falls.Contains(Body)) continue;
        FMythicCorpseFall Fall;
        if (Begin(*View, Fall)) {
            Falls.Add(Body, MoveTemp(Fall));
            ++Moving;
        } else {
            Fall.Destroy();
        }
    }
    Waiting.Reset();
}

bool UMythicCorpseFallSubsystem::Begin(const FMythicNpcView& View, FMythicCorpseFall& Fall) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpseFall_Begin);
    const auto& Frame = View.Frame;
    const auto* GameState = GetWorld()->GetGameState();
    const auto* Death = Frame.Events.Events.FindByPredicate([](const auto& Event) { return Event.Kind == EMythicMassRowEventKind::Death; });
    if (!Frame.Fall || !GameState || !Death || GameState->GetServerWorldTimeSeconds() - Death->ServerTime > FMythicCorpseConfig::Get().MaxStartAge
        || GetViewDistanceSquared(Frame.Motion.Location) > FMath::Square(FMythicCorpseConfig::Get().ViewDistance)) return false;
    const auto* Model = FMythicCorpseConfig::Get().Rigs.Find(Frame.Outfit.Frame);
    auto* Mesh = Model ? Model->Mesh.Get() : nullptr;
    auto* Stance = Model ? Model->Stance.Get() : nullptr;
    if (!Mesh || !Mesh->GetPhysicsAsset() || !Stance || Stance->GetSkeleton() != Mesh->GetSkeleton() || !Dress(Frame, Fall)) return false;

    Fall.Motion = Frame.Fall.GetValue();
    auto& Rig = *(Fall.Rig = MakeMesh<USkeletalMeshComponent>(*GetWorld()));
    Rig.SetSkeletalMeshAsset(Mesh);
    Rig.SetHiddenInGame(true, false);
    Rig.SetCollisionObjectType(ECC_PhysicsBody);
    Rig.SetCollisionResponseToAllChannels(ECR_Ignore);
    Rig.SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
    Rig.PhysicsTransformUpdateMode = EPhysicsTransformUpdateMode::SimulationUpatesComponentTransform;
    Rig.KinematicBonesUpdateType = EKinematicBonesUpdateToPhysics::SkipAllBones;
    Rig.SetForcedLOD(1);
    Rig.VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    // The row already lies down. The physics takes over from where the person stood.
    Rig.SetWorldTransform(FTransform(FRotator(0., View.Previous.Rotator().Yaw, 0.), View.Previous.GetLocation(), FVector(Frame.Scale)));
    Rig.RegisterComponentWithWorld(GetWorld());
    Rig.PlayAnimation(Stance, false);
    Rig.SetPosition(FMath::Min(Model->StanceSeconds, Stance->GetPlayLength()), false);
    Rig.TickAnimation(0.f, false);
    Rig.RefreshBoneTransforms();
    Rig.bPauseAnims = true;
    Rig.SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
    Rig.SetSimulatePhysics(true);
    Rig.SetAllBodiesSimulatePhysics(true);
    Rig.SetAllBodiesPhysicsBlendWeight(1.f);
    Rig.SetEnablePhysicsBlending(true);
    Rig.SetAllMotorsAngularPositionDrive(false, false);
    Rig.SetAllMotorsAngularVelocityDrive(false, false);
    Rig.SetEnableGravity(true);
    const float BodyMassIndex = Frame.Outfit.Body.BodyMassIndex;
    if (BodyMassIndex > 0.f && Model->BodyMassIndex > 0.f) Fall.Girth = FMath::Sqrt(BodyMassIndex / Model->BodyMassIndex);
    Thicken(Rig, Fall.Girth);
    const auto Path = Fall.Motion.ResolvePresentation(FMythicCorpseConfig::Get().Throw);
    if (!Launch(Rig, Path.LaunchVelocity, Path.AngularVelocity)) return false;
    Fall.Start = Rig.GetBoneLocation(FMythicCorpseConfig::Get().Bones.Pelvis);
    Fall.StartedAt = FPlatformTime::Seconds();

    Fall.Fits = FMythicFallFit::For(Frame, *Mesh);
    auto& Pose = *(Fall.Pose = MakeMesh<UPoseableMeshComponent>(*GetWorld()));
    Pose.SetSkinnedAsset(Mesh);
    Pose.SetHiddenInGame(true, false);
    Pose.RegisterComponentWithWorld(GetWorld());
    Pose.SetComponentTickEnabled(false);
    FollowRig(Fall);
    for (auto& Part : Fall.Parts) {
        Part->AttachToComponent(&Pose, FAttachmentTransformRules::SnapToTargetIncludingScale);
        Part->SetLeaderPoseComponent(&Pose, true);
    }
    return true;
}

bool UMythicCorpseFallSubsystem::Dress(const FMythicNpcFrame& Frame, FMythicCorpseFall& Fall) const {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!Catalog || Frame.Outfit.Parts.IsEmpty()) return false;
    for (const auto& Row : Frame.Outfit.Parts) {
        const auto* Part = Catalog->FindPart(Row.Part);
        // The crowd has just drawn this outfit, so what is not loaded here cannot be shown at all.
        auto* Mesh = Part && Part->Socket.IsNone() ? Part->Mesh.Get() : nullptr;
        if (!Mesh) return false;
        auto* Shown = Fall.Parts.Add_GetRef(MakeMesh<UMythicAppearanceMeshComponent>(*GetWorld())).Get();
        Shown->SetSkeletalMeshAsset(Mesh);
        Shown->RegisterComponentWithWorld(GetWorld());
        Shown->SetComponentTickEnabled(false);
        Shown->Paint(*Catalog, Row, Frame.Outfit.Body);
    }
    TArray<UMythicAppearanceMeshComponent*, TInlineAllocator<MythicAppearanceLimits::Parts>> Worn;
    for (const auto& Part : Fall.Parts) Worn.Add(Part.Get());
    Frame.Outfit.Body.ApplyTo(Worn);
    return true;
}

void UMythicCorpseFallSubsystem::Simulate(const FMythicEntityPresentationInstance& Body, FMythicCorpseFall& Fall, float DeltaSeconds) const {
    auto& Rig = *Fall.Rig;
    const auto& Limits = FMythicCorpseConfig::Get().Throw;
    FollowRig(Fall);
    // The solver clamps its step on slow frames, even when the game clock jumps ahead.
    Fall.Simulated += FMath::Min(DeltaSeconds, UPhysicsSettings::Get()->MaxPhysicsDeltaTime);
    const FName PelvisBone = FMythicCorpseConfig::Get().Bones.Pelvis;
    const FVector Travel = Rig.GetBoneLocation(PelvisBone) - Fall.Start;
    if (!Fall.bBraked && Travel.Size2D() >= Limits.MaxTravel - Limits.BrakeDistance) {
        Fall.bBraked = true;
        const FVector Outward = Travel.GetSafeNormal2D();
        for (const USkeletalBodySetup* Setup : Rig.GetPhysicsAsset()->SkeletalBodySetups) {
            auto* Limb = Setup ? Rig.GetBodyInstance(Setup->BoneName, false) : nullptr;
            if (!Limb || !Limb->IsInstanceSimulatingPhysics()) continue;
            const FVector Velocity = Limb->GetUnrealWorldVelocity();
            const double Speed = FVector::DotProduct(Velocity, Outward);
            if (Speed > 0.) Limb->SetLinearVelocity(Velocity - Outward * Speed * Limits.BrakeStrength, false);
        }
    }
    const auto* Pelvis = Rig.GetBodyInstance(PelvisBone);
    const bool bAsleep = Fall.Simulated >= FMythicCorpseConfig::Get().MinFallSeconds && Pelvis && !Pelvis->IsInstanceAwake();
    if (!bAsleep && Fall.Simulated < FMythicCorpseConfig::Get().MaxFallSeconds && Travel.Size2D() < Limits.MaxTravel
        && FPlatformTime::Seconds() - Fall.StartedAt < FMythicCorpseConfig::Get().MaxRealFallSeconds) return;
    Rig.DestroyComponent();
    Fall.Rig = nullptr;
    if (!StandsUpright(*Fall.Pose) || !BeginTopple(Fall)) MovePrompt(Body, Fall);
}

void UMythicCorpseFallSubsystem::FollowRig(FMythicCorpseFall& Fall) const {
    auto& Rig = *Fall.Rig;
    auto& Pose = *Fall.Pose;
    Pose.SetWorldTransform(Rig.GetComponentTransform());
    // Physics moves only the component space bones.
    const auto& Bones = Rig.GetComponentSpaceTransforms();
    const auto& Skeleton = Rig.GetSkeletalMeshAsset()->GetRefSkeleton();
    if (Bones.Num() == Skeleton.GetNum()) {
        Pose.BoneSpaceTransforms.SetNum(Bones.Num());
        for (int32 Bone = 0; Bone < Bones.Num(); ++Bone) {
            const int32 Parent = Skeleton.GetParentIndex(Bone);
            Pose.BoneSpaceTransforms[Bone] = Parent == INDEX_NONE ? Bones[Bone] : Bones[Bone].GetRelativeTransform(Bones[Parent]);
        }
    } else {
        Pose.CopyPoseFromSkeletalComponent(&Rig);
    }
    for (const auto& Fit : Fall.Fits) {
        auto& Bone = Pose.BoneSpaceTransforms[Fit.Bone];
        Bone.SetRotation(Fit.Turn * Bone.GetRotation());
        Bone.SetScale3D(Bone.GetScale3D() * Fit.Size);
    }
    ShowPose(Pose);
}

bool UMythicCorpseFallSubsystem::BeginTopple(FMythicCorpseFall& Fall) const {
    auto& Pose = *Fall.Pose;
    const auto& Bones = FMythicCorpseConfig::Get().Bones;
    const FVector Pivot = Pose.GetBoneLocation(Bones.Pelvis);
    const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
    const FCollisionQueryParams Probe(SCENE_QUERY_STAT(MythicCorpseTopple));
    const auto FindFloor = [this, &Statics, &Probe](const FVector& Point, FHitResult& Hit) {
        return GetWorld()->LineTraceSingleByObjectType(Hit, Point + FVector::UpVector * 35., Point - FVector::UpVector * 180., Statics, Probe)
            && Hit.ImpactNormal.Z > .65;
    };
    FHitResult Ground;
    if (!FindFloor(Pivot, Ground)) return false;

    const FVector HeadOffset = Pose.GetBoneLocation(Bones.Head) - Pivot;
    const auto Path = Fall.Motion.ResolvePresentation(FMythicCorpseConfig::Get().Throw);
    const FVector PelvisOffset((Pivot - Fall.Start) * FVector(1., 1., 0.));
    for (const double Heading : {0., 90., -90., 180.}) {
        const FVector Direction = FVector::VectorPlaneProject(Fall.Motion.FallDirection.RotateAngleAxis(Heading, FVector::UpVector),
            Ground.ImpactNormal).GetSafeNormal();
        if (Direction.IsNearlyZero()) continue;
        const FQuat Rotation = FQuat(Direction, FMath::DegreesToRadians(Path.GroundBankDegrees))
            * FQuat::FindBetweenNormals(HeadOffset.GetSafeNormal(), Direction);
        const FVector Shift(Direction.X * Path.GroundSlide, Direction.Y * Path.GroundSlide, 0.);
        const FVector Slide = (PelvisOffset + Shift).GetClampedToMaxSize(FMythicCorpseConfig::Get().Throw.MaxTravel) - PelvisOffset;
        const FVector Landing = Pivot + Slide;
        const FVector Head = Landing + Rotation.RotateVector(HeadOffset);
        FHitResult PelvisGround;
        FHitResult HeadGround;
        if (!FindFloor(Landing, PelvisGround) || !FindFloor(Head, HeadGround)) continue;
        double Rise = FMath::Max(PelvisGround.ImpactPoint.Z + 16. * Fall.Girth - Landing.Z, HeadGround.ImpactPoint.Z + 12. - Head.Z);
        for (const FName Foot : {Bones.LeftFoot, Bones.RightFoot}) {
            if (Pose.GetBoneIndex(Foot) == INDEX_NONE) continue;
            const FVector Sole = Landing + Rotation.RotateVector(Pose.GetBoneLocation(Foot) - Pivot);
            FHitResult FootGround;
            if (FindFloor(Sole, FootGround)) Rise = FMath::Max(Rise, FootGround.ImpactPoint.Z + 6. - Sole.Z);
        }
        const FVector Offset = FVector::UpVector * Rise;
        FHitResult Obstacle;
        if (Rise < -150. || Rise > 35.
            || (!Slide.IsNearlyZero() && GetWorld()->SweepSingleByObjectType(Obstacle, Pivot, Landing, FQuat::Identity, Statics,
                FCollisionShape::MakeSphere(12.f), Probe))
            || GetWorld()->SweepSingleByObjectType(Obstacle, Landing + Offset, Head + Offset, FQuat::Identity, Statics,
                FCollisionShape::MakeSphere(6.f), Probe)) continue;

        auto& Topple = Fall.Topple.Emplace();
        Topple.Start = Pose.GetComponentTransform();
        Topple.Rotation = Rotation;
        Topple.Pivot = Pivot;
        Topple.Slide = Slide;
        Topple.Rise = Rise;
        const FRandomStream Variation(static_cast<int32>(HashCombineFast(Fall.Motion.Seed, 0x723db1u)));
        Topple.Duration = Variation.FRandRange(.35f, .55f);
        const auto& Skeleton = Pose.GetSkinnedAsset()->GetRefSkeleton();
        const auto Bend = [&Pose, &Topple, &Skeleton](FName Name, const FVector& Axis, float Degrees) {
            const int32 Bone = Skeleton.FindBoneIndex(Name);
            const int32 Parent = Pose.BoneSpaceTransforms.IsValidIndex(Bone) ? Skeleton.GetParentIndex(Bone) : INDEX_NONE;
            if (Parent == INDEX_NONE) return;
            const FQuat Initial = Pose.BoneSpaceTransforms[Bone].GetRotation();
            const FVector LocalAxis = Pose.GetBoneTransform(Parent).GetRotation().UnrotateVector(Axis).GetSafeNormal();
            Topple.Joints.Add({Bone, Initial, (FQuat(LocalAxis, FMath::DegreesToRadians(Degrees)) * Initial).GetNormalized()});
        };
        const FVector Ahead = Pose.GetForwardVector();
        const FVector Side = Pose.GetRightVector();
        const int32 HitSide = Fall.Motion.ContactSide;
        const float Lead = HitSide ? FMath::Sign(float(HitSide)) : Variation.FRand() < .5f ? -1.f : 1.f;
        const float Uneven = Variation.FRandRange(8.f, 20.f) * Lead;
        const float Arms = Variation.FRandRange(16.f, 32.f);
        const float Knees = Variation.FRandRange(8.f, 19.f);
        Bend(Bones.Chest, Side, Variation.FRandRange(-8.f, 5.f));
        Bend(Bones.LeftUpperArm, Ahead, Arms + Uneven);
        Bend(Bones.RightUpperArm, Ahead, -Arms + Uneven);
        Bend(Bones.LeftForearm, Side, Variation.FRandRange(-12.f, 23.f));
        Bend(Bones.RightForearm, Side, Variation.FRandRange(-12.f, 23.f));
        Bend(Bones.LeftCalf, Side, Knees + Uneven * .45f);
        Bend(Bones.RightCalf, Side, Knees - Uneven * .45f);
        return true;
    }
    return false;
}

void UMythicCorpseFallSubsystem::MoveTopple(const FMythicEntityPresentationInstance& Body, FMythicCorpseFall& Fall, float DeltaSeconds) const {
    auto& Topple = Fall.Topple.GetValue();
    auto& Pose = *Fall.Pose;
    Topple.Elapsed += DeltaSeconds;
    const double Alpha = FMath::SmoothStep(0.f, Topple.Duration, Topple.Elapsed);
    const FQuat Rotation = FQuat::Slerp(FQuat::Identity, Topple.Rotation, Alpha);
    const double Angle = Topple.Rotation.GetAngle();
    // The pelvis sinks as the heels leave the ground.
    const double Drop = (1. - FMath::Cos(Angle * Alpha)) / (1. - FMath::Cos(Angle));
    const FVector Location = Topple.Pivot + Topple.Slide * Alpha + Rotation.RotateVector(Topple.Start.GetLocation() - Topple.Pivot)
        + FVector::UpVector * (Topple.Rise * Drop);
    Pose.SetWorldTransform(FTransform(Rotation * Topple.Start.GetRotation(), Location, Topple.Start.GetScale3D()));
    for (const auto& Joint : Topple.Joints) Pose.BoneSpaceTransforms[Joint.Bone].SetRotation(FQuat::Slerp(Joint.Initial, Joint.Target, Alpha));
    ShowPose(Pose);
    if (Topple.Elapsed < Topple.Duration) return;
    Fall.Topple.Reset();
    MovePrompt(Body, Fall);
}

void UMythicCorpseFallSubsystem::MovePrompt(const FMythicEntityPresentationInstance& Body, const FMythicCorpseFall& Fall) const {
    // A host decides for everybody, so the shared place of the body stays as it is.
    if (GetWorld()->IsNetMode(NM_ListenServer)) return;
    const FVector Pelvis = Fall.Pose->GetBoneLocation(FMythicCorpseConfig::Get().Bones.Pelvis);
    if (!Pelvis.ContainsNaN()) GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()->MoveBody(Body, Pelvis);
}
