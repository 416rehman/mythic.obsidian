#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityTraitBase.h"
#include "MythicNpcAgent.generated.h"

struct FMassEntityManager;
struct FMassEntityTemplate;
class UMythicLivingWorldSubsystem;

USTRUCT()
struct MYTHIC_API FMythicNpcAnimationFragment : public FMassFragment {
    GENERATED_BODY()

    FGameplayTag LocomotionSet;
    double StartedAt = 0.;
    uint32 Seed = 0;
    float Scale = 1.f;
    uint8 Coat = 0;
    EMythicSchedulePhase Activity = EMythicSchedulePhase::Idle;
    bool bMoving = false;
};

USTRUCT()
struct MYTHIC_API FMythicNpcFightFragment : public FMassFragment {
    GENERATED_BODY()

    FMythicEntityId Opponent;
    FMythicEntityId Focus;
    double RememberUntil = 0.;
    double LastStrike = 0.;
    double ApproachUntil = 0.;
    float Awareness = 0.f;
    float Pursuit = 0.f;
    float Reach = 0.f;
    float Temperament = 1.f;
    bool bAssessed = false;
    bool bHostile = false;
    bool bOrdered = false;
    bool bRanged = false;

    void Remember(const FMythicEntityId& Target, double Now, bool bOrder);
};

USTRUCT()
struct MYTHIC_API FMythicNpcAgentFragment : public FMassFragment {
    GENERATED_BODY()

    FVector Anchor = FVector::ZeroVector;
    FVector Destination = FVector::ZeroVector;
    FVector CombatGoal = FVector::ZeroVector;
    float RunSpeed = 0.f;
    bool bEngaged = false;
    bool bHold = false;
    double RetryAt = 0.;
    uint32 Request = 0;
    uint32 Walk = 0;
    float Speed = 0.f;
    float RoamRadius = 0.f;
    bool bTravel = false;
    bool bReplan = false;
    bool bQueued = false;

    bool WantsRoute(const FMythicNpcAnimationFragment& Animation) const {
        return bEngaged ? !bHold : bTravel || (RoamRadius > 0.f && Animation.Activity != EMythicSchedulePhase::Rest);
    }

    void Pursue(const FVector& Goal, float Radius, bool bStop) {
        if (!bEngaged || bHold != bStop || (!bStop && FVector::DistSquaredXY(CombatGoal, Goal) > FMath::Square(Radius))) {
            CombatGoal = Goal;
            bReplan = true;
        }
        bEngaged = true;
        bHold = bStop;
    }

    void TravelTo(const FVector& Point) {
        if (bTravel && Destination == Point) return;
        Destination = Point;
        bTravel = true;
        if (!bEngaged) bReplan = true;
    }
};

UCLASS()
class MYTHIC_API UMythicNpcAgentTrait final : public UMassEntityTraitBase {
    GENERATED_BODY()

    virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};

namespace MythicPedFactory {
    struct FAgentSite {
        FMassEntityHandle Entity;
        FVector Position;
    };

    bool SupportsAgents(const FMassEntityTemplate& Definition);
    void ActivateAgents(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, TConstArrayView<FAgentSite> Sites);
    void ReleaseAgents(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities);
}
