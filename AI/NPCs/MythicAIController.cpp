

#include "MythicAIController.h"
#include "MythicNPCCharacter.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "AbilitySystemGlobals.h"
#include "Perception/AIPerceptionComponent.h"
#include "Components/StateTreeComponent.h"
#include "Perception/AISenseConfig_Damage.h"
#include "Perception/AISenseConfig_Sight.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Sight.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Activities/ActivityTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "EngineUtils.h"
#include "MassEntitySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"

namespace {
bool IsDeadCombatant(const AActor *Actor) {
    const auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor);
    return ASC && ASC->HasMatchingGameplayTag(GAS_STATE_DEAD);
}

void StopEncounterPath(AAIController &Controller) {
    if (UPathFollowingComponent *Path = Controller.GetPathFollowingComponent(); Path && Path->GetStatus() != EPathFollowingStatus::Idle) {
        Path->AbortMove(Controller, FPathFollowingResultFlags::MovementStop, FAIRequestID::CurrentRequest,
            EPathFollowingVelocityMode::Keep);
    }
}
}

AMythicAIController::AMythicAIController() {
    bReplicates = false;

    AIPerception = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("AIPerception"));
    SightConfig = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("SightConfig"));
    SightConfig->SightRadius = 1500.0f;
    SightConfig->LoseSightRadius = 2000.0f;
    SightConfig->PeripheralVisionAngleDegrees = 90.0f;
    SightConfig->DetectionByAffiliation.bDetectEnemies = true;
    SightConfig->DetectionByAffiliation.bDetectNeutrals = false;
    SightConfig->DetectionByAffiliation.bDetectFriendlies = true;
    AIPerception->ConfigureSense(*SightConfig);
    DamageConfig = CreateDefaultSubobject<UAISenseConfig_Damage>(TEXT("DamageConfig"));
    AIPerception->ConfigureSense(*DamageConfig);
    AIPerception->SetDominantSense(UAISense_Sight::StaticClass());
    SetPerceptionComponent(*AIPerception);
}

void AMythicAIController::BeginPlay() {
    Super::BeginPlay();

    if (AIPerception) {
        AIPerception->OnTargetPerceptionUpdated.AddDynamic(this, &AMythicAIController::OnTargetPerceptionUpdated);
    }
}

FGenericTeamId AMythicAIController::GetGenericTeamId() const {
    return FGenericTeamId(1);
}

bool AMythicAIController::IsSightedOrStruck(const FActorPerceptionInfo &Info) {
    return Info.IsSenseActive(UAISense::GetSenseID<UAISense_Sight>()) || Info.IsSenseActive(UAISense::GetSenseID<UAISense_Damage>());
}

bool AMythicAIController::IsStruckBy(const AActor &Actor) const {
    const FActorPerceptionInfo *Info = AIPerception ? AIPerception->GetActorInfo(Actor) : nullptr;
    return Info && Info->IsSenseActive(UAISense::GetSenseID<UAISense_Damage>());
}

void AMythicAIController::SanitizePerception(float &SightRadius, float &LoseSightRadius, float &PeripheralAngleDegrees) {
    SightRadius = FMath::Max(0.0f, SightRadius);
    LoseSightRadius = FMath::Max(LoseSightRadius, SightRadius);
    PeripheralAngleDegrees = FMath::Clamp(PeripheralAngleDegrees, 0.0f, 180.0f);
}

void AMythicAIController::OnPossess(APawn *InPawn) {
    bEncounterCombatEnded = false;
    Super::OnPossess(InPawn);

    if (ShouldRunIdleDispatch()) {
        if (UWorld *World = GetWorld()) {
            if (auto *BrainSub = World->GetSubsystem<UMythicCognitiveBrainSubsystem>()) {
                BrainSub->RegisterIdleController(*this, IdleDispatchInterval);
            }
        }
    }

    UnbindThreatEvent();
    if (UAbilitySystemComponent *MyASC = GetAbilitySystemComponent()) {
        FGameplayEventMulticastDelegate &Del = MyASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED);
        Del.AddUObject(this, &AMythicAIController::HandleThreatFromHit);
        ThreatBoundASC = MyASC;
    }
    if (DamageConfig && AIPerception) {
        DamageConfig->SetMaxAge(MythicEncounter::GetTuning().Assessment.StruckMemorySeconds);
        AIPerception->ConfigureSense(*DamageConfig);
    }

    const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(InPawn);
    if (!NPC || !SightConfig || !AIPerception) {
        return;
    }
    const FMythicNPCData Data = NPC->GetNPCData();
    float Sight = Data.SightRadius;
    float LoseSight = Data.LoseSightRadius;
    float Angle = Data.PeripheralVisionAngleDegrees;
    SanitizePerception(Sight, LoseSight, Angle);

    SightConfig->SightRadius = Sight;
    SightConfig->LoseSightRadius = LoseSight;
    SightConfig->PeripheralVisionAngleDegrees = Angle;
    AIPerception->ConfigureSense(*SightConfig);
    AIPerception->RequestStimuliListenerUpdate();
}

bool AMythicAIController::ShouldReleaseLeash(float DistSqFromAnchor, float LeashRangeSq) {
    return LeashRangeSq > 0.0f && DistSqFromAnchor > LeashRangeSq;
}

int32 AMythicAIController::SelectClosestHostileIndex(TConstArrayView<float> DistancesSq) {
    int32 Best = INDEX_NONE;
    float BestDistSq = TNumericLimits<float>::Max();
    for (int32 i = 0; i < DistancesSq.Num(); ++i) {
        if (DistancesSq[i] < BestDistSq) {
            BestDistSq = DistancesSq[i];
            Best = i;
        }
    }
    return Best;
}

int32 AMythicAIController::SelectHighestThreatIndex(TConstArrayView<float> Threats) {
    int32 Best = INDEX_NONE;
    float BestThreat = 0.0f;
    for (int32 i = 0; i < Threats.Num(); ++i) {
        if (Threats[i] > BestThreat) {
            BestThreat = Threats[i];
            Best = i;
        }
    }
    return Best;
}

float AMythicAIController::ComputeThreatDelta(float Damage, float ThreatPerDamage, float BonusThreat) {
    return FMath::Max(0.0f, Damage) * FMath::Max(0.0f, ThreatPerDamage) + FMath::Max(0.0f, BonusThreat);
}

