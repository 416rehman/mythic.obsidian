#include "AI/Creatures/MythicCreatureAIController.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISense_Damage.h"
#include "TimerManager.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/LivingWorld/Creatures/CreatureAggressionTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
constexpr int32 MaxDecisionCandidates = 12;

struct FCreatureCandidate {
    APawn *Pawn = nullptr;
    const AMythicCreatureCharacter *Animal = nullptr;
    const AMythicCreatureAIController *Controller = nullptr;
    FMythicEntityId Id;
    FVector Position = FVector::ZeroVector;
    FMythicCreatureInteraction Interaction;
    FMythicEncounterCondition Condition;
    float Distance = 0.0f;
    float Proximity = 0.0f;
    float Approach = 0.0f;
    float Strength = 0.0f;
    bool bSeen = false;
    bool bHitUs = false;
    bool bHitAlly = false;
    bool bOrdered = false;
    bool bReportedThreat = false;
    bool bPackMate = false;
    bool bThreatening = false;
    bool bReadyAlly = false;

    float PriorityDistance(float AllyStruckScale) const {
        return bHitUs || bOrdered ? 0.0f : bHitAlly ? Distance * AllyStruckScale : Distance;
    }
};

struct FCreatureChoice {
    const FCreatureCandidate *Target = nullptr;
    FMythicEncounterUtilityChoice Action;
    FMythicEncounterAssessment Assessment;
    float FriendlyStrength = 0.0f;
    float OpposingStrength = 0.0f;
};

APawn *GetTargetPawn(AActor *Actor) {
    if (auto *Controller = Cast<AController>(Actor)) {
        return Controller->GetPawn();
    }
    return Cast<APawn>(Actor);
}

FMythicEntityId GetTargetEntityId(const APawn *Pawn) {
    const auto *Presentation = Pawn ? Pawn->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
    return Presentation ? Presentation->GetAuthorityEntityId() : FMythicEntityId{};
}

const UMythicEntityPresentationComponent *GetAvailableTargetPresentation(const APawn *Pawn) {
    if (!IsValid(Pawn) || Pawn->IsHidden() || !Pawn->GetActorEnableCollision()) {
        return nullptr;
    }
    const auto *Presentation = Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!Presentation || !Presentation->GetPublicIdentitySnapshot().IsActive()) {
        return nullptr;
    }
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    return Life && !Life->IsDead() && !Life->IsDowned() && Life->GetHealth() > 0.0f ? Presentation : nullptr;
}

bool IsPackMate(const AMythicCreatureCharacter &Creature, const AMythicCreatureCharacter *Other) {
    return Other && Creature.GetPackId() != 0 && Creature.GetPackId() == Other->GetPackId()
        && Creature.GetSpeciesId() == Other->GetSpeciesId();
}

bool IsAttack(EMythicEncounterMode Mode) {
    return Mode == EMythicEncounterMode::Hunt || Mode == EMythicEncounterMode::Defend
        || Mode == EMythicEncounterMode::Contest;
}

bool IsRetreat(EMythicEncounterMode Mode) {
    return Mode == EMythicEncounterMode::Flee || Mode == EMythicEncounterMode::Avoid;
}

void StopPathKeepingVelocity(AAIController &Controller) {
    if (auto *Path = Controller.GetPathFollowingComponent(); Path && Path->GetStatus() != EPathFollowingStatus::Idle) {
        Path->AbortMove(Controller, FPathFollowingResultFlags::MovementStop, FAIRequestID::CurrentRequest,
            EPathFollowingVelocityMode::Keep);
    }
}
}

