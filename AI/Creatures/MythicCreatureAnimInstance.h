#pragma once

#include "Animation/AnimInstance.h"
#include "MythicCreatureAnimInstance.generated.h"

USTRUCT(BlueprintType)
struct FMythicCreatureGroundPlayback {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Ground playback") float IdleTime = 0.f;
    UPROPERTY(BlueprintReadOnly, Category="Ground playback") float GaitPhase = 0.f;
    UPROPERTY(BlueprintReadOnly, Category="Ground playback") float WalkWeight = 0.f;
    UPROPERTY(BlueprintReadOnly, Category="Ground playback") float RunWeight = 0.f;

    void UpdateWeights(float Speed, float WalkSpeed, float RunSpeed, float DeltaSeconds);
    float GaitWeight() const { return FMath::Lerp(WalkWeight, 1.f, RunWeight); }
    float RunShare() const { return GaitWeight() > UE_SMALL_NUMBER ? RunWeight / GaitWeight() : 0.f; }
};

UCLASS(Transient)
class UMythicCreatureAnimInstance final : public UAnimInstance {
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintPure, Category = "Mythic Creature|Grounding")
    int32 GetActiveGroundedLegCount() const;
    UFUNCTION(BlueprintPure, Category="Mythic Creature|Grounding")
    bool GetGroundPlayback(FMythicCreatureGroundPlayback& Out) const;
    bool SetGroundPlayback(const FMythicCreatureGroundPlayback& Pose);

private:
    virtual FAnimInstanceProxy *CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy *Proxy) override;
};