void AMythicAIController::OnTargetPerceptionUpdated(AActor *Actor, FAIStimulus Stimulus) {
    if (!HasAuthority() || !IsValid(Actor) || bEncounterCombatEnded
        || (Stimulus.WasSuccessfullySensed() && IsDeadCombatant(Actor))) {
        return;
    }
    HandlePerceivedActor(*Actor, Stimulus);
}

void AMythicAIController::HandlePerceivedActor(AActor &Actor, const FAIStimulus &Stimulus) {
    const bool bSensed = Stimulus.WasSuccessfullySensed();
    const bool bSight = Stimulus.Type == UAISense::GetSenseID<UAISense_Sight>();
    if (bSight) {
        if (APawn *Other = Cast<APawn>(&Actor)) {
            TrackEncounterSight(*Other, bSensed);
        }
    }

    // A hit reveals its attacker whatever its standing and wherever it stands.
    if (bSensed && Stimulus.Type == UAISense::GetSenseID<UAISense_Damage>()) {
        if (CurrentHostileTarget == &Actor) {
            if (!bEncounterOrdered) {
                NextEncounterAssessmentAt = 0.0;
            }
        }
        else if (!IsValid(CurrentHostileTarget)) {
            BeginHostileResponse(&Actor, false);
        }
        return;
    }

    const bool bHostile = GetTeamAttitudeTowards(Actor) == ETeamAttitude::Hostile;
    if (bSensed && bHostile) {
        if (!IsValid(CurrentHostileTarget)) {
            AActor *Target = &Actor;
            const APawn *MyPawn = GetPawn();
            if (AIPerception && MyPawn) {
                TArray<AActor *> Perceived;
                AIPerception->GetPerceivedHostileActors(Perceived);
                TArray<AActor *, TInlineAllocator<8>> Candidates;
                TArray<float, TInlineAllocator<8>> DistancesSq;
                const FVector MyLoc = MyPawn->GetActorLocation();
                for (AActor *H : Perceived) {
                    if (IsValid(H) && !IsDeadCombatant(H) && GetTeamAttitudeTowards(*H) == ETeamAttitude::Hostile) {
                        Candidates.Add(H);
                        DistancesSq.Add(FVector::DistSquared(MyLoc, H->GetActorLocation()));
                    }
                }
                int32 ChosenIdx = INDEX_NONE;
                const auto *Settings = GetDefault<UMythicCombatSettings>();
                if (Settings->bThreatTargetingEnabled) {
                    TArray<float, TInlineAllocator<8>> Threats;
                    for (const AActor *H : Candidates) {
                        const float *Found = ThreatTable.Find(H);
                        Threats.Add(Found ? *Found : 0.0f);
                    }
                    ChosenIdx = SelectHighestThreatIndex(Threats);
                }
                if (ChosenIdx == INDEX_NONE) {
                    ChosenIdx = SelectClosestHostileIndex(DistancesSq);
                }
                if (Candidates.IsValidIndex(ChosenIdx)) {
                    Target = Candidates[ChosenIdx];
                }
            }

            BeginHostileResponse(Target, false);
        }
    }
    // A fading damage memory is not lost sight; only sight can drop a target.
    else if (bSight && CurrentHostileTarget == &Actor && (!bEncounterOrdered || bHostile)
        && (!bSensed || !IsStruckBy(Actor))) {
        ReleaseHostileTarget();
    }
}

void AMythicAIController::ForceEngageTarget(AActor *Target) {
    if (IsValid(Target) && !IsDeadCombatant(Target)) {
        BeginHostileResponse(Target, true);
    }
}

void AMythicAIController::BeginHostileResponse(AActor *Target, bool bOrdered) {
    if (!HasAuthority() || !IsValid(Target) || bEncounterCombatEnded) {
        return;
    }

    CurrentHostileTarget = Target;
    bEncounterOrdered = bOrdered;
    bEncounterAssessed = false;
    bEngageHookFired = bOrdered;
    bFleeingMove = false;
    EncounterResponse = bOrdered ? EMythicArmedResponse::Commit : EMythicArmedResponse::None;
    EncounterAdvantage = 0.0f;
    EncounterRisk = 0.0f;
    EncounterReadiness = 0.0f;
    NextEncounterAssessmentAt = 0.0;
    if (const APawn *MyPawn = GetPawn()) {
        EngageAnchorLocation = MyPawn->GetActorLocation();
    }
    if (bOrdered) {
        AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(GetPawn());
        if (NPC) {
            NPC->SetEngagedTarget(Target);
        }
        auto *Creature = Cast<AMythicCreatureCharacter>(NPC);
        if (Creature && !Creature->IsConfined()) {
            Creature->GetCharacterMovement()->MaxWalkSpeed = Creature->GetAnimationRunSpeed();
        }
        if ((!NPC || !NPC->IsUnarmedCivilian()) && (!Creature || (Creature->GetAttackAbility() && !Creature->IsConfined()))) {
            MoveToActor(Target, PursueAcceptanceRadius);
            SetFocus(Target);
        }
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimer(AttackTimerHandle, this, &AMythicAIController::TryAttackCurrentTarget,
                                          AttackAttemptInterval,true,0.0f);
    }
    if (bOrdered) {
        OnEngageHostileTarget(Target);
    }
}

void AMythicAIController::TrackEncounterSight(APawn &Other, bool bSensed) {
    const APawn *MyPawn = GetPawn();
    if (!MyPawn || MyPawn == &Other) {
        return;
    }

    const int32 Existing = EncounterSightPawns.IndexOfByPredicate(
        [&Other](const TWeakObjectPtr<APawn> &Entry) { return Entry.Get() == &Other; });
    if (Existing != INDEX_NONE) {
        if (!bSensed) {
            EncounterSightPawns.RemoveAtSwap(Existing, EAllowShrinking::No);
        }
        return;
    }
    if (!bSensed) {
        return;
    }
    if (EncounterSightPawns.Num() < MaxEncounterSightPawns) {
        EncounterSightPawns.Add(&Other);
        return;
    }

    const FVector MyLocation = MyPawn->GetActorLocation();
    float FurthestDistanceSq = FVector::DistSquared(MyLocation, Other.GetActorLocation());
    int32 ReplaceIndex = INDEX_NONE;
    for (int32 Index = 0; Index < EncounterSightPawns.Num(); ++Index) {
        const APawn *Candidate = EncounterSightPawns[Index].Get();
        if (!Candidate) {
            ReplaceIndex = Index;
            break;
        }
        const float DistanceSq = FVector::DistSquared(MyLocation, Candidate->GetActorLocation());
        if (DistanceSq > FurthestDistanceSq) {
            FurthestDistanceSq = DistanceSq;
            ReplaceIndex = Index;
        }
    }
    if (ReplaceIndex != INDEX_NONE) {
        EncounterSightPawns[ReplaceIndex] = &Other;
    }
}