FMythicEncounterUtilityChoice ChooseMythicEncounterUtility(const FMythicEncounterUtilityInput &Input, const FMythicEncounterTuning &Tuning) {
    using Mode = EMythicEncounterMode;
    const FMythicEncounterUtilityTuning &Rules = Tuning.Utility;
    const bool bUnderAttack = Input.bHitUs || Input.bHitAlly || (Input.bThreatening && Input.Proximity >= Rules.UnderAttackProximity);
    const float Intrusion = Input.bHomeIntrusion ? Rules.IntrusionStake + Rules.IntrusionStakePerAggression * Input.Aggression : 0.0f;
    const float Defense = Input.bOrdered ? Rules.OrderedStake : Input.bHitUs ? Rules.StruckStake : Input.bHitAlly ? Rules.AllyStruckStake
        : bUnderAttack ? Rules.UnderAttackStake : 0.0f;
    const float Stake = FMath::Max(Intrusion, Defense);
    const float Interest = FMath::Max3(Input.Threat, Input.Competition, Stake);
    const float Approach = Input.Approach * Interest;
    const float Resolve = Rules.ResolveWeight * Stake * Input.Readiness * FMath::Max(0.0f, Input.Advantage + Rules.ResolveAdvantageOffset);
    const float Danger = Input.Risk * (Rules.DangerRiskBase + Rules.DangerRiskPerProximity * Input.Proximity
            + Rules.DangerRiskPerFatigue * (1.0f - Input.Readiness)) + Rules.DangerPerApproach * Approach
        + (Input.bThreatening ? Rules.DangerWhenThreatened : 0.0f) + (Input.bHitUs ? Rules.DangerWhenStruck : 0.0f)
        + (Input.bHitAlly ? Rules.DangerWhenAllyStruck : 0.0f) + (Input.bReported ? Rules.DangerWhenReported : 0.0f) - Resolve;
    FMythicEncounterUtilityChoice Choice{Mode::Idle, Rules.MinimumInterest, Stake};
    const auto Consider = [&](Mode CandidateMode, float Utility) {
        const float Score = Utility + (Utility > Rules.MinimumInterest && CandidateMode == Input.PreviousMode ? Rules.TargetCommitment : 0.0f);
        if (Score > Choice.Utility) {
            Choice = {CandidateMode, Score, Stake};
        }
    };

    if (Interest > 0.0f || Input.bReported) {
        if (Danger >= Rules.FleeDanger) {
            Consider(Mode::Flee, Danger);
        } else if (Danger >= Rules.AvoidDanger) {
            Consider(Mode::Avoid, Rules.AvoidUtilityScale * Danger + Rules.AvoidUtilityBias);
        }
        if (Input.bSeen || Input.bOrdered) {
            Consider(Mode::Watch, Rules.WatchInterestWeight * (Input.Threat + Input.Competition)
                * FMath::Lerp(Rules.WatchProximityFloor, 1.0f, Input.Proximity) + Rules.WatchApproachWeight * Approach
                + Rules.WatchStakeWeight * Stake + Rules.WatchRiskWeight * Input.Risk + (Input.bOrdered ? Rules.MinimumInterest : 0.0f));
        }
    }
    if (!Input.bCanEngage || !Input.bSeen) {
        return Choice;
    }

    const float Drive = Input.Temperament * Input.Readiness;
    if (Input.Predation > 0.0f && Input.Hunger >= Rules.HuntMinimumHunger) {
        const float Opportunity = Input.Predation * FMath::Lerp(Rules.HuntHungerFloor, 1.0f, Input.Hunger)
            * FMath::Lerp(Rules.HuntProximityFloor, 1.0f, Input.Proximity);
        Consider(Mode::Hunt, Opportunity * Drive + Rules.HuntAdvantageWeight * Input.Advantage - Rules.HuntRiskWeight * Input.Risk);
    }
    if (Intrusion > 0.0f && Input.Competition > 0.0f
        && (Input.Proximity >= Rules.ContestMinimumProximity || Approach >= Rules.ContestMinimumApproach)) {
        const float Opportunity = Intrusion * (Rules.ContestCompetitionBase + Rules.ContestCompetitionWeight * Input.Competition)
            * FMath::Lerp(Rules.ContestProximityFloor, 1.0f, Input.Proximity);
        Consider(Mode::Contest, Opportunity * Drive + Rules.ContestAdvantageWeight * Input.Advantage - Rules.ContestRiskWeight * Input.Risk);
    }
    if (Defense > 0.0f) {
        Consider(Mode::Defend, Defense * FMath::Lerp(Rules.DefendProximityFloor, 1.0f, Input.Proximity) * Drive
            + Rules.DefendAdvantageWeight * Input.Advantage - Rules.DefendRiskWeight * Input.Risk
            + (Input.bOrdered ? Rules.DefendOrderedBonus : 0.0f));
    }
    return Choice;
}

AMythicCreatureAIController::AMythicCreatureAIController() {
    SightConfig->DetectionByAffiliation.bDetectNeutrals = true;
    SightConfig->DetectionByAffiliation.bDetectFriendlies = true;
    AIPerception->ConfigureSense(*SightConfig);
}

void AMythicCreatureAIController::OnPossess(APawn *InPawn) {
    Super::OnPossess(InPawn);
    auto *Creature = Cast<AMythicCreatureCharacter>(InPawn);
    if (!HasAuthority() || !Creature) {
        return;
    }
    GetWorldTimerManager().ClearTimer(IdleTimerHandle);
    RoamOrigin = Creature->GetActorLocation();
    NextRoamAt = GetWorld()->GetTimeSeconds() + FMath::FRandRange(1.0f, 4.0f);
    OrientForMovement(*Creature);
    const FMythicEntityId Id = GetTargetEntityId(Creature);
    BehaviorRandom.Initialize(Id.IsValid() ? GetTypeHash(Id) : GetUniqueID());
    const FMythicEncounterUtilityTuning &Rules = MythicEncounter::GetTuning().Utility;
    ScheduleBehavior(BehaviorRandom.FRandRange(Rules.FirstAwarenessDelay, Rules.AwarenessInterval));
}

void AMythicCreatureAIController::OnUnPossess() {
    GetWorldTimerManager().ClearTimer(BehaviorTimer);
    if (auto *Creature = Cast<AMythicCreatureCharacter>(GetPawn())) {
        CommitBehavior(*Creature, EMythicEncounterMode::Idle, nullptr, 0.0f);
        OrientForMovement(*Creature);
    }
    if (AIPerception) {
        AIPerception->ForgetAll();
    }
    RecentAggressor.Reset();
    OrderedTarget.Reset();
    BehaviorTarget.Reset();
    BehaviorTargetId = {};
    RecentAggressorId = {};
    OrderedTargetId = {};
    AggressorUntil = 0.0;
    OrderUntil = 0.0;
    FleeMemoryUntil = 0.0;
    BehaviorCandidateCount = 0;
    LastBehaviorHunger = 0.0f;
    Super::OnUnPossess();
}

