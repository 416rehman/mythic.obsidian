#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicCorpseFallSubsystem.generated.h"

class UPoseableMeshComponent;
class USkeletalMesh;
class UMythicAppearanceMeshComponent;
class USkeletalMeshComponent;
struct FMythicNpcFrame;
struct FMythicNpcView;

/** A joint that bends while an upright body tips over. */
struct FMythicFallJoint {
    int32 Bone = INDEX_NONE;
    FQuat Initial = FQuat::Identity;
    FQuat Target = FQuat::Identity;
};

/** The way a body that the physics left standing tips over onto the ground. */
struct FMythicTopple {
    FTransform Start;
    FQuat Rotation = FQuat::Identity;
    FVector Pivot = FVector::ZeroVector;
    FVector Slide = FVector::ZeroVector;
    double Rise = 0.;
    float Duration = 0.f;
    float Elapsed = 0.f;
    TArray<FMythicFallJoint> Joints;
};

/** What makes one bone of a fallen person as long, wide and turned as it was in the crowd. */
struct FMythicFallFit {
    int32 Bone = INDEX_NONE;
    FQuat Turn = FQuat::Identity;
    FVector Size = FVector::OneVector;

    /** Reads leg length and arm clearance from the layer that gives them to the crowd. */
    static TArray<FMythicFallFit> For(const FMythicNpcFrame& Frame, USkeletalMesh& Mesh);
};

/** One person's body on this machine, from the lethal hit until the player walks away from it. */
USTRUCT()
struct FMythicCorpseFall {
    GENERATED_BODY()

    /** The hidden rig that the physics moves. Null once the body lies still. */
    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> Rig;

    /** Shows the pose of the rig with the proportions of this person, and keeps it once the body lies still. */
    UPROPERTY(Transient)
    TObjectPtr<UPoseableMeshComponent> Pose;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicAppearanceMeshComponent>> Parts;

    FMythicCorpseMotion Motion;
    TOptional<FMythicTopple> Topple;
    TArray<FMythicFallFit> Fits;
    FVector Start = FVector::ZeroVector;
    double StartedAt = 0.;
    float Simulated = 0.f;
    /** Thickness of the body next to the mesh of its rig. */
    float Girth = 1.f;
    bool bBraked = false;

    bool IsMoving() const { return Rig || Topple; }
    void Destroy();
};

/**
 * Throws the bodies of people who die near a local player with physics. Every machine plays its own version, and the body
 * stays where the server laid it for every rule. Bodies that are far away, late or too many play the shared death animation.
 */
UCLASS()
class MYTHIC_API UMythicCorpseFallSubsystem final : public UTickableWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual bool IsTickable() const override { return !Falls.IsEmpty() || !Waiting.IsEmpty(); }
    virtual TStatId GetStatId() const override;

    void Show(const FMythicEntityPresentationInstance& Body) { Waiting.AddUnique(Body); }
    void Hide(const FMythicEntityPresentationInstance& Body);
    /** True while this body is drawn here and not with the crowd. */
    bool IsShown(const FMythicEntityPresentationInstance& Body) const { return Falls.Contains(Body); }

private:
    double GetViewDistanceSquared(const FVector& Location) const;
    bool Begin(const FMythicNpcView& View, FMythicCorpseFall& Fall) const;
    bool Dress(const FMythicNpcFrame& Frame, FMythicCorpseFall& Fall) const;
    void Simulate(const FMythicEntityPresentationInstance& Body, FMythicCorpseFall& Fall, float DeltaSeconds) const;
    void FollowRig(FMythicCorpseFall& Fall) const;
    bool BeginTopple(FMythicCorpseFall& Fall) const;
    void MoveTopple(const FMythicEntityPresentationInstance& Body, FMythicCorpseFall& Fall, float DeltaSeconds) const;
    /** Puts the prompt over the place where the body came to rest on this machine. */
    void MovePrompt(const FMythicEntityPresentationInstance& Body, const FMythicCorpseFall& Fall) const;

    UPROPERTY(Transient)
    TMap<FMythicEntityPresentationInstance, FMythicCorpseFall> Falls;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UObject>> Loaded;

    TArray<FMythicEntityPresentationInstance> Waiting;
};