void AMythicAIController::UpdateEncounterAssessment(const APawn &MyPawn, const AActor &Target, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNPC_EncounterAssessment);
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const FMythicArmedResponseTuning &Rules = Tuning.ArmedResponse;
    NextEncounterAssessmentAt = Now + Rules.AssessmentInterval;
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const auto IsSeen = [this](const AActor &Actor) {
        const FActorPerceptionInfo *Info = AIPerception ? AIPerception->GetActorInfo(Actor) : nullptr;
        return Info && IsSightedOrStruck(*Info);
    };
    const FVector MyLocation = MyPawn.GetActorLocation();
    const float SupportRange = FMath::Max(Rules.SupportRange, 1.0f);
    const auto StrengthOf = [LivingWorld, &Rules, &Tuning](const AActor &Actor) {
        return MythicEncounter::ReadCondition(Actor, LivingWorld, Rules.CapabilityExponent, Tuning).Strength;
    };
    const FMythicEncounterCondition Own = MythicEncounter::ReadCondition(MyPawn, LivingWorld, Rules.CapabilityExponent, Tuning);
    const float PersonalPressure = FMath::Max(1.0f - Own.Readiness, Own.Strain);
    float FriendlyStrength = Own.Strength;
    float OpposingStrength = IsSeen(Target) ? StrengthOf(Target) : MythicEncounter::UnseenThreatStrength(Own, Tuning);

    for (const TWeakObjectPtr<APawn> &Entry : EncounterSightPawns) {
        const APawn *Other = Entry.Get();
        if (!Other || Other == &Target || Other->IsHidden() || !Other->GetActorEnableCollision()) {
            continue;
        }
        const float DistanceSq = FVector::DistSquared(MyLocation, Other->GetActorLocation());
        if (DistanceSq > FMath::Square(SupportRange) || !IsSeen(*Other)) {
            continue;
        }
        const ETeamAttitude::Type Attitude = GetTeamAttitudeTowards(*Other);
        const float Proximity = 1.0f - FMath::Sqrt(DistanceSq) / SupportRange;
        if (Attitude == ETeamAttitude::Friendly) {
            const auto *OtherAI = Cast<AMythicAIController>(Other->GetController());
            const auto *OtherNPC = Cast<AMythicNPCCharacter>(Other);
            if ((!OtherAI || !OtherAI->bFleeingMove)
                && (!OtherNPC || (!OtherNPC->IsUnarmedCivilian() && OtherNPC->GetAttackAbility()))) {
                FriendlyStrength += StrengthOf(*Other) * FMath::Lerp(Rules.AllySupportAtRange, Rules.AllySupportAtContact, Proximity);
            }
        }
        else if (Attitude == ETeamAttitude::Hostile) {
            OpposingStrength += StrengthOf(*Other) * FMath::Lerp(Rules.HostileSupportAtRange, Rules.HostileSupportAtContact, Proximity);
        }
    }

    const float Distance = FVector::Dist(MyLocation, Target.GetActorLocation());
    const float Proximity = 1.0f - FMath::Clamp(Distance / SupportRange, 0.0f, 1.0f);
    const float Threat = IsStruckBy(Target) ? Rules.StruckThreat : FMath::Lerp(Rules.ThreatAtRange, Rules.ThreatAtContact, Proximity);
    const FMythicEncounterAssessment Assessment = MythicEncounter::Assess(Threat, PersonalPressure, FriendlyStrength, OpposingStrength,
        Tuning);
    bEncounterAssessed = true;
    EncounterAdvantage = Assessment.Advantage;
    EncounterRisk = Assessment.Risk;
    EncounterReadiness = Own.Readiness;
}

EMythicArmedResponse ChooseMythicArmedResponse(const FMythicEncounterAssessment &Assessment, float Readiness,
                                               EMythicArmedResponse Previous, const FMythicEncounterTuning &Tuning) {
    const FMythicArmedResponseTuning &Rules = Tuning.ArmedResponse;
    const bool bOutmatched = Assessment.Advantage < Rules.OutmatchedAdvantage || Readiness <= Rules.ExhaustedReadiness;
    if (!bOutmatched) {
        return EMythicArmedResponse::Commit;
    }
    const bool bWasRetreating = Previous == EMythicArmedResponse::Retreat;
    if (Assessment.Risk >= (bWasRetreating ? Rules.StopRetreatRisk : Rules.RetreatRisk)) {
        return EMythicArmedResponse::Retreat;
    }
    const bool bWasCautious = Previous == EMythicArmedResponse::Watch || bWasRetreating;
    if (Assessment.Risk >= (bWasCautious ? Rules.ResumeRisk : Rules.WatchRisk)) {
        return EMythicArmedResponse::Watch;
    }
    return EMythicArmedResponse::Commit;
}

void AMythicAIController::EndEncounterCombat() {
    if (!HasAuthority() || bEncounterCombatEnded) {
        return;
    }
    bEncounterCombatEnded = true;
    ReleaseHostileTarget();
    UnbindThreatEvent();
    ThreatTable.Reset();
}

void AMythicAIController::ReleasePlayerTarget(APawn &Player) {
    ThreatTable.Remove(&Player);
    TrackEncounterSight(Player, false);
    auto *NPC = Cast<AMythicNPCCharacter>(GetPawn());
    const bool bBodyEngaged = NPC && NPC->GetEngagedTarget() == &Player;
    if (CurrentHostileTarget == &Player || (!CurrentHostileTarget && bBodyEngaged)) {
        if (NPC && NPC->CognitiveBrain) {
            NPC->CognitiveBrain->ResumeSchedule();
        }
        ReleaseHostileTarget();
    } else if (bBodyEngaged) {
        NPC->SetEngagedTarget(nullptr);
    }
    if (IsValid(AIPerception) && AIPerception->GetActorInfo(Player)) {
        AIPerception->ForgetActor(&Player);
    }
}

