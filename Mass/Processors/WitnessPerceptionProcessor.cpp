
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "Mass/Processors/MythicNpcEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Death/MythicCorpse.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "GameFramework/Pawn.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Player/MythicPlayerState.h"

namespace {
bool HasClearWitnessSight(UWorld &World, const FVector &Eye, const FVector &Target, FCollisionQueryParams &Query,
                          const FMythicEntityId &ThreatRemainsId = {}) {
    if (!ThreatRemainsId.IsValid()) {
        return !World.LineTraceTestByChannel(Eye, Target, ECC_Visibility, Query);
    }
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, Eye, Target, ECC_Visibility, Query)) {
        return true;
    }
    const auto *Corpse = Cast<AMythicCorpse>(Hit.GetActor());
    if (!Corpse || Corpse->GetSourceEntityId() != ThreatRemainsId) {
        return false;
    }
    Query.AddIgnoredActor(Corpse);
    return !World.LineTraceTestByChannel(Eye, Target, ECC_Visibility, Query);
}

EMythicMoralSeverity JudgeAct(const FMythicMoralAction& Act, const FMythicFactionMoralProfile& Profile) {
    return FMythicMoralSignature::EvaluateActionSeverity(Act, Profile.Ideology,
        Profile.DisapproveThreshold, Profile.CondemnThreshold, Profile.HostileThreshold);
}

int32 CollectReports(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living,
    const FMythicPendingActionEvent& Pending, float Range, const FMythicMoralAction& Act,
    FMythicCrimeRecord& Crime, TArray<FMythicCombatQueryHit>& Nearby) {
    const auto* Participant = Cast<APawn>(Pending.Perpetrator.Get());
    const auto* State = Participant ? Participant->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (!State || Participant->IsHidden() || Pending.PerpPlayerKey.IsEmpty()
        || State->GetCanonicalPlayerKey() != Pending.PerpPlayerKey || Range <= 0.f) return 0;

    auto& World = *Living.GetWorld();
    const double Now = UMythicClockSubsystem::Now(World);
    const bool bDefense = Pending.DefenseFaction.IsValid();
    const bool bAssault = Pending.CrimeKind == EMythicCrimeKind::Assault;
    const auto Remains = bDefense || Pending.CrimeKind == EMythicCrimeKind::Murder ? Pending.SubjectEntityId : FMythicEntityId{};
    const FVector Face = Participant->GetPawnViewLocation();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicWitnessCrime), false, Participant);
    Query.AddIgnoredActor(UMythicCombatContactProxySubsystem::FindProxyActor(World));
    const auto* Victim = Pending.Victim.Get();
    if (Victim && MythicCurrency::ResolveEntityId(Victim) == Pending.SubjectEntityId) Query.AddIgnoredActor(Victim);

    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bExcludeDowned = true;
    Filter.SourceActor = Participant;
    FMythicCombatQueryResolver::QuerySphere(World, Pending.IncidentLocation, Range, Filter, Nearby);
    for (const auto& Hit : Nearby) {
        const bool bVictim = Hit.EntityId == Pending.SubjectEntityId;
        if (bVictim && (!bAssault || bDefense)) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, Hit.MassEntity);
        if (!Row.IsSet()) continue;
        const auto* Identity = Row.GetFragmentDataPtr<FMythicIdentityFragment>();
        const auto* Fight = Row.GetFragmentDataPtr<FMythicNpcFightFragment>();
        if (!Identity || !Fight || Fight->Awareness <= 0.f || Identity->GetEntityId() != Hit.EntityId
            || (Identity->VisibilityGroup && Identity->VisibilityGroup != Pending.WorldEvent.VisibilityGroup)
            || (bDefense && Identity->GetFaction() != Pending.DefenseFaction)) continue;
        const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity->GetAssignment());
        const auto* Kind = Job ? nullptr : Living.FindKind(Identity->GetKindTag());
        if (!Job && !Kind) continue;
        const auto& Traits = Job ? Job->Traits : Kind->Traits;
        if (!Traits.HasTag(TAG_NPC_WITNESS) || !Living.CanRespond(Row, Hit.EntityId, Now)) continue;

        const auto& Pose = Row.GetFragmentData<FTransformFragment>().GetTransform();
        const auto& Body = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
        const auto Eye = Body.CenterAt(Pose.GetLocation()) + FVector::UpVector * (Body.HalfHeight - Body.Radius);
        const auto Reach = FMath::Min(Range, Fight->Awareness);
        const double Cosine = Job ? FMath::Cos(FMath::DegreesToRadians(Job->PeripheralVisionAngleDegrees)) : -1.;
        const auto Sees = [&](const FVector& Point) {
            const auto Offset = Point - Eye;
            if (Offset.SizeSquared() > FMath::Square(Reach)) return false;
            if (!bVictim && FVector::DotProduct(Pose.GetRotation().GetForwardVector().GetSafeNormal2D(), Offset)
                < Cosine * Offset.Size2D()) return false;
            return HasClearWitnessSight(World, Eye, Point, Query, Remains);
        };
        if ((!bVictim && !Sees(Pending.IncidentLocation)) || !Sees(Face)) continue;
        if (!bDefense) {
            auto Severity = EMythicMoralSeverity::Condemn;
            if (!bAssault) {
                FMythicFactionMoralProfile Profile;
                const auto Faction = Identity->GetFaction().IsValid() ? Identity->GetFaction() : Crime.ViolatedFaction;
                if (!Living.GetFactionDatabase()->GetFactionMoralProfile(Faction, Profile)) continue;
                Severity = JudgeAct(Act, Profile);
                if (Severity < EMythicMoralSeverity::Condemn) continue;
            }
            ++Crime.DirectWitnessCount;
            Crime.Severity = FMath::Max(Crime.Severity, Severity);
        }
        if (bVictim) Crime.bVictimReported = true;
        else Crime.BystanderWitnessIds.Add(Hit.EntityId);
    }
    return Nearby.Num();
}
}