void AMythicCreatureAIController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(BehaviorTimer);
    }
    Super::EndPlay(EndPlayReason);
}

void AMythicCreatureAIController::ScheduleBehavior(float Delay) {
    FTimerManager &Timers = GetWorldTimerManager();
    const float Remaining = Timers.GetTimerRemaining(BehaviorTimer);
    if (Remaining < 0.0f || Remaining > Delay) {
        Timers.SetTimer(BehaviorTimer, this, &ThisClass::EvaluateBehavior, Delay);
    }
}

void AMythicCreatureAIController::ReleasePlayerTarget(APawn &Player) {
    if (OrderedTarget.Get() == &Player) {
        OrderedTarget.Reset();
        OrderedTargetId = {};
        OrderUntil = 0.;
    }
    if (RecentAggressor.Get() == &Player) {
        RecentAggressor.Reset();
        RecentAggressorId = {};
        AggressorUntil = 0.;
    }
    if (BehaviorTarget.Get() == &Player) {
        if (auto *Creature = Cast<AMythicCreatureCharacter>(GetPawn())) {
            const auto Mode = Creature->IsConfined() ? EMythicEncounterMode::Confined : EMythicEncounterMode::Idle;
            CommitBehavior(*Creature, Mode, nullptr, 0.f);
            OrientForMovement(*Creature);
        }
    }
    Super::ReleasePlayerTarget(Player);
}

void AMythicCreatureAIController::HandlePerceivedActor(AActor &Actor, const FAIStimulus &Stimulus) {
    APawn *Perceived = GetTargetPawn(&Actor);
    if (Perceived && Stimulus.WasSuccessfullySensed() && Stimulus.Type == UAISense::GetSenseID<UAISense_Damage>()) {
        RecentAggressor = Perceived;
        RecentAggressorId = GetTargetEntityId(Perceived);
        RecentAggressorLocation = Perceived->GetActorLocation();
        AggressorUntil = GetWorld()->GetTimeSeconds() + MythicEncounter::GetTuning().Assessment.StruckMemorySeconds;
        ScheduleBehavior(0.05f);
        return;
    }
    if (&Actor == BehaviorTarget.Get() || (Stimulus.WasSuccessfullySensed() && GetAvailableTargetPresentation(Perceived))) {
        ScheduleBehavior(0.12f);
    }
}

void AMythicCreatureAIController::ForceEngageTarget(AActor *Target) {
    APawn *TargetPawn = GetTargetPawn(Target);
    if (!HasAuthority() || bEncounterCombatEnded || TargetPawn == GetPawn() || !GetAvailableTargetPresentation(TargetPawn)) {
        return;
    }
    OrderedTarget = TargetPawn;
    OrderedTargetId = GetTargetEntityId(TargetPawn);
    OrderLocation = TargetPawn->GetActorLocation();
    OrderUntil = GetWorld()->GetTimeSeconds() + MythicEncounter::GetTuning().Utility.OrderMemorySeconds;
    ScheduleBehavior(0.05f);
}