void AMythicAIController::ReleaseHostileTarget() {
    AActor *Previous = CurrentHostileTarget;
    CurrentHostileTarget = nullptr;
    bEncounterOrdered = false;
    bEncounterAssessed = false;
    bEngageHookFired = false;
    NextEncounterAssessmentAt = 0.0;
    EncounterResponse = EMythicArmedResponse::None;
    EncounterAdvantage = 0.0f;
    EncounterRisk = 0.0f;
    EncounterReadiness = 0.0f;
    if (AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(GetPawn())) {
        NPC->SetEngagedTarget(nullptr);
    }
    StopMovement();
    bFleeingMove = false;
    ClearFocus(EAIFocusPriority::Gameplay);
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(AttackTimerHandle);
    }
    if (Previous) {
        OnHostileTargetLost(Previous);
    }
}

void AMythicAIController::TryAttackCurrentTarget() {
    APawn *MyPawn = GetPawn();
    AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(MyPawn);
    if (!NPC || !IsValid(CurrentHostileTarget) || NPC->IsHidden() || CurrentHostileTarget->IsHidden()
        || !CurrentHostileTarget->GetActorEnableCollision()) {
        ReleaseHostileTarget();
        return;
    }

    if (UAbilitySystemComponent *MyASC = GetAbilitySystemComponent()) {
        if (MyASC->HasMatchingGameplayTag(GAS_STATE_DEAD) || MyASC->HasMatchingGameplayTag(GAS_STATE_DOWNED)) {
            ReleaseHostileTarget();
            return;
        }
    }

    if (IsDeadCombatant(CurrentHostileTarget)) {
        ReleaseHostileTarget();
        return;
    }

    if (ShouldReleaseLeash(FVector::DistSquared(MyPawn->GetActorLocation(), EngageAnchorLocation), FMath::Square(LeashRange))) {
        ReleaseHostileTarget();
        return;
    }

    RefreshLiveCell();

    EMythicDesireType CommittedDesire = EMythicDesireType::FollowSchedule;
    if (UMythicCognitiveBrainComponent *Brain = MyPawn->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
        const FMythicIntention &Intention = Brain->GetCurrentIntention();
        if (Intention.bValid) {
            CommittedDesire = Intention.Desire.Type;
        }
    }

    const auto *Creature = Cast<AMythicCreatureCharacter>(NPC);
    if (Creature && Creature->IsConfined()) {
        ReleaseHostileTarget();
        return;
    }
    const auto PreviousResponse = EncounterResponse;
    const bool bMustRetreat = NPC->IsUnarmedCivilian() || (Creature && !Creature->GetAttackAbility())
        || CommittedDesire == EMythicDesireType::Flee || CommittedDesire == EMythicDesireType::Survive;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool bReassess = !bEncounterOrdered && !bMustRetreat && Now >= NextEncounterAssessmentAt;
    if (bReassess) {
        UpdateEncounterAssessment(*MyPawn, *CurrentHostileTarget, Now);
    }
    if (bMustRetreat) {
        EncounterResponse = EMythicArmedResponse::Retreat;
    }
    else {
        EncounterResponse = bEncounterOrdered ? EMythicArmedResponse::Commit
            : ChooseMythicArmedResponse({EncounterAdvantage, EncounterRisk}, EncounterReadiness, EncounterResponse, MythicEncounter::GetTuning());
    }

    if (EncounterResponse == EMythicArmedResponse::Retreat) {
        if (!bFleeingMove || GetMoveStatus() != EPathFollowingStatus::Moving) {
            StopEncounterPath(*this);
            ClearFocus(EAIFocusPriority::Gameplay);
            const FVector MyLoc = MyPawn->GetActorLocation();
            FVector FleeDir = (MyLoc - CurrentHostileTarget->GetActorLocation()).GetSafeNormal2D();
            if (FleeDir.IsNearlyZero()) {
                FleeDir = MyPawn->GetActorForwardVector();
            }
            FVector Goal = MyLoc + FleeDir * FleeDistance;
            if (UNavigationSystemV1 *Nav = UNavigationSystemV1::GetCurrent(GetWorld())) {
                FNavLocation Projected;
                if (Nav->ProjectPointToNavigation(Goal, Projected, FVector(200.0f, 200.0f, 400.0f))) {
                    Goal = Projected.Location;
                }
            }
            MoveToLocation(Goal, 50.0f);
        }
        if (!bFleeingMove) {
            NPC->SetEngagedTarget(CurrentHostileTarget);
            bFleeingMove = true;
            NPC->SetFleeingPresentation(true);
        }
        return;
    }

    const bool bWasFleeing = bFleeingMove;
    if (bFleeingMove) {
        bFleeingMove = false;
        NPC->SetFleeingPresentation(false);
    }

    if (EncounterResponse == EMythicArmedResponse::Watch) {
        if (PreviousResponse != EncounterResponse) {
            StopEncounterPath(*this);
            NPC->SetEngagedTarget(nullptr);
            SetFocus(CurrentHostileTarget);
        }
        return;
    }

    const float DistSq = FVector::DistSquared(MyPawn->GetActorLocation(), CurrentHostileTarget->GetActorLocation());
    const bool bInRange = DistSq <= FMath::Square(MeleeAttackRange);
    const bool bNewCommitment = PreviousResponse != EncounterResponse;
    if (bNewCommitment) {
        NPC->SetEngagedTarget(CurrentHostileTarget);
        SetFocus(CurrentHostileTarget);
        if (bWasFleeing) {
            StopEncounterPath(*this);
        }
    }
    if (!bInRange && (bNewCommitment || ((bReassess || CommittedDesire == EMythicDesireType::Avenge)
        && GetMoveStatus() != EPathFollowingStatus::Moving))) {
        MoveToActor(CurrentHostileTarget, PursueAcceptanceRadius);
    }
    if (!bEngageHookFired) {
        bEngageHookFired = true;
        AActor *Target = CurrentHostileTarget;
        OnEngageHostileTarget(Target);
        if (CurrentHostileTarget != Target || !IsValid(Target)) {
            return;
        }
    }
    if (bInRange) {
        NPC->TryActivateAttack();
    }
}

