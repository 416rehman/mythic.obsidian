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
    EMythicSchedulePhase Activity = EMythicSchedulePhase::Idle;
    bool bMoving = false;
};

USTRUCT()
struct MYTHIC_API FMythicNpcAgentFragment : public FMassFragment {
    GENERATED_BODY()

    FVector Anchor = FVector::ZeroVector;
    FVector Destination = FVector::ZeroVector;
    double RetryAt = 0.;
    uint32 Request = 0;
    uint32 Walk = 0;
    float Speed = 0.f;
    float RoamRadius = 0.f;
    bool bTravel = false;
    bool bReplan = false;
    bool bQueued = false;

    void TravelTo(const FVector& Point) {
        if (bTravel && Destination == Point) return;
        Destination = Point;
        bTravel = true;
        bReplan = true;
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
