#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityTraitBase.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "MythicNpcAgent.generated.h"

struct FMassEntityManager;
struct FMythicDamageOriginRules;
struct FMassEntityTemplate;
class ALandscapeProxy;
class UMythicLivingWorldSubsystem;
class UMythicNpcKindDefinition;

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
    /** Whom they run from or keep an eye on. */
    FMythicEntityId Threat;
    /** Whom they stand by in a fight between others. */
    FMythicEntityId Ward;
    double RetreatUntil = 0.;
    double RememberUntil = 0.;
    double LastStrikeTurn = 0.;
    double ApproachUntil = 0.;
    float NaturalWindup = 0.f;
    float ThreatDecay = 0.f;
    int32 SightIndex = INDEX_NONE;
    float Awareness = 0.f;
    float Pursuit = 0.f;
    float Reach = 0.f;
    float Temperament = 1.f;
    float StartingPressure = 0.f;
    /** How much readier a person is to fight than to run, from -1 to 1. Zero for a kind that has no such character. */
    float Nerve = 0.f;
    /** How much readier a person is to fight than to care, from -1 to 1. A kind that knows nothing of mercy keeps the most. */
    float Ruthlessness = 1.f;
    EMythicEncounterMode Reaction = EMythicEncounterMode::Idle;
    bool bAssessed = false;
    bool bYoung = false;
    bool bOrdered = false;
    bool bRanged = false;

    void Order(const FMythicEntityId& Target, double Now);
    /** Ends a fight with somebody whom the law is done with. */
    void Forgive(const FMythicEntityId& Target);
    void RememberWound(const FMythicEntityId& Victim, const FMythicEntityId& Attacker,
        const FMythicDamageOriginRules& Origin, float HealthLost, double Now);
    void RememberHit(const FMythicEntityId& Target, double Now, float Strength, float Duration);
    /** From zero for a coward to one. */
    float FindCourage() const { return FMath::Clamp(.5f * (1.f + Nerve), 0.f, 1.f); }
    float ThreatAt(double Now) const {
        return Focus.IsValid() && RememberUntil > Now ? static_cast<float>(RememberUntil - Now) * ThreatDecay : 0.f;
    }
};

/** Whether an NPC waits for a trace of the surface under its feet. */
enum class EMythicFloorCheck : uint8 { None, Wanted, Queued };

struct MYTHIC_API FMythicNpcFloor {
    FVector Contact = FVector::ZeroVector;
    FVector3f Normal = FVector3f::UpVector;
    double NavigationZ = 0.;
    TWeakObjectPtr<ALandscapeProxy> Terrain;
    bool bSampled = false;
    bool bPrecise = false;
    EMythicFloorCheck Check = EMythicFloorCheck::None;
    bool bMoving = false;

    void Reset(const FVector& Feet) {
        *this = {};
        Contact = Feet;
        NavigationZ = Feet.Z;
    }

    double HeightAt(const FVector& Point) const {
        const auto Delta = Contact - Point;
        return Contact.Z + (Delta.X * Normal.X + Delta.Y * Normal.Y) / Normal.Z;
    }
};

enum class EMythicNpcJump : uint8 { Grounded, Requested, CheckBarrier, Airborne };

USTRUCT()
struct MYTHIC_API FMythicNpcAgentFragment : public FMassFragment {
    GENERATED_BODY()

    FMythicNpcFloor Floor;
    FVector Anchor = FVector::ZeroVector;
    FVector Destination = FVector::ZeroVector;
    FVector CombatGoal = FVector::ZeroVector;
    float RunSpeed = 0.f;
    float StrideScale = 1.f;
    float SpeedMultiplier = 1.f;
    float JumpHeight = 0.f;
    EMythicNpcJump Jump = EMythicNpcJump::Grounded;
    bool bEngaged = false;
    bool bEscaping = false;
    bool bHold = false;
    bool bInParty = false;
    bool bConversing = false;
    /** Set while the NPC is on its way to use something, or at a place that it uses. Its routine waits. */
    bool bErrand = false;
    /** Set while the NPC dashes for something under threat. The fight waits until it is there. */
    bool bUrgent = false;
    /** Set while the NPC runs to an errand that matters to it. */
    bool bHurries = false;
    /** No route led to the last destination. */
    bool bNoRoute = false;
    /** A closed door lies on the route. */
    bool bDoorAhead = false;
    FVector Door = FVector::ZeroVector;
    /** Until then a locked door is no way through. */
    double LockedOutUntil = 0.;
    double SpeedValidUntil = MAX_dbl;
    double RetryAt = 0.;
    /** Until then the NPC stands and looks where it noticed something, unless a fight comes first. */
    double WatchUntil = 0.;
    uint32 Request = 0;
    uint32 Walk = 0;
    float Speed = 0.f;
    float RoamRadius = 0.f;
    bool bTravel = false;
    bool bReplan = false;
    bool bQueued = false;
    bool bRefresh = false;
    bool bRunning = false;
    float BlockedTime = 0.f;
    float ProgressAt = 0.f;