namespace {
const FMythicCellCoord PatrolRing[] = {
    FMythicCellCoord(1, 0), FMythicCellCoord(0, 1), FMythicCellCoord(-1, 0), FMythicCellCoord(0, -1)
};
}

FMythicCellCoord AMythicAIController::GetPatrolCell(FMythicCellCoord Anchor, int32 LegIndex) {
    const int32 RingCount = static_cast<int32>(UE_ARRAY_COUNT(PatrolRing));
    const FMythicCellCoord &Off = PatrolRing[((LegIndex % RingCount) + RingCount) % RingCount];
    return FMythicCellCoord(Anchor.X + Off.X, Anchor.Y + Off.Y);
}

void AMythicAIController::TickIdleBehavior() {
#if WITH_DEV_AUTOMATION_TESTS
    ++TestIdleDispatchCount;
#endif
    if (IsValid(CurrentHostileTarget)) {
        return;
    }
    APawn *MyPawn = GetPawn();
    if (!MyPawn) {
        return;
    }
    if (UAbilitySystemComponent *MyASC = GetAbilitySystemComponent()) {
        if (MyASC->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
            return;
        }
    }

    if (bCompanionFollowActive) {
        return;
    }

    RefreshLiveCell();

    UMythicCognitiveBrainComponent *Brain = MyPawn->FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (!Brain) {
        return;
    }
    const FMythicIntention &Intention = Brain->GetCurrentIntention();
    if (!Intention.bValid) {
        return;
    }
    const EMythicDesireType DesireType = Intention.Desire.Type;
    const bool bGroundedTarget = (DesireType == EMythicDesireType::Defend || DesireType == EMythicDesireType::Rest
        || DesireType == EMythicDesireType::FollowSchedule || DesireType == EMythicDesireType::Avenge);
    if (DesireType != EMythicDesireType::Patrol && DesireType != EMythicDesireType::Socialize && !bGroundedTarget) {
        return;
    }
    UMythicLivingWorldSubsystem *LW = nullptr;
    UMythicTerritoryGrid *Grid = nullptr;
    LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    if (LW) {
        Grid = LW->GetTerritoryGrid();
    }
    if (!Grid) {
        return;
    }

    const bool bRoutineDesire = (DesireType == EMythicDesireType::FollowSchedule || DesireType == EMythicDesireType::Patrol
        || DesireType == EMythicDesireType::Socialize || DesireType == EMythicDesireType::Trade
        || DesireType == EMythicDesireType::Rest);
    if (bRoutineDesire) {
        const FMythicCellCoord LiveCell = Grid->WorldToCell(MyPawn->GetActorLocation());
        if (TickActivityBehavior(Brain, LW, Grid, LiveCell)) {
            return;
        }
    }

    if (DesireType == EMythicDesireType::Patrol) {
        const int32 LegCount = static_cast<int32>(UE_ARRAY_COUNT(PatrolRing));
        const FMythicCellCoord &Anchor = Intention.Desire.TargetCell;
        const FMythicCellCoord PatrolCell = GetPatrolCell(Anchor, PatrolLegIndex);
        if (!Grid->IsValidCoord(PatrolCell)) {
            PatrolLegIndex = (PatrolLegIndex + 1) % LegCount;
            return;
        }
        const FVector PatrolLoc = Grid->CellToWorld(PatrolCell);
        if (FVector::DistSquared2D(MyPawn->GetActorLocation(), PatrolLoc) <= FMath::Square(IdleMoveAcceptanceRadius)) {
            PatrolLegIndex = (PatrolLegIndex + 1) % LegCount;
        }
        else if (GetMoveStatus() != EPathFollowingStatus::Moving) {
            MoveToLocation(PatrolLoc, IdleMoveAcceptanceRadius);
        }
        return;
    }

    if (DesireType == EMythicDesireType::Socialize) {
        const auto *Towns = LW ? LW->GetSettlementRegistry() : nullptr;
        if (const auto *Settlement = Towns ? Towns->GetSettlementAtCell(Grid->WorldToCell(MyPawn->GetActorLocation())) : nullptr) {
            const FVector CenterLoc = Grid->CellToWorld(Settlement->CenterCell);
            if (FVector::DistSquared2D(MyPawn->GetActorLocation(), CenterLoc) > FMath::Square(IdleMoveAcceptanceRadius)
                && GetMoveStatus() != EPathFollowingStatus::Moving) {
                MoveToLocation(CenterLoc, IdleMoveAcceptanceRadius);
            }
        }
        return;
    }

    const FVector HomeLoc = Grid->CellToWorld(Intention.Desire.TargetCell);
    if (FVector::DistSquared2D(MyPawn->GetActorLocation(), HomeLoc) <= FMath::Square(IdleMoveAcceptanceRadius)) {
        return;
    }
    if (GetMoveStatus() != EPathFollowingStatus::Moving) {
        MoveToLocation(HomeLoc, IdleMoveAcceptanceRadius);
    }
}


AActor *AMythicAIController::ScanNearbyMerchant(float Radius, bool &bOutFound) const {
    bOutFound = false;
    const APawn *MyPawn = GetPawn();
    UWorld *World = GetWorld();
    if (!MyPawn || !World || Radius <= 0.0f) {
        return nullptr;
    }
    const FVector MyLoc = MyPawn->GetActorLocation();
    const float RadiusSq = FMath::Square(Radius);
    AActor *BestMerchant = nullptr;
    float BestDistSq = TNumericLimits<float>::Max();
    auto ConsiderMerchant = [&](AMythicNPCCharacter *NPC) {
        if (!IsValid(NPC) || NPC == MyPawn || NPC->IsHidden() || !NPC->IsMerchant()) {
            return;
        }
        const float DistSq = FVector::DistSquared(MyLoc, NPC->GetActorLocation());
        if (DistSq <= RadiusSq && DistSq < BestDistSq) {
            BestDistSq = DistSq;
            BestMerchant = NPC;
        }
    };
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (LivingWorld && LivingWorld->IsSystemActive() && !LivingWorld->GetEmbodiedActors().IsEmpty()) {
        for (const auto &Pair : LivingWorld->GetEmbodiedActors()) {
            ConsiderMerchant(Pair.Value.Get());
        }
    }
    else {
        for (TActorIterator<AMythicNPCCharacter> It(World); It; ++It) {
            ConsiderMerchant(*It);
        }
    }
    bOutFound = (BestMerchant != nullptr);
    return BestMerchant;
}