void AMythicCreatureAIController::EvaluateBehavior() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureBehavior_Evaluate);
    auto *Creature = Cast<AMythicCreatureCharacter>(GetPawn());
    if (!Creature || !Creature->LifeComponent || Creature->LifeComponent->IsDead()) {
        return;
    }
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const FMythicEncounterUtilityTuning &Rules = Tuning.Utility;
    // The firing timer reports 0 remaining, so ScheduleBehavior would keep it and schedule nothing.
    GetWorldTimerManager().ClearTimer(BehaviorTimer);
    ScheduleBehavior(Rules.AwarenessInterval + BehaviorRandom.FRandRange(-Rules.AwarenessJitter, Rules.AwarenessJitter));
    if (Creature->IsHidden() || !Creature->GetActorEnableCollision() || Creature->IsConfined()) {
        const auto Mode = Creature->IsConfined() ? EMythicEncounterMode::Confined : EMythicEncounterMode::Idle;
        CommitBehavior(*Creature, Mode, nullptr, 0.0f);
        StopPathKeepingVelocity(*this);
        return;
    }

    RefreshLiveCell();
    const double Now = GetWorld()->GetTimeSeconds();
    if (bEncounterCombatEnded) {
        if (Behavior != EMythicEncounterMode::Roam || GetMoveStatus() != EPathFollowingStatus::Moving) {
            CommitBehavior(*Creature, EMythicEncounterMode::Idle, nullptr, 0.0f);
            TryRoam(*Creature, Now);
        }
        return;
    }

    const float StrikeTime = Creature->GetStrikePresentationTime();
    if (StrikeTime >= 0.0f && StrikeTime < Creature->GetStrikeLength()) {
        return;
    }

    const UGameInstance *GameInstance = GetWorld()->GetGameInstance();
    const auto *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const auto Ecology = Creature->GetCreatureEcologyState();
    LastBehaviorHunger = Ecology.Hunger;
    const FVector Location = Creature->GetActorLocation();
    const float SightRadius = FMath::Max(Rules.MinimumAwarenessRange, Creature->GetNPCDataRef().SightRadius);
    const float AwarenessRange = FMath::Max(SightRadius, Creature->GetNPCDataRef().LoseSightRadius);
    APawn *Aggressor = Now < AggressorUntil ? RecentAggressor.Get() : nullptr;
    APawn *Order = Now < OrderUntil ? OrderedTarget.Get() : nullptr;
    if (Aggressor && GetTargetEntityId(Aggressor) != RecentAggressorId) {
        Aggressor = nullptr;
    }
    if (Order && GetTargetEntityId(Order) != OrderedTargetId) {
        Order = nullptr;
    }

    TArray<FCreatureCandidate, TInlineAllocator<MaxDecisionCandidates>> Candidates;
    const auto AddCandidate = [&](APawn *CandidatePawn, const FVector *KnownPosition = nullptr, bool bAllyReport = false) {
        const bool bSeen = KnownPosition == nullptr;
        const auto *Presentation = GetAvailableTargetPresentation(CandidatePawn);
        if (CandidatePawn == Creature || !Presentation) {
            return;
        }
        const auto *Animal = Cast<AMythicCreatureCharacter>(CandidatePawn);
        const FGameplayTag Kind = Presentation->GetPublicIdentitySnapshot().PublicKindTag;
        if (!Animal && CandidatePawn != Aggressor && CandidatePawn != Order
            && Kind != MythicEntityPresentationTags::EntityKindHumanoid && Kind != MythicEntityPresentationTags::EntityKindPlayer) {
            return;
        }
        const FVector Position = KnownPosition ? *KnownPosition : CandidatePawn->GetActorLocation();
        const float DistanceSq = FVector::DistSquared(Location, Position);
        if (DistanceSq > FMath::Square(AwarenessRange * (CandidatePawn == Order ? Rules.OrderedAwarenessScale : 1.0f))) {
            return;
        }
        if (FCreatureCandidate *Existing = Candidates.FindByPredicate([CandidatePawn](const FCreatureCandidate &Entry) {
            return Entry.Pawn == CandidatePawn;
        })) {
            if (bSeen) {
                Existing->bSeen = true;
                Existing->Position = Position;
                Existing->Distance = FMath::Sqrt(DistanceSq);
            }
            Existing->bHitAlly |= bAllyReport;
            return;
        }
        if (Animal && (Animal->GetSpeciesId() == 0 || Animal->IsConfined())) {
            return;
        }
        FCreatureCandidate Candidate;
        Candidate.Pawn = CandidatePawn;
        Candidate.Animal = Animal;
        Candidate.Id = Presentation->GetAuthorityEntityId();
        Candidate.Position = Position;
        Candidate.Distance = FMath::Sqrt(DistanceSq);
        Candidate.bSeen = bSeen;
        Candidate.bHitUs = CandidatePawn == Aggressor;
        Candidate.bHitAlly = bAllyReport;
        Candidate.bOrdered = CandidatePawn == Order;
        Candidate.bReportedThreat = KnownPosition && !Candidate.bHitUs && !Candidate.bOrdered;
        Candidate.bPackMate = IsPackMate(*Creature, Animal);
        if (Candidates.Num() < MaxDecisionCandidates) {
            Candidates.Add(Candidate);
            return;
        }
        int32 FarIndex = 0;
        for (int32 Index = 1; Index < Candidates.Num(); ++Index) {
            if (Candidates[Index].PriorityDistance(Rules.AllyStruckPriorityScale)
                > Candidates[FarIndex].PriorityDistance(Rules.AllyStruckPriorityScale)) {
                FarIndex = Index;
            }
        }
        if (Candidate.PriorityDistance(Rules.AllyStruckPriorityScale) < Candidates[FarIndex].PriorityDistance(Rules.AllyStruckPriorityScale)) {
            Candidates[FarIndex] = Candidate;
        }
    };
    AddCandidate(Aggressor, &RecentAggressorLocation);
    AddCandidate(Order, &OrderLocation);
    if (APawn *PreviousThreat = BehaviorTarget.Get(); IsRetreat(Behavior)
        && PreviousThreat && Now < FleeMemoryUntil && GetTargetEntityId(PreviousThreat) == BehaviorTargetId) {
        AddCandidate(PreviousThreat, &LastKnownThreatLocation);
    }
    for (auto It = AIPerception->GetPerceptualDataConstIterator(); It; ++It) {
        if (IsSightedOrStruck(It.Value())) {
            AddCandidate(GetTargetPawn(It.Value().Target.Get()));
        }
    }

    const auto ThreatensPack = [Creature](const AActor *Target) {
        return Target && (Target == Creature || IsPackMate(*Creature, Cast<AMythicCreatureCharacter>(Target)));
    };
    TArray<const AMythicCreatureAIController *, TInlineAllocator<MaxDecisionCandidates>> NearbyPack;
    for (const FCreatureCandidate &Candidate : Candidates) {
        if (Candidate.bSeen && Candidate.bPackMate && Candidate.Distance <= Rules.PackSupportRadius) {
            if (const auto *Ally = Cast<AMythicCreatureAIController>(Candidate.Animal->GetController())) {
                NearbyPack.Add(Ally);
            }
        }
    }
    for (const AMythicCreatureAIController *Ally : NearbyPack) {
        if (APawn *Attacker = Ally->RecentAggressor.Get(); Attacker && Now < Ally->AggressorUntil
            && GetTargetEntityId(Attacker) == Ally->RecentAggressorId) {
            AddCandidate(Attacker, &Ally->RecentAggressorLocation, true);
        }
        if (!IsRetreat(Ally->Behavior) || Now >= Ally->FleeMemoryUntil) {
            continue;
        }
        if (APawn *Threat = Ally->BehaviorTarget.Get(); Threat && GetTargetEntityId(Threat) == Ally->BehaviorTargetId) {
            AddCandidate(Threat, &Ally->LastKnownThreatLocation);
        }
    }
    BehaviorCandidateCount = Candidates.Num();

    const bool bCanAttack = Creature->GetAttackAbility() && Creature->GetStrikeLength() > 0.0f;
    const FMythicEncounterCondition OwnCondition = MythicEncounter::ReadCondition(*Creature, LivingWorld, Rules.CapabilityExponent, Tuning);
    const float Temperament = Creature->GetTemperamentMultiplier();
    for (FCreatureCandidate &Candidate : Candidates) {
        const uint8 TargetSpecies = Candidate.Animal ? Candidate.Animal->GetSpeciesId() : FMythicCreatureAggressionMatrix::HumanoidTarget;
        Candidate.Interaction = LivingWorld ? LivingWorld->GetCreatureInteraction(Creature->GetSpeciesId(), TargetSpecies) : FMythicCreatureInteraction{};
        Candidate.Proximity = 1.0f - FMath::Clamp(Candidate.Distance / AwarenessRange, 0.0f, 1.0f);
        if (!Candidate.bSeen) {
            Candidate.Strength = MythicEncounter::UnseenThreatStrength(OwnCondition, Tuning);
            continue;
        }
        Candidate.Condition = MythicEncounter::ReadCondition(*Candidate.Pawn, LivingWorld, Rules.CapabilityExponent, Tuning);
        Candidate.Strength = Candidate.Condition.Strength;
        const float ClosingSpeed = FVector::DotProduct(Candidate.Pawn->GetVelocity(), (Location - Candidate.Position).GetSafeNormal2D());
        Candidate.Approach = FMath::Clamp(ClosingSpeed / FMath::Max(Rules.FullApproachSpeed, 1.0f), 0.0f, 1.0f);
        Candidate.Controller = Candidate.Animal ? Cast<AMythicCreatureAIController>(Candidate.Animal->GetController()) : nullptr;
        if (Candidate.Controller) {
            const auto &Other = *Candidate.Controller;
            const AActor *OtherTarget = Other.BehaviorTarget.Get();
            Candidate.bThreatening = IsAttack(Other.Behavior) && ThreatensPack(OtherTarget);
            Candidate.bReadyAlly = Candidate.Condition.Readiness >= Rules.ReadyAllyReadiness && Candidate.Animal->GetAttackAbility()
                && !IsRetreat(Other.Behavior);
        } else if (const auto *NPC = Cast<AMythicNPCCharacter>(Candidate.Pawn)) {
            Candidate.bThreatening = !NPC->IsUnarmedCivilian() && NPC->GetAttackAbility() && ThreatensPack(NPC->GetEngagedTarget());
        }
        if (Candidate.bOrdered) {
            OrderLocation = Candidate.Position;
        }
        if (Candidate.bHitUs) {
            RecentAggressorLocation = Candidate.Position;
        }
    }

    const float LeashRangeSq = FMath::Square(Rules.PursuitLeash);
    const bool bWithinPursuit = FVector::DistSquared2D(Location, RoamOrigin) <= LeashRangeSq
        && (!IsAttack(Behavior) || !BehaviorTarget.IsValid() || FVector::DistSquared2D(Location, EngageAnchorLocation) <= LeashRangeSq);
    FCreatureChoice Choice;
    Choice.Action.Utility = Rules.MinimumInterest;
    FVector EscapeHeading = FVector::ZeroVector;
    TArray<FVector, TInlineAllocator<MaxDecisionCandidates>> ThreatPositions;
    for (const FCreatureCandidate &Candidate : Candidates) {
        if (Candidate.bPackMate && !Candidate.bHitUs && !Candidate.bOrdered) {
            if (Candidate.bSeen && Candidate.Distance > Rules.RegroupDistance && Candidate.Pawn->GetUniqueID() < Creature->GetUniqueID()) {
                const float Interest = Rules.MinimumInterest + Rules.RegroupInterest * (1.0f - Candidate.Proximity);
                if (Interest > Choice.Action.Utility) {
                    Choice = {&Candidate, {EMythicEncounterMode::Regroup, Interest, 0.0f}};
                }
            }
            continue;
        }
        const auto &Interaction = Candidate.Interaction;
        if (Interaction.Predation <= 0.0f && Interaction.Threat <= 0.0f && Interaction.Competition <= 0.0f
            && !Candidate.bHitUs && !Candidate.bHitAlly && !Candidate.bThreatening && !Candidate.bOrdered && !Candidate.bReportedThreat) {
            continue;
        }
        float FriendlyStrength = OwnCondition.Strength;
        float OpposingStrength = Candidate.Strength;
        float SurroundingDanger = 0.0f;
        for (const FCreatureCandidate &Other : Candidates) {
            if (&Other == &Candidate || !Other.bSeen) {
                continue;
            }
            if (Other.bPackMate && Other.bReadyAlly && Other.Distance <= Rules.PackSupportRadius) {
                const bool bSupporting = IsAttack(Other.Controller->Behavior) && Other.Controller->BehaviorTarget.Get() == Candidate.Pawn
                    && Other.Controller->BehaviorTargetId == Candidate.Id;
                const float Weight = bSupporting ? Rules.EngagedSupportWeight : IsAttack(Other.Controller->Behavior) ? 0.0f : Rules.NearbySupportWeight;
                FriendlyStrength += Other.Strength * Weight;
            } else if (Candidate.bSeen && Other.bReadyAlly && Candidate.Animal && IsPackMate(*Candidate.Animal, Other.Animal)
                && FVector::DistSquared2D(Candidate.Position, Other.Position) <= FMath::Square(Rules.PackSupportRadius)) {
                OpposingStrength += Other.Strength * (Other.bThreatening ? Rules.EngagedSupportWeight : Rules.NearbySupportWeight);
            } else if (!Other.bPackMate) {
                const float Danger = FMath::Max(Other.Interaction.Threat, Other.bThreatening ? Rules.ThreatenedDanger : 0.0f) * Other.Proximity;
                SurroundingDanger = FMath::Max(SurroundingDanger, Danger);
            }
        }

        const float ImmediateThreat = Candidate.bHitUs ? Rules.StruckThreat : Candidate.bThreatening ? Rules.ThreatenedThreat
            : Candidate.bHitAlly ? Rules.AllyStruckThreat : 0.0f;
        const float Threat = FMath::Max(Interaction.Threat, ImmediateThreat);
        const float Pressure = FMath::Clamp(Ecology.Pressure * Rules.EcologyPressureWeight + SurroundingDanger * Rules.SurroundingDangerWeight,
            0.0f, 1.0f);
        const auto Assessment = MythicEncounter::Assess(Threat, Pressure, FriendlyStrength, OpposingStrength, Tuning);
        FMythicEncounterUtilityInput Input;
        Input.Predation = Interaction.Predation;
        Input.Threat = Threat;
        Input.Competition = Interaction.Competition;
        Input.Proximity = Candidate.Proximity;
        Input.Approach = Candidate.Approach;
        Input.Hunger = Ecology.Hunger;
        Input.Temperament = Temperament;
        Input.Readiness = OwnCondition.Readiness;
        Input.Aggression = FMath::Clamp(Ecology.Aggression, 0.0f, 1.0f);
        Input.Risk = Assessment.Risk;
        Input.Advantage = Assessment.Advantage;
        Input.PreviousMode = Candidate.Pawn == BehaviorTarget.Get() && Candidate.Id == BehaviorTargetId
            ? Behavior : EMythicEncounterMode::Idle;
        Input.bHomeIntrusion = Candidate.bSeen && (Threat > 0.0f || Interaction.Competition > 0.0f)
            && Creature->IsIntrudingOnCreatureHome(Candidate.Position);
        Input.bThreatening = Candidate.bThreatening;
        Input.bHitUs = Candidate.bHitUs;
        Input.bHitAlly = Candidate.bHitAlly;
        Input.bOrdered = Candidate.bOrdered;
        Input.bReported = Candidate.bReportedThreat && !Candidate.bSeen;
        Input.bCanEngage = bCanAttack && (bWithinPursuit || Candidate.bHitUs || Candidate.bOrdered);
        Input.bSeen = Candidate.bSeen;
        const auto Action = ChooseMythicEncounterUtility(Input, Tuning);
        if (IsRetreat(Action.Mode)
            || (Threat > Rules.SteerAwayThreat && Assessment.Risk > Rules.SteerAwayRisk && Candidate.Proximity >= Rules.SteerAwayProximity)) {
            const FVector Away = (Location - Candidate.Position).GetSafeNormal2D();
            EscapeHeading += Away * (Assessment.Risk + (IsRetreat(Action.Mode) ? Rules.SteerRetreatWeight : 0.0f))
                * (Rules.SteerProximityBase + Candidate.Proximity);
            ThreatPositions.Add(Candidate.Position);
        }
        if (Action.Utility > Choice.Action.Utility) {
            Choice = {&Candidate, Action, Assessment, FriendlyStrength, OpposingStrength};
        }
    }

    if (!Choice.Target && Behavior == EMythicEncounterMode::Roam && GetMoveStatus() == EPathFollowingStatus::Moving) {
        return;
    }
    APawn *const TargetPawn = Choice.Target ? Choice.Target->Pawn : nullptr;
    CommitBehavior(*Creature, Choice.Action.Mode, TargetPawn, TargetPawn ? Choice.Action.Utility : 0.0f);
    if (!TargetPawn) {
        TryRoam(*Creature, Now);
        return;
    }
    LastBehaviorRisk = Choice.Assessment.Risk;
    LastBehaviorStake = Choice.Action.Stake;
    LastBehaviorAdvantage = Choice.Assessment.Advantage;
    LastBehaviorFriendlyStrength = Choice.FriendlyStrength;
    LastBehaviorOpposingStrength = Choice.OpposingStrength;
    if (IsAttack(Behavior)) {
        TryPursue(*Creature, *TargetPawn, Now);
    } else if (IsRetreat(Behavior)) {
        LastKnownThreatLocation = Choice.Target->Position;
        if (Choice.Target->bSeen || Choice.Target->bHitUs) {
            FleeMemoryUntil = Now + Rules.FleeMemorySeconds;
        }
        TryRetreat(*Creature, Now, EscapeHeading.GetSafeNormal2D(), ThreatPositions);
    } else if (Behavior == EMythicEncounterMode::Regroup) {
        OrientForMovement(*Creature);
        Creature->GetCharacterMovement()->MaxWalkSpeed = Creature->GetAnimationWalkSpeed();
        if ((!bMoveRequested || GetMoveStatus() == EPathFollowingStatus::Idle) && Now >= NextPathAt) {
            const auto Result = MoveToActor(TargetPawn, Rules.RegroupDistance * 0.58f, true, true, false, nullptr, false);
            bMoveRequested = Result == EPathFollowingRequestResult::RequestSuccessful;
            NextPathAt = Now + 1.25;
        }
    } else if (Choice.Target->bOrdered && !Choice.Target->bSeen && Choice.Target->Distance > 140.0f) {
        OrientForMovement(*Creature);
        Creature->GetCharacterMovement()->MaxWalkSpeed = Creature->GetAnimationWalkSpeed();
        if (GetMoveStatus() == EPathFollowingStatus::Idle && Now >= NextPathAt) {
            MoveToLocation(OrderLocation, 100.0f, true, true, false, false, nullptr, false);
            NextPathAt = Now + 1.25;
        }
    } else {
        Watch(*Creature, Choice.Target->Position);
    }
}

