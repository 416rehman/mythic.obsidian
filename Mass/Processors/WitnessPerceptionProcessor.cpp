
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "AbilitySystemComponent.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicPlayerState.h"

namespace {
constexpr float CrimeWitnessSightRange = 1800.f;
constexpr int32 MaxViolenceBystanderEvals = 8;

bool CanWitnessCrime(UWorld &World, const AMythicNPCCharacter *Witness, const FMythicPendingActionEvent &PendingEvent,
                     float Range) {
    const AActor *Perpetrator = PendingEvent.Perpetrator.Get();
    const AActor *Victim = PendingEvent.Victim.Get();
    if (!IsValid(Witness) || Witness->IsHidden() || Witness == Perpetrator || Witness == Victim
        || (Witness->LifeComponent && Witness->LifeComponent->IsDead())) {
        return false;
    }
    FVector Eye;
    FRotator View;
    Witness->GetActorEyesViewPoint(Eye, View);
    const FVector Incident = PendingEvent.IncidentLocation + FVector(0.f, 0.f, 35.f);
    const FVector ToIncident = Incident - Eye;
    if (ToIncident.SizeSquared() > FMath::Square(Range) || (View.Vector() | ToIncident.GetSafeNormal()) < 0.f) {
        return false;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicWitnessCrime), false, Witness);
    Query.AddIgnoredActor(Perpetrator);
    Query.AddIgnoredActor(Victim);
    return !World.LineTraceTestByChannel(Eye, Incident, ECC_Visibility, Query);
}

bool CanReportViolence(const AMythicNPCCharacter &NPC) {
    const UMythicLifeComponent *Life = NPC.LifeComponent;
    const UAbilitySystemComponent *AbilitySystem = NPC.GetAbilitySystemComponent();
    return !NPC.IsA<AMythicCreatureCharacter>() && !NPC.IsHidden() && NPC.IsBodyReadyForLocalPresentation()
        && Life && Life->IsInitialized() && !Life->IsDead() && !Life->IsDowned() && Life->GetHealth() > 0.f
        && AbilitySystem && AbilitySystem->HasMatchingGameplayTag(AI_KIND_HUMANOID)
        && !AbilitySystem->HasMatchingGameplayTag(AI_KIND_CREATURE)
        && !AbilitySystem->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED)
        && !AbilitySystem->HasMatchingGameplayTag(GAS_DEBUFF_FROZEN);
}

bool CanIdentifyAssailant(UWorld &World, const AMythicNPCCharacter &NPC, const APawn &Assailant,
                         const AActor *Victim, float Range, bool bRequireFacing) {
    FVector Eye;
    FRotator View;
    NPC.GetActorEyesViewPoint(Eye, View);
    const FVector Target = Assailant.GetPawnViewLocation();
    const FVector ToAssailant = Target - Eye;
    if (ToAssailant.SizeSquared() > FMath::Square(Range)
        || (bRequireFacing && (View.Vector() | ToAssailant.GetSafeNormal()) < 0.f)) {
        return false;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicIdentifyAssailant), false, &NPC);
    Query.AddIgnoredActor(&Assailant);
    Query.AddIgnoredActor(Victim);
    return !World.LineTraceTestByChannel(Eye, Target, ECC_Visibility, Query);
}