FMythicActivityContext AMythicAIController::MakeActivityContext(const UMythicClockSubsystem &Clock, FGameplayTag Role,
                                                               EMythicBiome Biome, EMythicSchedulePhase Phase) {
    FMythicActivityContext Context;
    Context.Role = Role;
    Context.Biome = Biome;
    Context.bIsDay = Clock.GetDayPhase() != EDayTime::Night;
    Context.Phase = Phase;
    return Context;
}

bool AMythicAIController::TickActivityBehavior(UMythicCognitiveBrainComponent *Brain, UMythicLivingWorldSubsystem *LW,
                                              const UMythicTerritoryGrid *Grid, FMythicCellCoord LiveCell) {
    APawn *MyPawn = GetPawn();
    AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(MyPawn);
    if (!NPC || !Brain || !Grid) {
        return false;
    }

    if (!bActivitySourceResolved) {
        bActivitySourceResolved = true;
        if (const UMythicLivingWorldSubsystem *Subsys = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
            if (const UMythicLivingWorldSettings *Settings = Subsys->GetSettings()) {
                if (UMythicActivityCatalog *Catalog = Settings->ActivityCatalog.LoadSynchronous()) {
                    CachedActivityCatalog = Catalog;
                }
            }
        }
        if (!CachedActivityCatalog.IsValid()) {
            MythicActivityDefaults::BuildDefaultActivities(DefaultActivities);
        }
    }

    TConstArrayView<FMythicActivityDef> Activities;
    if (const UMythicActivityCatalog *Catalog = CachedActivityCatalog.Get()) {
        Activities = Catalog->Activities;
    } else {
        Activities = DefaultActivities;
    }
    if (Activities.Num() == 0) {
        return false;
    }

    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Clock) {
        return false;
    }
    auto Ctx = MakeActivityContext(*Clock, Brain->GetRole(), Grid->GetBiomeAtCell(LiveCell), Brain->GetCachedSchedulePhase());
    const FMassEntityHandle SourceEntity = Brain->GetSourceEntity();
    if (UMassEntitySubsystem *EntitySubsystem = GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr) {
        FMassEntityManager &EntityManager = EntitySubsystem->GetMutableEntityManager();
        if (SourceEntity.IsValid() && EntityManager.IsEntityValid(SourceEntity)) {
            if (const FMythicIdentityFragment *Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(SourceEntity)) {
                Ctx.NameHash = Identity->NameSeed;
            }
        }
    }

    bool bAnyNeedsMerchant = false;
    for (const FMythicActivityDef &A : Activities) {
        if (A.bRequiresNearbyMerchant) {
            bAnyNeedsMerchant = true;
            break;
        }
    }
    AActor *NearbyMerchant = nullptr;
    if (bAnyNeedsMerchant) {
        bool bFound = false;
        NearbyMerchant = ScanNearbyMerchant(MerchantScanRadius, bFound);
        Ctx.bHasNearbyMerchant = bFound;
    }

    const int32 ChosenIdx = MythicActivityDefaults::PickActivityIndex(Activities, Ctx);
    if (!Activities.IsValidIndex(ChosenIdx)) {
        return false;
    }
    const FMythicActivityDef &Chosen = Activities[ChosenIdx];

    bool bHasTargetLoc = false;
    FVector TargetLoc = FVector::ZeroVector;
    AActor *TargetActor = nullptr;
    switch (Chosen.TargetKind) {
    case EMythicActivityTargetKind::HomeCell:
        TargetLoc = Grid->CellToWorld(Brain->GetHomeCell());
        bHasTargetLoc = true;
        break;
    case EMythicActivityTargetKind::WorkCell:
        TargetLoc = Grid->CellToWorld(Brain->GetCachedWorkCell());
        bHasTargetLoc = true;
        break;
    case EMythicActivityTargetKind::SettlementCenter: {
        const auto *Towns = LW ? LW->GetSettlementRegistry() : nullptr;
        if (const auto *Settlement = Towns ? Towns->GetSettlementAtCell(LiveCell) : nullptr) {
            TargetLoc = Grid->CellToWorld(Settlement->CenterCell);
            bHasTargetLoc = true;
        }
        break;
    }
    case EMythicActivityTargetKind::NearbyMerchant:
        TargetActor = NearbyMerchant;
        break;
    case EMythicActivityTargetKind::CurrentCell:
    case EMythicActivityTargetKind::BiomeWander:
    default:
        TargetLoc = Grid->CellToWorld(LiveCell);
        bHasTargetLoc = true;
        break;
    }

    const FVector MyLoc = MyPawn->GetActorLocation();
    if (TargetActor) {
        if (FVector::DistSquared2D(MyLoc, TargetActor->GetActorLocation()) > FMath::Square(IdleMoveAcceptanceRadius)) {
            if (GetMoveStatus() != EPathFollowingStatus::Moving) {
                MoveToActor(TargetActor, IdleMoveAcceptanceRadius);
            }
        } else {
            NPC->ServerSetActivity(Chosen.ActivityTag);
        }
    } else if (bHasTargetLoc) {
        if (FVector::DistSquared2D(MyLoc, TargetLoc) > FMath::Square(IdleMoveAcceptanceRadius)) {
            if (GetMoveStatus() != EPathFollowingStatus::Moving) {
                MoveToLocation(TargetLoc, IdleMoveAcceptanceRadius);
            }
        } else {
            NPC->ServerSetActivity(Chosen.ActivityTag);
        }
    } else {
        NPC->ServerSetActivity(Chosen.ActivityTag);
    }
    return true;
}

void AMythicAIController::SetCompanionFollow(bool bActive, const FString &LeaderKey) {
    bCompanionFollowActive = bActive;
    CompanionLeaderKey = LeaderKey;
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (bActive) {
        World->GetTimerManager().SetTimer(FollowTimerHandle, this, &AMythicAIController::TickCompanionFollow,
                                          CompanionFollowInterval, true);
    }
    else {
        World->GetTimerManager().ClearTimer(FollowTimerHandle);
    }
}