void AMythicCreatureAIController::CommitBehavior(AMythicCreatureCharacter &Creature, EMythicEncounterMode Mode,
                                                APawn *Target, float Utility) {
    BehaviorUtility = Utility;
    if (!Target) {
        LastBehaviorRisk = 0.0f;
        LastBehaviorStake = 0.0f;
        LastBehaviorAdvantage = 0.0f;
        LastBehaviorFriendlyStrength = 0.0f;
        LastBehaviorOpposingStrength = 0.0f;
    }
    const FMythicEntityId NewTargetId = GetTargetEntityId(Target);
    if (Behavior == Mode && BehaviorTarget.Get() == Target && BehaviorTargetId == NewTargetId) {
        return;
    }
    const bool bNewAttack = IsAttack(Mode) && (!IsAttack(Behavior) || BehaviorTarget.Get() != Target || BehaviorTargetId != NewTargetId);
    const bool bFlee = Mode == EMythicEncounterMode::Flee;
    Behavior = Mode;
    BehaviorTarget = Target;
    BehaviorTargetId = NewTargetId;
    FleeMemoryUntil = 0.0;
    CurrentHostileTarget = IsAttack(Mode) ? Target : nullptr;
    Creature.SetEngagedTarget(IsAttack(Mode) || bFlee ? Target : nullptr);
    Creature.SetFleeingPresentation(bFlee);
    bFleeingMove = bFlee;
    if (bNewAttack) {
        EngageAnchorLocation = Creature.GetActorLocation();
    }
    bMoveRequested = false;
    NextPathAt = 0.0;
    if (!Target) {
        StopPathKeepingVelocity(*this);
    }
}