UMythicWitnessPerceptionProcessor::UMythicWitnessPerceptionProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UMythicNpcEcologyProcessor::StaticClass()->GetFName());

    AllEntitiesQuery.RegisterWithProcessor(*this);
}

void UMythicWitnessPerceptionProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllEntitiesQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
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

    if (!ActionSub->HasRunnableReviews()) return;


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    ActionSub->RebindWitnessClaims();
    if (!ActionSub->HasRunnableReviews()) return;
    auto &PendingEvents = ActionSub->GetPendingEvents();

    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
    if (!FactionDB) {
        return;
    }

    const FMythicNpcPerceptionConfig &Perception = UMythicKnowledgeSettings::Get().Perception;
    float EnvPerceptionMul = 1.0f;
    if (const UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>(); Clock && Clock->GetDayPhase() == EDayTime::Night) {
        EnvPerceptionMul *= Perception.NightPerceptionMultiplier;
    }
    if (LWS->GetWeatherView().GetWeather().bImpairsPerception) {
        EnvPerceptionMul *= Perception.WeatherPerceptionMultiplier;
    }
    ActionSub->SetPerceptionMultiplier(EnvPerceptionMul);

    const float PerceptionMul = ActionSub->GetPerceptionMultiplier();
    const float HearingRadius = Perception.WitnessHearingRadius * PerceptionMul;
    int32 WitnessBudget = Perception.MaxWitnessEvalsPerFrame;
    const TArray<FMythicWitnessCategoryMoralOffset> &CategoryOffsets = UMythicRelationsAndLawSettings::Get().WitnessActionCategoryOffsets;
    TArray<FMythicWitnessResult> &WitnessResults = ActionSub->GetPendingWitnessResults();

    bool bIndexed = false;
    const int32 Queued = PendingEvents.Num();
    for (int32 Index = 0; Index < Queued && WitnessBudget > 0; ++Index) {
        auto& PendingEvent = PendingEvents[Index];
        if (PendingEvent.bFullyProcessed || PendingEvent.bAwaitingPawn) continue;
        // Finish one incident before yielding. Grid iteration order must not decide who can report.
        --WitnessBudget;
        const auto& Act = PendingEvent.WorldEvent;
        auto EvaluatedVector = Act.MoralVector;
        for (const auto& Shift : CategoryOffsets) {
            if (Shift.Category == Act.ActionCategory && Shift.Axis < EMythicMoralAxis::COUNT) {
                EvaluatedVector.AxisValues[static_cast<int32>(Shift.Axis)] += Shift.Offset;
            }
        }

        FMythicCrimeRecord Crime;
        Crime.IncidentId = PendingEvent.IncidentId;
        Crime.SubjectEntityId = PendingEvent.SubjectEntityId;
        Crime.ActionTag = Act.EventTag;
        Crime.Kind = PendingEvent.CrimeKind;
        Crime.PerpFaction = Act.PrimaryFaction;
        Crime.PerpPlayerKey = PendingEvent.PerpPlayerKey;
        Crime.ViolatedFaction = PendingEvent.Jurisdiction;
        Crime.Severity = EMythicMoralSeverity::Ignore;
        Crime.ActionMoralVector = Act.MoralVector;
        Crime.Cell = Act.Cell;
        Crime.WorldTime = Act.WorldTime;
        const bool bCrimeCandidate = Crime.Kind != EMythicCrimeKind::None && Crime.ViolatedFaction.IsValid()
            && !Crime.PerpPlayerKey.IsEmpty();
        const bool bDefense = PendingEvent.DefenseFaction.IsValid();
        if (bCrimeCandidate || bDefense) {
            const auto Range = ComputeStealthPerceptionRange(PendingEvent.WitnessRadius * PerceptionMul, PendingEvent.StealthPerceptionScale);
            WitnessBudget -= CollectReports(EntityManager, *LWS, PendingEvent, Range, EvaluatedVector, Crime, Nearby);
        }
        if (bDefense) {
            PendingEvent.bFullyProcessed = true;
            if (auto* Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>()) {
                Threats->CompleteDefenseWitnessPass(PendingEvent, Crime.BystanderWitnessIds);
            }
            continue;
        }
        PendingEvent.bFullyProcessed = true;
        if (Crime.DirectWitnessCount > 0) {
            const auto Claim = PendingEvent.Claim;
            ActionSub->ConfirmCrime(MoveTemp(Crime), Claim);
        }
        // Publishing the report can append to the pending array.
        const auto& Heard = PendingEvents[Index];
        if (!Heard.bProjectWitnessReactions) continue;
        const auto& Event = Heard.WorldEvent;
        const auto& EventCell = Event.Cell;
        if (!bIndexed) {
            SpatialIndex.Reset();
            AllEntitiesQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Chunk) {
                const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
                for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                    SpatialIndex.Insert(Identities[i].Cell, Chunk.GetEntity(i));
                }
            });
            bIndexed = true;
        }
        const auto EventHearingRadius = FMath::RoundToInt32(
            ComputeStealthPerceptionRange(HearingRadius, Heard.StealthPerceptionScale));
        WitnessCandidates.Reset();
        SpatialIndex.QueryRange(EventCell, EventHearingRadius, WitnessCandidates);
        for (const FMassEntityHandle WitnessEntity : WitnessCandidates) {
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

            if (!Identity.GetFaction().IsValid()) {
                continue;
            }
            FMythicFactionMoralProfile FactionProfile;
            if (!FactionDB->GetFactionMoralProfile(Identity.GetFaction(), FactionProfile)) {
                continue;
            }

            --WitnessBudget;
            const auto Severity = JudgeAct(EvaluatedVector, FactionProfile);
            if (Severity == EMythicMoralSeverity::Ignore) {
                continue;
            }

            SigPtr->RecordWitness();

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
        }
    }

    ActionSub->FlushProcessedEvents();
}

float UMythicWitnessPerceptionProcessor::ComputeStealthPerceptionRange(float BaseRange, float StealthScale) {
    return BaseRange * FMath::Clamp(StealthScale, 0.0f, 1.0f);
}
