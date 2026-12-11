#include "AI/Creatures/MythicCreatureAnimInstance.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/Creatures/MythicCreatureGrounding.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNode_SequencePlayer.h"
#include "Animation/AnimSequenceBase.h"
#include "AnimNodes/AnimNode_TwoWayBlend.h"

void FMythicCreatureGroundPlayback::UpdateWeights(float Speed, float WalkSpeed, float RunSpeed, float DeltaSeconds) {
    const float WalkBlend = FMath::SmoothStep(WalkSpeed * .08f, WalkSpeed * .45f, Speed);
    const float RunBlend = FMath::SmoothStep(WalkSpeed, FMath::Lerp(WalkSpeed, RunSpeed, .65f), Speed);
    WalkWeight = FMath::FInterpTo(WalkWeight, WalkBlend, DeltaSeconds, 14.f);
    RunWeight = FMath::FInterpTo(RunWeight, RunBlend, DeltaSeconds, 10.f);
}

namespace {
const FName GaitSyncGroup(TEXT("CreatureGait"));

class FMythicCreatureAnimProxy final : public FAnimInstanceProxy {
public:
    explicit FMythicCreatureAnimProxy(UAnimInstance *Instance) : FAnimInstanceProxy(Instance) {
        IdleWalk.A.SetLinkNode(&Idle);
        IdleWalk.B.SetLinkNode(&Walk);
        Locomotion.A.SetLinkNode(&IdleWalk);
        Locomotion.B.SetLinkNode(&Run);
        Body.A.SetLinkNode(&Locomotion);
        Body.B.SetLinkNode(&Strike);
        Grounding.Source.SetLinkNode(&Body);
        Walk.SetGroupName(GaitSyncGroup);
        Walk.SetGroupMethod(EAnimSyncMethod::SyncGroup);
        Run.SetGroupName(GaitSyncGroup);
        Run.SetGroupMethod(EAnimSyncMethod::SyncGroup);
        Strike.SetLoopAnimation(false);
        Strike.SetPlayRate(0.0f);
    }

    int32 GetActiveGroundedLegCount() const { return Grounding.GetActiveLegCount(); }
    bool ReadGroundPlayback(FMythicCreatureGroundPlayback& Out) const {
        if (!CanSharePlayback()) return false;
        Out.IdleTime = Idle.GetAccumulatedTime();
        Out.WalkWeight = IdleWalk.Alpha;
        Out.RunWeight = Locomotion.Alpha;
        const auto& Leader = Out.RunShare() > .5f ? Run : Walk;
        const float Length = Leader.GetSequence()->GetPlayLength();
        if (Length <= UE_SMALL_NUMBER) return false;
        Out.GaitPhase = FMath::Frac(Leader.GetAccumulatedTime() / Length);
        return true;
    }
    bool ApplyGroundPlayback(const FMythicCreatureGroundPlayback& Pose) {
        if (!CanSharePlayback()) return false;
        Idle.SetAccumulatedTime(FMath::Fmod(Pose.IdleTime, FMath::Max(Idle.GetSequence()->GetPlayLength(), UE_SMALL_NUMBER)));
        Walk.SetAccumulatedTime(Pose.GaitPhase * Walk.GetSequence()->GetPlayLength());
        Run.SetAccumulatedTime(Pose.GaitPhase * Run.GetSequence()->GetPlayLength());
        IdleWalk.Alpha = Pose.WalkWeight;
        Locomotion.Alpha = Pose.RunWeight;
        return true;
    }

private:
    bool CanSharePlayback() const {
        return Idle.GetSequence() && Walk.GetSequence() && Run.GetSequence() && Body.Alpha <= UE_KINDA_SMALL_NUMBER;
    }

    virtual FAnimNode_Base *GetCustomRootNode() override { return &Grounding; }

    virtual void InitializeObjects(UAnimInstance *Instance) override {
        FAnimInstanceProxy::InitializeObjects(Instance);
        if (const auto *Creature = Cast<AMythicCreatureCharacter>(Instance->TryGetPawnOwner())) {
            Idle.SetSequence(Creature->GetIdleAnimation());
            Walk.SetSequence(Creature->GetWalkAnimation());
            Run.SetSequence(Creature->GetRunAnimation());
            Strike.SetSequence(Creature->GetStrikeAnimation());
            Grounding.SetMesh(*Creature->GetMesh());
        }
    }

    virtual void PreUpdate(UAnimInstance *Instance, float DeltaSeconds) override {
        FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
        const auto *Creature = Cast<AMythicCreatureCharacter>(Instance->TryGetPawnOwner());
        if (!Creature) {
            return;
        }

        const float Speed = static_cast<float>(Creature->GetVelocity().Size2D());
        const float WalkSpeed = Creature->GetAnimationWalkSpeed();
        const float RunSpeed = FMath::Max(WalkSpeed + 1.0f, Creature->GetAnimationRunSpeed());
        FMythicCreatureGroundPlayback Pose;
        Pose.WalkWeight = IdleWalk.Alpha;
        Pose.RunWeight = Locomotion.Alpha;
        Pose.UpdateWeights(Speed, WalkSpeed, RunSpeed, DeltaSeconds);
        IdleWalk.Alpha = Pose.WalkWeight;
        Locomotion.Alpha = Pose.RunWeight;
        Walk.SetPlayRate(FMath::Clamp(Speed / WalkSpeed, 0.0f, 2.25f));
        Run.SetPlayRate(FMath::Clamp(Speed / RunSpeed, 0.0f, 1.45f));

        const float StrikeTime = Creature->GetStrikePresentationTime();
        const float Length = Creature->GetStrikeLength();
        if (StrikeTime >= 0.0f && StrikeTime < Length) {
            Strike.SetAccumulatedTime(StrikeTime);
            Body.Alpha = FMath::Clamp(FMath::Min(StrikeTime / 0.12f, (Length - StrikeTime) / 0.18f), 0.0f, 1.0f);
        } else {
            Body.Alpha = 0.0f;
        }
        Grounding.Sample(*Creature, *Creature->GetMesh(), DeltaSeconds, Body.Alpha);
    }

    FAnimNode_SequencePlayer_Standalone Idle;
    FAnimNode_SequencePlayer_Standalone Walk;
    FAnimNode_SequencePlayer_Standalone Run;
    FAnimNode_SequencePlayer_Standalone Strike;
    FAnimNode_TwoWayBlend IdleWalk;
    FAnimNode_TwoWayBlend Locomotion;
    FAnimNode_TwoWayBlend Body;
    FMythicCreatureGrounding Grounding;
};
}

int32 UMythicCreatureAnimInstance::GetActiveGroundedLegCount() const {
    return GetProxyOnGameThread<FMythicCreatureAnimProxy>().GetActiveGroundedLegCount();
}

bool UMythicCreatureAnimInstance::GetGroundPlayback(FMythicCreatureGroundPlayback& Out) const {
    return GetProxyOnGameThread<FMythicCreatureAnimProxy>().ReadGroundPlayback(Out);
}

bool UMythicCreatureAnimInstance::SetGroundPlayback(const FMythicCreatureGroundPlayback& Pose) {
    return GetProxyOnGameThread<FMythicCreatureAnimProxy>().ApplyGroundPlayback(Pose);
}

FAnimInstanceProxy *UMythicCreatureAnimInstance::CreateAnimInstanceProxy() {
    return new FMythicCreatureAnimProxy(this);
}

void UMythicCreatureAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy *Proxy) {
    delete static_cast<FMythicCreatureAnimProxy *>(Proxy);
}