void AMythicCreatureAIController::Watch(AMythicCreatureCharacter &Creature, const FVector &Position) {
    StopPathKeepingVelocity(*this);
    bMoveRequested = false;
    SetFocalPoint(Position);
    UCharacterMovementComponent *Movement = Creature.GetCharacterMovement();
    Movement->bOrientRotationToMovement = false;
    Movement->bUseControllerDesiredRotation = true;
}

void AMythicCreatureAIController::TryRoam(AMythicCreatureCharacter &Creature, double Now) {
    OrientForMovement(Creature);
    if (Now < NextRoamAt || GetMoveStatus() != EPathFollowingStatus::Idle || Creature.GetRoamRadius() <= 0.0f) {
        return;
    }
    NextRoamAt = Now + FMath::FRandRange(4.5f, 9.0f);
    auto *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    FNavLocation Goal;
    if (!Nav || !Nav->GetRandomReachablePointInRadius(Creature.GetRoamOrigin(RoamOrigin), Creature.GetRoamRadius(), Goal)) {
        return;
    }
    Creature.GetCharacterMovement()->MaxWalkSpeed = Creature.GetAnimationWalkSpeed();
    if (MoveToLocation(Goal.Location, 30.0f, true, true, false, false, nullptr, false) == EPathFollowingRequestResult::RequestSuccessful) {
        Behavior = EMythicEncounterMode::Roam;
    }
}

