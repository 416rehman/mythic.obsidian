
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
#include "World/LivingWorld/Crime/MythicEyes.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Settings/MythicRelationsAndLawSettings.h"

namespace {
EMythicMoralSeverity JudgeAct(const FMythicMoralAction& Act, const FMythicFactionMoralProfile& Profile) {
    return FMythicMoralSignature::EvaluateActionSeverity(Act, Profile.Ideology,
        Profile.DisapproveThreshold, Profile.CondemnThreshold, Profile.HostileThreshold);
}

/** Calls Visit for everybody who sees both the deed and who does it. Returns how many people were close enough to be checked. */
int32 VisitEyewitnesses(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, const FMythicPendingActionEvent& Pending,
    float Range, TArray<FMythicCombatQueryHit>& Nearby, TFunctionRef<void(const FMythicIdentityFragment&, const FVector&)> Visit) {
    auto& World = *Living.GetWorld();
    const auto& Act = Pending.WorldEvent;
    const auto Face = FMythicEyes::FindFace(World, Act.PerpEntityId);
    if (!Face || Range <= 0.f) return 0;
    const auto* Body = Pending.Perpetrator.Get();
    const double Now = UMythicClockSubsystem::Now(World);
    const bool bDefense = Pending.DefenseFaction.IsValid();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicWitnessCrime), false, Body);
    Query.AddIgnoredActor(UMythicCombatContactProxySubsystem::FindProxyActor(World));
    const auto* Victim = Pending.Victim.Get();
    if (Victim && MythicCurrency::ResolveEntityId(Victim) == Act.VictimEntityId) Query.AddIgnoredActor(Victim);

    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bExcludeDowned = true;
    Filter.SourceActor = Body;
    Filter.SourceEntityId = Act.PerpEntityId;
    FMythicCombatQueryResolver::QuerySphere(World, Pending.IncidentLocation, Range, Filter, Nearby);
    for (const auto& Hit : Nearby) {
        const bool bVictim = Hit.EntityId == Act.VictimEntityId;
        if (Hit.EntityId == Act.PerpEntityId || (bVictim && bDefense)) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, Hit.MassEntity);
        const auto* Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        if (!Identity || (Identity->VisibilityGroup && Identity->VisibilityGroup != Act.VisibilityGroup)
            || (bDefense && Identity->GetFaction() != Pending.DefenseFaction)) continue;
        auto Eyes = FMythicEyes::Of(Living, Row, Hit.EntityId, Now);
        if (!Eyes) continue;
        Eyes->Reach = FMath::Min(Range, Eyes->Reach);
        // Whoever is struck knows where the blow came from.
        const bool bStruck = bVictim && Pending.IsViolent();
        if (!bStruck && !Eyes->See(World, Pending.IncidentLocation, Query)) continue;
        if (Eyes->See(World, *Face, Query, bStruck)) Visit(*Identity, Eyes->Eye);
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

        const bool bDefense = PendingEvent.DefenseFaction.IsValid();
        // Whoever sees a killing remembers the killer, whether it was a crime or not.
        const bool bKilling = (Act.CategoryFlags & EMythicEventCategory::Death) && Act.PerpEntityId.IsValid();
        TArray<FMythicEyewitness, TInlineAllocator<8>> Witnesses;
        if (!PendingEvent.Verdicts.IsEmpty() || bDefense || bKilling) {
            const auto Range = ComputeStealthPerceptionRange(PendingEvent.WitnessRadius * PerceptionMul, PendingEvent.StealthPerceptionScale);
            auto Seen = FMythicBelief::About(Act, 1.f);
            Seen.Culprit = Act.PerpEntityId;
            WitnessBudget -= VisitEyewitnesses(EntityManager, *LWS, PendingEvent, Range, Nearby,
                [&](const FMythicIdentityFragment& Witness, const FVector& Place) {
                    const auto* Role = LWS->GetRoleCatalog().Find(Witness.GetRoleTag());
                    FMythicFactionMoralProfile Profile;
                    const bool bCondemns = PendingEvent.IsViolent() || (FactionDB->GetFactionMoralProfile(Witness.GetFaction(), Profile)
                        && JudgeAct(EvaluatedVector, Profile) >= EMythicMoralSeverity::Condemn);
                    Witnesses.Add({Witness.GetEntityId(), Witness.GetFaction(), Place, Role && Role->IsMilitary(), bCondemns});
                    if (!bDefense) LWS->GetMinds()->Learn(Witness.GetEntityId(), Seen, Act.WorldTime);
                });
        }
        PendingEvent.bFullyProcessed = true;
        if (bDefense) {
            TArray<FMythicEntityId, TInlineAllocator<8>> Defended;
            for (const auto& Witness : Witnesses) Defended.Add(Witness.Id);
            if (auto* Threats = World->GetSubsystem<UMythicPublicThreatSubsystem>()) Threats->CompleteDefenseWitnessPass(PendingEvent, Defended);
            continue;
        }
        if (auto* Justice = World->GetSubsystem<UMythicJusticeSubsystem>()) Justice->Report(PendingEvent, Witnesses);
        if (PendingEvent.bRepeat) continue;
        const auto& EventCell = Act.Cell;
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
            ComputeStealthPerceptionRange(HearingRadius, PendingEvent.StealthPerceptionScale));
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

            if (Identity.VisibilityGroup != 0 && Identity.VisibilityGroup != Act.VisibilityGroup) {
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

            SigPtr->AddRelevantEvents(1);

            FMythicWitnessResult Result;
            Result.WitnessEntity = WitnessEntity;
            Result.Severity = Severity;
            Result.ActionMoralVector = Act.MoralVector;
            Result.EventCategoryFlags = Act.CategoryFlags;
            Result.EventSignificance = Act.Significance;
            Result.EventWorldTime = Act.WorldTime;
            Result.EventCell = Act.Cell;
            Result.PerpFaction = Act.PrimaryFaction;
            WitnessResults.Add(Result);
        }
    }

    ActionSub->FlushProcessedEvents();
}

float UMythicWitnessPerceptionProcessor::ComputeStealthPerceptionRange(float BaseRange, float StealthScale) {
    return BaseRange * FMath::Clamp(StealthScale, 0.0f, 1.0f);
}