void AMythicAIController::TickCompanionFollow() {
    if (!bCompanionFollowActive) {
        return;
    }
    if (IsValid(CurrentHostileTarget)) {
        return;
    }
    APawn *MyPawn = GetPawn();
    if (!MyPawn) {
        return;
    }
    if (UAbilitySystemComponent *MyASC = GetAbilitySystemComponent()) {
        if (MyASC->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
            return;
        }
    }
    UMythicPlayerRegistrySubsystem *Registry = GetWorld() ? GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>() : nullptr;
    APawn *Leader = Registry ? Registry->GetPawnForKey(CompanionLeaderKey) : nullptr;
    if (!Leader) {
        return;
    }
    if (FVector::DistSquared2D(MyPawn->GetActorLocation(), Leader->GetActorLocation())
        > FMath::Square(FollowAcceptanceRadius)) {
        MoveToActor(Leader, FollowAcceptanceRadius);
    }

    RefreshLiveCell();
}

void AMythicAIController::RefreshLiveCell() {
    const auto *NPC = Cast<AMythicNPCCharacter>(GetPawn());
    if (!HasAuthority() || !NPC) {
        return;
    }

    const auto SourceEntity = NPC->GetMassSource();
    if (!SourceEntity.IsSet()) {
        return;
    }

    UWorld *World = GetWorld();
    const auto *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    const UMythicTerritoryGrid *Grid = LWS ? LWS->GetTerritoryGrid() : nullptr;
    auto *EntitySubsystem = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Grid || !EntitySubsystem) {
        return;
    }
    FMassEntityManager &EntityManager = EntitySubsystem->GetMutableEntityManager();
    if (!EntityManager.IsEntityValid(SourceEntity)) {
        return;
    }
    const FMythicCellCoord NewCell = Grid->WorldToCell(NPC->GetActorLocation());
    auto *Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(SourceEntity);
    if (Identity && Identity->EntityId == NPC->GetNPCDataRef().EntityId && Identity->Cell != NewCell) {
        Identity->Cell = NewCell;
        if (FMythicSignificanceFragment *Sig = EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(SourceEntity)) {
            Sig->bDirty = true;
        }
    }
}

void AMythicAIController::ScheduleDecisionBehavior(float Delay) {
    if (UWorld *World = GetWorld()) {
        if (auto *BrainSub = World->GetSubsystem<UMythicCognitiveBrainSubsystem>()) {
            BrainSub->ScheduleControllerBehavior(*this, Delay);
        }
    }
}

void AMythicAIController::UnregisterScheduledDecisionBehavior() {
    if (BehaviorDecisionSlot == INDEX_NONE) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        if (auto *BrainSub = World->GetSubsystem<UMythicCognitiveBrainSubsystem>()) {
            BrainSub->UnregisterScheduledController(*this);
            return;
        }
    }
    BehaviorDecisionSlot = INDEX_NONE;
}

void AMythicAIController::UnregisterIdleBehavior() {
    if (IdleDecisionSlot == INDEX_NONE) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        if (auto *BrainSub = World->GetSubsystem<UMythicCognitiveBrainSubsystem>()) {
            BrainSub->UnregisterIdleController(*this);
            return;
        }
    }
    IdleDecisionSlot = INDEX_NONE;
}

void AMythicAIController::OnUnPossess() {
    UnbindThreatEvent();
    ReleaseHostileTarget();
    if (!EncounterSightPawns.IsEmpty() && AIPerception) {
        AIPerception->ForgetAll();
    }
    EncounterSightPawns.Reset();
    SetCompanionFollow(false, FString());
    UnregisterIdleBehavior();
    UnregisterScheduledDecisionBehavior();
    if (UStateTreeComponent *Tree = Cast<UStateTreeComponent>(GetBrainComponent());
        bStopAILogicOnUnposses && Tree && Tree->IsRunning()) {
        // StateTree exit tasks need the pawn that AAIController releases before cleaning up its brain.
        Tree->StopLogic(TEXT("Unpossess"));
        FGuardValue_Bitfield(bStopAILogicOnUnposses, GetBrainComponent() != Tree);
        Super::OnUnPossess();
        return;
    }
    Super::OnUnPossess();
}

void AMythicAIController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    UnbindThreatEvent();
    UnregisterIdleBehavior();
    UnregisterScheduledDecisionBehavior();
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(AttackTimerHandle);
        World->GetTimerManager().ClearTimer(FollowTimerHandle);
    }
    Super::EndPlay(EndPlayReason);
}

void AMythicAIController::UnbindThreatEvent() {
    if (UAbilitySystemComponent *BoundASC = ThreatBoundASC.Get()) {
        if (FGameplayEventMulticastDelegate *Del = BoundASC->GenericGameplayEventCallbacks.Find(GAS_EVENT_DMG_RECEIVED)) {
            Del->RemoveAll(this);
        }
    }
    ThreatBoundASC.Reset();
    ThreatTable.Empty();
}

void AMythicAIController::HandleThreatFromHit(const FGameplayEventData *Payload) {
    if (!HasAuthority() || !Payload) {
        return;
    }
    AActor *DamageSource = const_cast<AActor *>(Payload->Instigator.Get());
    APawn *AttackerPawn = nullptr;
    AController *AttackerController = nullptr;
    APlayerState *AttackerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(DamageSource, AttackerPawn, AttackerController, AttackerState);
    AActor *Attacker = AttackerPawn ? AttackerPawn : DamageSource;
    if (!IsValid(Attacker) || Attacker == GetPawn() || IsDeadCombatant(Attacker)) {
        return;
    }

    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Payload->ContextHandle);
    const bool bHasOrigin = Hit && Hit->ResolvedDamage.Origin.IsValid();
    const auto *OriginRules = bHasOrigin ? Settings->DamageOrigins.Find(Hit->ResolvedDamage.Origin) : nullptr;
    const float ThreatWeight = bHasOrigin ? (OriginRules ? OriginRules->ThreatWeight : 0.f) : 1.f;
    const float SenseWeight = bHasOrigin ? (OriginRules ? OriginRules->DamageSenseWeight : 0.f) : 1.f;
    const float Delta = Settings->bThreatTargetingEnabled && ThreatWeight > 0.f
        ? ComputeThreatDelta(Payload->EventMagnitude * ThreatWeight, Settings->ThreatPerDamage, 0.0f) : 0.f;
    if (Delta > 0.f) {
        ThreatTable.FindOrAdd(Attacker) += Delta;
        PruneThreatTable();
    }

    const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(GetPawn());
    const UMythicLifeComponent *Life = NPC ? NPC->LifeComponent : nullptr;
    const float SenseStimulus = Hit && SenseWeight > 0.f ? Hit->ResolvedDamage.HealthLost * SenseWeight : 0.f;
    if (AttackerPawn && !AttackerPawn->IsHidden() && SenseStimulus > 0.f
        && Life && !Life->IsDead() && !Life->IsDowned() && Life->GetHealth() > 0.f) {
        // A struck NPC knows where the blow came from, whichever way it was facing.
        const FHitResult *HitResult = Payload->ContextHandle.GetHitResult();
        UAISense_Damage::ReportDamageEvent(this, GetPawn(), AttackerPawn, SenseStimulus,
            AttackerPawn->GetActorLocation(), HitResult && HitResult->bBlockingHit ? FVector(HitResult->ImpactPoint) : NPC->GetActorLocation());
    }
}