void AMythicCreatureAIController::TryRetreat(AMythicCreatureCharacter &Creature, double Now, const FVector &AwayDirection,
                                           TConstArrayView<FVector> ThreatPositions) {
    OrientForMovement(Creature);
    const bool bRun = Behavior == EMythicEncounterMode::Flee;
    Creature.GetCharacterMovement()->MaxWalkSpeed = bRun ? Creature.GetAnimationRunSpeed() : Creature.GetAnimationWalkSpeed();
    const FVector ThreatLocation = LastKnownThreatLocation;
    const FVector Location = Creature.GetActorLocation();
    FVector Away = AwayDirection.IsNearlyZero() ? (Location - ThreatLocation).GetSafeNormal2D() : AwayDirection;
    if (Away.IsNearlyZero()) {
        Away = Creature.GetActorForwardVector().GetSafeNormal2D();
    }
    const bool bThreatMoved = FVector::DistSquared2D(FleeThreatLocation, ThreatLocation) > FMath::Square(220.0f);
    const bool bDirectionChanged = FVector::DotProduct(RetreatHeading, Away) < 0.74f;
    if (Now < NextPathAt || (bMoveRequested && GetMoveStatus() == EPathFollowingStatus::Moving && !bThreatMoved && !bDirectionChanged)) {
        return;
    }
    NextPathAt = Now + 1.0;
    auto *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!Nav) {
        return;
    }
    const uint32 IndividualHash = GetTypeHash(GetTargetEntityId(&Creature));
    const float Spread = FMath::Lerp(-25.0f, 25.0f, static_cast<float>(IndividualHash & 255u) / 255.0f);
    const float AlternateTurn = (IndividualHash & 256u) != 0 ? 55.0f : -55.0f;
    const auto Exposure = [ThreatPositions](const FVector &Position) {
        float Value = 0.0f;
        for (const FVector &Threat : ThreatPositions) {
            Value += 1.0f / FMath::Max(100.0f, static_cast<float>(FVector::Dist2D(Position, Threat)));
        }
        return Value;
    };
    const float CurrentExposure = Exposure(Location);
    const FMythicEncounterUtilityTuning &Rules = MythicEncounter::GetTuning().Utility;
    const float PathLength = bRun ? Rules.FleePathLength : Rules.AvoidPathLength;
    for (const float Angle : {Spread, AlternateTurn, -AlternateTurn}) {
        const FVector Destination = Location + Away.RotateAngleAxis(Angle, FVector::UpVector) * PathLength;
        FNavLocation Projected;
        if (Nav->ProjectPointToNavigation(Destination, Projected, FVector(180.0f, 180.0f, 360.0f), &Creature.GetNavAgentPropertiesRef())
            && Exposure(Projected.Location) < CurrentExposure
            && MoveToLocation(Projected.Location, 45.0f, true, true, false, false, nullptr, false)
                == EPathFollowingRequestResult::RequestSuccessful) {
            FleeThreatLocation = ThreatLocation;
            RetreatHeading = Away;
            bMoveRequested = true;
            return;
        }
    }
}