    float GaitSpeed() const { return FMath::Max(Speed, RunSpeed); }
    float Pace(bool bRuns) const { return (bRuns ? GaitSpeed() : Speed) * SpeedMultiplier; }
    float TopSpeed() const { return Pace(true); }
    float GaitScale() const { return StrideScale * SpeedMultiplier; }

    bool IsAirborne() const { return Jump == EMythicNpcJump::Airborne; }
    bool WantsJump() const { return Jump == EMythicNpcJump::Requested || Jump == EMythicNpcJump::CheckBarrier; }
    bool CanPauseForTalk() const { return !bEngaged && !bEscaping && !IsAirborne(); }
    bool IsWatching(double Now) const { return Now < WatchUntil && CanPauseForTalk(); }

    bool RequestJump(bool bCheckBarrier) {
        if (Jump != EMythicNpcJump::Grounded || JumpHeight <= 0.f || !Floor.bPrecise || TopSpeed() <= 0.f) return false;
        Jump = bCheckBarrier ? EMythicNpcJump::CheckBarrier : EMythicNpcJump::Requested;
        return true;
    }

    bool WithinPursuitRange(const FVector& Center, float TerritoryRadius, float LoseSightRadius) const {
        const FVector2D Here(Center);
        const FVector2D Origin = bTravel
            ? FMath::ClosestPointOnSegment2D(Here, FVector2D(Anchor), FVector2D(Destination))
            : FVector2D(Anchor);
        return FVector2D::DistSquared(Here, Origin) <= FMath::Square(FMath::Max(TerritoryRadius, RoamRadius) + LoseSightRadius);
    }

    bool WantsRoute(const FMythicNpcAnimationFragment& Animation) const {
        if (TopSpeed() <= 0.f) return false;
        if (bEngaged) return !bHold;
        if (bEscaping) return true;
        return !bConversing && (bTravel || (!bErrand && !bInParty && RoamRadius > 0.f && Animation.Activity != EMythicSchedulePhase::Rest));
    }

    /** Somebody who does not roam belongs at one spot. Radius says how far from it still counts as being there. */
    bool IsAwayFromPost(const FVector& Feet, float Radius) const {
        return RoamRadius <= 0.f && GaitSpeed() > 0.f && !bTravel && !bErrand && !bInParty && !bConversing && !bEngaged && !bEscaping
            && FVector::DistSquaredXY(Feet, Anchor) > FMath::Square(Radius);
    }

    float RouteSpeed() const { return Pace(bRunning); }

    // A different intent stops the old action. A moving destination leaves a valid corridor usable until its reply.
    void SetCombatGoal(const FVector& Goal, bool bChangeIntent) {
        CombatGoal = Goal;
        if (bChangeIntent) bReplan = true;
        else bRefresh = true;
    }

    void Pursue(const FVector& Goal, float Radius, bool bStop) {
        const bool bChangeIntent = !bEngaged || bHold != bStop;
        if (bChangeIntent || (!bStop && FVector::DistSquaredXY(CombatGoal, Goal) > FMath::Square(Radius))) {
            SetCombatGoal(Goal, bChangeIntent);
        }
        bEngaged = true;
        bEscaping = false;
        bHold = bStop;
    }

    void TravelTo(const FVector& Point) {
        if (bTravel && Destination == Point) return;
        Destination = Point;
        bTravel = true;
        bNoRoute = false;
        if (!bEngaged && !bEscaping) bReplan = true;
    }
};

UCLASS()
class MYTHIC_API UMythicNpcAgentTrait final : public UMassEntityTraitBase {
    GENERATED_BODY()

    virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};

namespace MythicNpcSpawner {
    struct FAgentSite {
        FMassEntityHandle Entity;
        FVector Position;
        FVector3f FloorNormal = FVector3f::ZeroVector;
        TWeakObjectPtr<ALandscapeProxy> Terrain;

    void SetFloor(FMythicNpcFloor& Floor) const {
        const auto Check = Floor.Check;
        Floor.Reset(Position);
        Floor.Check = Check;
        if (FloorNormal.IsZero()) return;
        Floor.Normal = FloorNormal;
        Floor.Terrain = Terrain;
        Floor.bSampled = Floor.bPrecise = true;
    }
    };

    /** The build an NPC was born with. It follows from who it is, so it is the same with and without an agent. */
    struct FBuild {
        /** Stays at its defaults for a kind without a habitat. */
        FMythicNpcIndividual Individual;
        uint32 Seed = 0;
        float Scale = 1.f;
        uint8 Coat = 0;
    };
    FBuild ResolveBuild(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
        const UMythicNpcKindDefinition& Kind);

    bool SupportsAgents(const FMassEntityTemplate& Definition);
    bool CanIntroduce(const FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living,
        FMassEntityHandle Entity, const FMythicIdentityFragment& Identity, const FVector& Feet);
    void ActivateAgents(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, TConstArrayView<FAgentSite> Sites);
    void ReleaseAgents(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities);
    /** Combat strength of an unhurt NPC, for judging a fight before the first blow. */
    float EstimatePressure(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);
}