void AMythicAIController::PruneThreatTable() {
    for (auto It = ThreatTable.CreateIterator(); It; ++It) {
        if (!It.Key().IsValid() || It.Value() <= 0.0f) {
            It.RemoveCurrent();
        }
    }
}

int32 AMythicAIController::CopyThreatTable(TArray<TPair<TWeakObjectPtr<AActor>, float>> &OutThreats) const {
    OutThreats.Reset();
    OutThreats.Reserve(ThreatTable.Num());
    for (const TPair<TWeakObjectPtr<AActor>, float> &Pair : ThreatTable) {
        if (Pair.Key.IsValid()) {
            OutThreats.Add(Pair);
        }
    }
    return OutThreats.Num();
}

void AMythicAIController::CopyAIDebugState(FMythicAIDebugState &Out) const {
    Out.EngageAnchorLocation = EngageAnchorLocation;
    Out.LeashRange = LeashRange;
    Out.PatrolLegIndex = PatrolLegIndex;
    Out.bFleeingMove = bFleeingMove;
    Out.bCompanionFollowActive = bCompanionFollowActive;
    Out.CompanionLeaderKey = CompanionLeaderKey;
    Out.bHasHostileTarget = (CurrentHostileTarget != nullptr);
    Out.EncounterResponse = EncounterResponse;
    Out.bEncounterOrdered = bEncounterOrdered;
    Out.bEncounterAssessed = bEncounterAssessed;
    Out.EncounterAdvantage = EncounterAdvantage;
    Out.EncounterRisk = EncounterRisk;
    Out.EncounterReadiness = EncounterReadiness;
}

UAbilitySystemComponent *AMythicAIController::GetAbilitySystemComponent() const {
    if (const AMythicNPCCharacter *MythicNPCCharacter = Cast<AMythicNPCCharacter>(GetPawn())) {
        return MythicNPCCharacter->GetAbilitySystemComponent();
    }

    return nullptr;
}

ETeamAttitude::Type AMythicAIController::GetTeamAttitudeTowards(const AActor &Other) const {
    APawn *MyPawn = GetPawn();
    const UMythicLivingWorldSubsystem *LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const UMythicFactionDatabase *FactionDB = LW ? LW->GetFactionDatabase() : nullptr;
    const FMythicFactionId MyFaction = MythicCurrency::ResolveActorFaction(MyPawn, FactionDB);
    if (!MyFaction.IsValid() || !FactionDB) {
        return ETeamAttitude::Neutral;
    }

    const AActor *OtherActor = &Other;
    if (const AController *OtherController = Cast<AController>(OtherActor)) {
        if (OtherController->GetPawn()) {
            OtherActor = OtherController->GetPawn();
        }
    }
    const FMythicFactionId OtherFaction = MythicCurrency::ResolveActorFaction(OtherActor, FactionDB);

    if (OtherFaction.IsValid()) {
        if (OtherFaction == MyFaction) {
            return ETeamAttitude::Friendly;
        }
        // The live diplomacy relation sets the baseline stance; the NPC's authored per-faction delta
        // biases it (a raider hates the law harder than his faction does), then the shared standing
        // thresholds band the sum. Data never replaces the sim, it leans on it.
        float Stance = FactionDB->GetRelationStandingBaseline(FactionDB->GetRelationship(MyFaction, OtherFaction));
        if (const AMythicNPCCharacter *MyNPC = Cast<AMythicNPCCharacter>(MyPawn)) {
            const TMap<FGameplayTag, float> &Personal = MyNPC->GetNPCDataRef().AffiliationOverrides;
            if (Personal.Num() > 0) {
                FMythicFactionData OtherData;
                if (FactionDB->GetFaction(OtherFaction, OtherData)) {
                    if (const float *Delta = Personal.Find(OtherData.FactionTag)) {
                        Stance = FMath::Clamp(Stance + *Delta, -100.0f, 100.0f);
                    }
                }
            }
        }
        const UMythicFactionStandingComponent *StandingDefaults = GetDefault<UMythicFactionStandingComponent>();
        return UMythicFactionDatabase::BandStanding(Stance,
                                                    StandingDefaults->GetHostileThreshold(),
                                                    StandingDefaults->GetFriendlyThreshold());
    }

    if (const APawn *OtherPawn = Cast<APawn>(OtherActor)) {
        if (const AMythicPlayerState *OtherPS = OtherPawn->GetPlayerState<AMythicPlayerState>()) {
            if (const UMythicFactionStandingComponent *Standing = OtherPS->GetFactionStanding()) {
                const float StandingValue = Standing->GetStanding(MyFaction);
                if (StandingValue <= Standing->GetHostileThreshold()) {
                    return ETeamAttitude::Hostile;
                }
                if (StandingValue >= Standing->GetFriendlyThreshold()) {
                    return ETeamAttitude::Friendly;
                }
            }
        }
    }

    FMythicFactionData MyData;
    if (FactionDB->GetFaction(MyFaction, MyData) && !MyData.bCanNegotiate) {
        return ETeamAttitude::Hostile;
    }
    return ETeamAttitude::Neutral;
}