void AMythicCreatureAIController::TryPursue(AMythicCreatureCharacter &Creature, APawn &Target, double Now) {
    const FVector Offset = Target.GetActorLocation() - Creature.GetActorLocation();
    const float StrikeReach = Creature.GetStrikeReach();
    const float StopRange = StrikeReach * MythicEncounter::GetTuning().Utility.StrikeApproachFraction;
    UCharacterMovementComponent *Movement = Creature.GetCharacterMovement();
    const bool bClosing = GetMoveStatus() == EPathFollowingStatus::Moving;
    if (Offset.SizeSquared() > FMath::Square(bClosing ? StopRange : StrikeReach * 0.95f)) {
        OrientForMovement(Creature);
        Movement->MaxWalkSpeed = Creature.GetAnimationRunSpeed();
        if ((!bMoveRequested || !bClosing) && Now >= NextPathAt) {
            FAIMoveRequest Request(&Target);
            Request.SetAcceptanceRadius(StopRange);
            Request.SetReachTestIncludesAgentRadius(false);
            Request.SetReachTestIncludesGoalRadius(false);
            Request.SetCanStrafe(false);
            Request.SetAllowPartialPath(false);
            bMoveRequested = MoveTo(Request).Code == EPathFollowingRequestResult::RequestSuccessful;
            NextPathAt = Now + 0.8;
        }
        return;
    }
    StopPathKeepingVelocity(*this);
    bMoveRequested = false;
    SetFocus(&Target);
    Movement->bOrientRotationToMovement = false;
    Movement->bUseControllerDesiredRotation = true;
    if (Creature.GetVelocity().SizeSquared2D() <= FMath::Square(Creature.GetAnimationWalkSpeed() * 0.5f)
        && FVector::DotProduct(Creature.GetActorForwardVector(), Offset.GetSafeNormal2D()) > 0.55f) {
        Creature.TryActivateAttack();
    }
}

void AMythicCreatureAIController::OrientForMovement(AMythicCreatureCharacter &Creature) {
    Creature.bUseControllerRotationYaw = false;
    UCharacterMovementComponent *Movement = Creature.GetCharacterMovement();
    Movement->bOrientRotationToMovement = true;
    Movement->bUseControllerDesiredRotation = false;
    ClearFocus(EAIFocusPriority::Gameplay);
}

ETeamAttitude::Type AMythicCreatureAIController::GetTeamAttitudeTowards(const AActor &Other) const {
    const auto *Creature = Cast<AMythicCreatureCharacter>(GetPawn());
    const AActor *Actor = &Other;
    if (const auto *Controller = Cast<AController>(Actor)) {
        Actor = Controller->GetPawn();
    }
    if (Actor && Actor != Creature && Creature && !Creature->IsConfined()) {
        if (IsPackMate(*Creature, Cast<AMythicCreatureCharacter>(Actor))) {
            return ETeamAttitude::Friendly;
        }
        if (Actor == CurrentHostileTarget) {
            return ETeamAttitude::Hostile;
        }
    }
    return ETeamAttitude::Neutral;
}