void CollectViolenceReports(UWorld &World, UMythicFactionDatabase &FactionDB,
                            const FMythicPendingActionEvent &Pending, float Range, int32 &Budget,
                            FMythicCrimeRecord &Crime) {
    const APawn *Assailant = Cast<APawn>(Pending.Perpetrator.Get());
    const AMythicPlayerState *PlayerState = Assailant ? Assailant->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (!PlayerState || Assailant->IsHidden() || PlayerState->GetCanonicalPlayerKey() != Crime.PerpPlayerKey
        || Range <= 0.f) {
        return;
    }
    const AActor *Victim = Pending.Victim.Get();
    const bool bAssault = Crime.Kind == EMythicCrimeKind::Assault;
    if (const auto *InjuredNPC = Cast<AMythicNPCCharacter>(Victim);
        bAssault && Budget > 0 && InjuredNPC && Crime.SubjectEntityId.IsValid()
        && InjuredNPC->GetNPCDataRef().EntityId == Crime.SubjectEntityId) {
        --Budget;
        if (CanReportViolence(*InjuredNPC) && CanIdentifyAssailant(World, *InjuredNPC, *Assailant, Victim, Range, false)) {
            Crime.bVictimReported = true;
            Crime.DirectWitnessCount = 1;
            Crime.Severity = EMythicMoralSeverity::Condemn;
        }
    }

    if (Budget <= 0) {
        return;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicFindViolenceWitnesses), false, Assailant);
    Query.AddIgnoredActor(Victim);
    TArray<FOverlapResult> Nearby;
    World.OverlapMultiByObjectType(Nearby, Pending.IncidentLocation, FQuat::Identity,
        FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(Range), Query);
    TArray<const AMythicNPCCharacter *, TInlineAllocator<16>> Bystanders;
    for (const FOverlapResult &Overlap : Nearby) {
        if (const auto *NPC = Cast<AMythicNPCCharacter>(Overlap.GetActor()); NPC && NPC != Victim) {
            Bystanders.AddUnique(NPC);
        }
    }
    Bystanders.Sort([&Pending](const AMythicNPCCharacter &A, const AMythicNPCCharacter &B) {
        return FVector::DistSquared(A.GetActorLocation(), Pending.IncidentLocation)
            < FVector::DistSquared(B.GetActorLocation(), Pending.IncidentLocation);
    });

    const int32 BystanderEvals = FMath::Min3(Bystanders.Num(), Budget, MaxViolenceBystanderEvals);
    Budget -= BystanderEvals;
    for (int32 Index = 0; Index < BystanderEvals; ++Index) {
        const AMythicNPCCharacter &Witness = *Bystanders[Index];
        if (!CanReportViolence(Witness) || !CanWitnessCrime(World, &Witness, Pending, Range)
            || !CanIdentifyAssailant(World, Witness, *Assailant, Victim, Range, true)) {
            continue;
        }

        EMythicMoralSeverity Severity = EMythicMoralSeverity::Condemn;
        if (!bAssault) {
            const auto *Brain = Witness.FindComponentByClass<UMythicCognitiveBrainComponent>();
            const FMythicFactionId WitnessFaction = Brain && Brain->GetFaction().IsValid()
                ? Brain->GetFaction() : Crime.ViolatedFaction;
            FMythicFactionMoralProfile Profile;
            if (!FactionDB.GetFactionMoralProfile(WitnessFaction, Profile)) {
                continue;
            }
            Severity = FMythicMoralSignature::EvaluateActionSeverity(Crime.ActionMoralVector, Profile.Ideology,
                Profile.DisapproveThreshold, Profile.CondemnThreshold, Profile.HostileThreshold);
            if (Severity < EMythicMoralSeverity::Condemn) {
                continue;
            }
        }

        ++Crime.DirectWitnessCount;
        Crime.Severity = FMath::Max(Crime.Severity, Severity);
        const FMythicEntityId &WitnessId = Witness.GetNPCDataRef().EntityId;
        if (WitnessId.IsValid() && Crime.BystanderWitnessIds.Num() < 4) {
            Crime.BystanderWitnessIds.AddUnique(WitnessId);
        }
    }
}
}

UMythicWitnessPerceptionProcessor::UMythicWitnessPerceptionProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(TEXT("UMythicPopulationSpawnerProcessor"));
    ExecutionOrder.ExecuteAfter.Add(TEXT("UMythicCreatureEcologyProcessor"));

    AllEntitiesQuery.RegisterWithProcessor(*this);
}

void UMythicWitnessPerceptionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllEntitiesQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    AllEntitiesQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
}

void UMythicWitnessPerceptionProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWitnessPerception_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    if (!CachedActionSubsystem.IsValid()) {
        CachedActionSubsystem = World->GetSubsystem<UMythicActionEventSubsystem>();
    }

    UMythicActionEventSubsystem *ActionSub = CachedActionSubsystem.Get();
    if (!ActionSub) {
        return;
    }

    TArray<FMythicPendingActionEvent> &PendingEvents = ActionSub->GetPendingEvents();
    if (PendingEvents.Num() == 0) {
        return;
    }

    UGameInstance *GI = World->GetGameInstance();
    if (!GI) {
        return;
    }

    UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicLivingWorldSettings *Settings = LWS->GetSettings();
    if (!Settings) {
        return;
    }

    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
    if (!FactionDB) {
        return;
    }

    float EnvPerceptionMul = 1.0f;
    if (const UMythicEnvironmentSubsystem *Env = GI->GetSubsystem<UMythicEnvironmentSubsystem>()) {
        if (const AMythicEnvironmentController *Ctrl = Env->GetEnvironmentController()) {
            if (Env->GetDayTime() == EDayTime::Night) {
                EnvPerceptionMul *= Settings->NightPerceptionMultiplier;
            }
            if (const UWeatherType *Weather = Ctrl->GetCurrentWeather()) {
                if (Weather->bImpairsPerception) {
                    EnvPerceptionMul *= Settings->WeatherPerceptionMultiplier;
                }
            }
        }
    }
    ActionSub->SetPerceptionMultiplier(EnvPerceptionMul);

    const float PerceptionMul = ActionSub->GetPerceptionMultiplier();
    const int32 BaseHearingRadius = Settings->WitnessHearingRadius;
    const int32 EffectiveHearingRadius = FMath::Max(1, FMath::RoundToInt32(BaseHearingRadius * PerceptionMul));
    int32 WitnessBudget = Settings->MaxWitnessEvalsPerFrame;
    TArray<FMythicWitnessResult> &WitnessResults = ActionSub->GetPendingWitnessResults();

    SpatialIndex.Reset();
    AllEntitiesQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        for (int32 i = 0; i < NumEntities; ++i) {
            SpatialIndex.Insert(IdentityView[i].Cell, ChunkContext.GetEntity(i));
        }
    });

    for (FMythicPendingActionEvent &PendingEvent : PendingEvents) {
        if (PendingEvent.bFullyProcessed) {
            continue;
        }
        if (WitnessBudget <= 0) {
            break;
        }

        const FMythicWorldEvent &Event = PendingEvent.WorldEvent;
        const FMythicCellCoord &EventCell = Event.Cell;

        const int32 EventHearingRadius = FMath::Max(1, FMath::RoundToInt32(
            ComputeStealthPerceptionRange(static_cast<float>(EffectiveHearingRadius), PendingEvent.StealthPerceptionScale)));

        FMythicCrimeRecord Crime;
        Crime.IncidentId = PendingEvent.IncidentId;
        Crime.SubjectEntityId = PendingEvent.SubjectEntityId;
        Crime.Kind = PendingEvent.CrimeKind;
        Crime.PerpFaction = Event.PrimaryFaction;
        Crime.PerpPlayerKey = PendingEvent.PerpPlayerKey;
        Crime.ViolatedFaction = PendingEvent.Jurisdiction;
        Crime.Severity = EMythicMoralSeverity::Ignore;
        Crime.ActionMoralVector = Event.MoralVector;
        Crime.Cell = EventCell;
        Crime.WorldTime = Event.WorldTime;
        const bool bCrimeCandidate = Crime.Kind != EMythicCrimeKind::None && Crime.ViolatedFaction.IsValid()
            && !Crime.PerpPlayerKey.IsEmpty();
        const float WitnessSightRange = CrimeWitnessSightRange * PerceptionMul * PendingEvent.StealthPerceptionScale;
        const bool bViolenceCrime = Crime.Kind == EMythicCrimeKind::Assault || Crime.Kind == EMythicCrimeKind::Murder;
        if (bCrimeCandidate && bViolenceCrime) {
            CollectViolenceReports(*World, *FactionDB, PendingEvent, WitnessSightRange, WitnessBudget, Crime);
        }

        WitnessCandidates.Reset();
        SpatialIndex.QueryRange(EventCell, EventHearingRadius, WitnessCandidates);

        for (const FMassEntityHandle WitnessEntity : WitnessCandidates) {
                if (WitnessBudget <= 0) {
                    break;
                }
                const FMythicIdentityFragment *IdPtr = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(WitnessEntity);
                FMythicSignificanceFragment *SigPtr = EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(WitnessEntity);
                if (!IdPtr || !SigPtr) {
                    continue;
                }
                const FMythicIdentityFragment &Identity = *IdPtr;

                const int32 CellDist = FMath::Abs(Identity.Cell.X - EventCell.X)
                    + FMath::Abs(Identity.Cell.Y - EventCell.Y);

                if (CellDist > EventHearingRadius) {
                    continue;
                }

                if (Identity.VisibilityGroup != 0 && Identity.VisibilityGroup != Event.VisibilityGroup) {
                    continue;
                }

                if (!Identity.Faction.IsValid()) {
                    continue;
                }
                FMythicFactionMoralProfile FactionProfile;
                if (!FactionDB->GetFactionMoralProfile(Identity.Faction, FactionProfile)) {
                    continue;
                }

                --WitnessBudget;
                ++PendingEvent.WitnessesProcessed;

                FMythicMoralAction EvaluatedVector = Event.MoralVector;

                switch (Event.ActionCategory) {
                case EMythicActionCategory::Magic_Damage:
                    EvaluatedVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Arcane)] += 0.5f;
                    break;
                case EMythicActionCategory::Magic_Healing:
                    EvaluatedVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Arcane)] += 0.3f;
                    EvaluatedVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Mercy)] += 0.5f;
                    break;
                case EMythicActionCategory::Magic_Forbidden:
                    EvaluatedVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Sanctity)] -= 1.0f;
                    EvaluatedVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Arcane)] += 0.8f;
                    break;
                default:
                    break;
                }

                const EMythicMoralSeverity Severity = FMythicMoralSignature::EvaluateActionSeverity(
                    EvaluatedVector,
                    FactionProfile.Ideology,
                    FactionProfile.DisapproveThreshold,
                    FactionProfile.CondemnThreshold,
                    FactionProfile.HostileThreshold
                    );

                if (Severity == EMythicMoralSeverity::Ignore) {
                    continue;
                }

                FMythicSignificanceFragment &Significance = *SigPtr;
                Significance.bDirty = true;
                Significance.RelevantEventCount = static_cast<uint16>(FMath::Min<uint32>(static_cast<uint32>(Significance.RelevantEventCount) + 1u, 0xFFFFu));

                FMythicWitnessResult Result;
                Result.WitnessEntity = WitnessEntity;
                Result.Severity = Severity;
                Result.ActionMoralVector = Event.MoralVector;
                Result.EventCategoryFlags = Event.CategoryFlags;
                Result.EventSignificance = Event.Significance;
                Result.EventWorldTime = Event.WorldTime;
                Result.EventCell = Event.Cell;
                Result.PerpFaction = Event.PrimaryFaction;
                WitnessResults.Add(Result);

                if (bCrimeCandidate && !bViolenceCrime && Severity >= EMythicMoralSeverity::Condemn
                    && CanWitnessCrime(*World, LWS->FindEmbodiedActor(WitnessEntity), PendingEvent, WitnessSightRange)) {
                    Crime.Severity = FMath::Max(Crime.Severity, Severity);
                    if (Crime.DirectWitnessCount < MAX_uint16) {
                        ++Crime.DirectWitnessCount;
                    }
                }

                UE_LOG(LogMythLivingWorld, Verbose, TEXT("Witness: Entity in cell %s saw event at %s — Severity=%d"),
                       *Identity.Cell.ToString(), *EventCell.ToString(), static_cast<int32>(Severity));
        }

        if (Crime.DirectWitnessCount > 0) {
            ActionSub->ConfirmCrime(MoveTemp(Crime));
        }
        PendingEvent.bFullyProcessed = true;
    }

    ActionSub->FlushProcessedEvents();
}

float UMythicWitnessPerceptionProcessor::ComputeStealthPerceptionRange(float BaseRange, float StealthScale) {
    return BaseRange * FMath::Clamp(StealthScale, 0.0f, 1.0f);
}
