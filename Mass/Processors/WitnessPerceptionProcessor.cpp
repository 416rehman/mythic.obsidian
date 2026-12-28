
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Mass/Processors/MythicNpcEcologyProcessor.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/Death/MythicCorpses.h"

namespace {
EMythicMoralSeverity JudgeAct(const FMythicMoralAction& Act, const FMythicFactionMoralProfile& Profile) {
    return FMythicMoralSignature::EvaluateActionSeverity(Act, Profile.Ideology,
        Profile.DisapproveThreshold, Profile.CondemnThreshold, Profile.HostileThreshold);
}

FMythicMoralAction WeighAct(const FMythicWorldEvent& Act) {
    auto Weighed = Act.MoralVector;
    for (const auto& Shift : UMythicRelationsAndLawSettings::Get().WitnessActionCategoryOffsets) {
        if (Shift.Category == Act.ActionCategory && Shift.Axis < EMythicMoralAxis::COUNT) {
            Weighed.AxisValues[static_cast<int32>(Shift.Axis)] += Shift.Offset;
        }
    }
    return Weighed;
}

/** How far an act is heard in this weather, in centimeters. */
float FindNoise(const FMythicPendingActionEvent& Pending, const FMythicAir& Air) {
    const auto& Senses = FMythicSensesConfig::Get();
    const auto* Rule = Senses.FindSign(Pending.WorldEvent.EventTag);
    if (!Rule && Pending.IsViolent()) Rule = Senses.FindSign(TAG_Sign_Noise_Fight);
    return Rule ? Rule->Reach * Air.Quiet : 0.f;
}
}

UMythicWitnessPerceptionProcessor::UMythicWitnessPerceptionProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;
    // Acts come from the store and people from the spatial grid, so there is no query to prune by.
    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UMythicNpcEcologyProcessor::StaticClass()->GetFName());
}

int32 UMythicWitnessPerceptionProcessor::Ask(const FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living,
    const FMythicPendingActionEvent& Pending, const FMythicAir& Air, FReview& Review) {
    auto& World = *Living.GetWorld();
    const auto& Act = Pending.WorldEvent;
    const bool bDefense = Pending.DefenseFaction.IsValid();
    // Whoever sees a killing remembers the killer, whether it was a crime or not.
    const bool bKilling = (Act.CategoryFlags & EMythicEventCategory::Death) && Act.PerpEntityId.IsValid();
    // So does whoever sees something that people will talk about, such as mercy or cruelty.
    const bool bNotable = Act.PerpEntityId.IsValid() && Act.Significance > GetDefault<UMythicWorldRecordSettings>()->ChronicleMinSignificance;
    const auto Face = !Pending.Verdicts.IsEmpty() || bDefense || bKilling || bNotable ? FMythicEyes::FindFace(World, Act.PerpEntityId) : TOptional<FVector>();
    const bool bShocks = !bDefense && !Pending.bRepeat;
    if (!Face && !bShocks) return 0;

    FMythicPresence Scene, Doer;
    Scene.ReadLight(Air, Pending.IncidentLocation, false);
    if (Face) Doer = FMythicEyes::FindPresence(World, Act.PerpEntityId, Air);
    Doer.Share = Pending.Share;

    const auto* Body = Pending.Perpetrator.Get();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicWitnessCrime), false, Body);
    Query.AddIgnoredActor(UMythicCombatContactProxySubsystem::FindProxyActor(World));
    const auto* Victim = Pending.Victim.Get();
    if (Victim && MythicCurrency::ResolveEntityId(Victim) == Act.VictimEntityId) Query.AddIgnoredActor(Victim);
    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bExcludeDowned = true;
    Filter.SourceActor = Body;
    Filter.SourceEntityId = Act.PerpEntityId;
    const auto& Roles = Living.GetRoleCatalog();
    const float Noise = FindNoise(Pending, Air);
    const float WallShare = FMythicSensesConfig::Get().WallShare;
    FMythicCombatQueryResolver::QuerySphere(World, Pending.IncidentLocation, FMath::Max(Roles.FarthestSight, Noise * Roles.BestHearing), Filter, Nearby);

    const auto& Factions = *Living.GetFactionDatabase();
    const auto Weighed = WeighAct(Act);
    const double Now = UMythicClockSubsystem::Now(World);
    for (const auto& Hit : Nearby) {
        const bool bVictim = Hit.EntityId == Act.VictimEntityId;
        if (Hit.EntityId == Act.PerpEntityId || (bVictim && bDefense)) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, Hit.MassEntity);
        const auto* Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        if (!Identity || (Identity->VisibilityGroup && Identity->VisibilityGroup != Act.VisibilityGroup)
            || (bDefense && Identity->GetFaction() != Pending.DefenseFaction)) continue;

        FMythicFactionMoralProfile Profile;
        const bool bJudges = Factions.GetFactionMoralProfile(Identity->GetFaction(), Profile);
        FOnlooker One{Hit.MassEntity};
        One.Severity = bJudges ? JudgeAct(Weighed, Profile) : EMythicMoralSeverity::Ignore;
        const bool bShocked = bShocks && One.Severity != EMythicMoralSeverity::Ignore;
        const bool bTells = Face && FMythicEyes::IsWitness(Living, *Identity);
        if (!bShocked && !bTells) continue;
        auto View = FMythicEyes::Of(Living, Row, Hit.EntityId, Now, Air);
        if (!View) continue;

        One.bStruck = bVictim && Pending.IsViolent();
        if (One.bStruck) View->Cosine = -1.;
        const auto Deed = FMythicSightCheck::Make(*View, Pending.IncidentLocation, Scene, Air);
        const float Hearing = bShocked ? Noise * View->Senses->Hearing : 0.f;
        One.bSees = Deed.Judge() == EMythicSight::Seen;
        One.bHears = Deed.Distance <= Hearing;
        One.bHearsThroughWalls = Deed.Distance <= Hearing * WallShare;
        const bool bKnowsFace = bTells && (One.bStruck || One.bSees)
            && FMythicSightCheck::Make(*View, *Face, Doer, Air).Judge() == EMythicSight::Seen;
        if (!One.bStruck && !One.bSees && !One.bHears) continue;

        const auto* Role = Roles.Find(Identity->GetRoleTag());
        One.Who = {Hit.EntityId, Identity->GetFaction(), Role && Role->IsMilitary()};
        const bool bAlreadyKnows = One.bStruck || (One.bHearsThroughWalls && !bKnowsFace);
        if (!bAlreadyKnows) {
            const FVector Aim = FMythicEyes::FindSurface(Living, Act.VictimEntityId, View->Eye, Pending.IncidentLocation);
            One.Deed = Review.Lines.Add(World, View->Eye, Aim, Query);
        }
        if (bKnowsFace) One.Face = Review.Lines.Add(World, View->Eye, *Face, Query);
        Review.Onlookers.Add(MoveTemp(One));
    }
    return Nearby.Num();
}

void UMythicWitnessPerceptionProcessor::Conclude(const FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, const FReview& Review,
    const FMythicPendingActionEvent& Pending, TArray<FMythicWitnessResult>& Shocked) {
    const auto& World = *Living.GetWorld();
    const auto& Act = Pending.WorldEvent;
    const bool bDefense = Pending.DefenseFaction.IsValid();
    const auto IsClear = [&Review](int32 Line) { return Line != INDEX_NONE && Review.Lines.IsClear(Line); };
    TArray<FMythicEyewitness, TInlineAllocator<8>> Witnesses;
    TArray<FMassEntityHandle, TInlineAllocator<8>> Bodies;
    for (const auto& One : Review.Onlookers) {
        if ((!One.bStruck && !IsClear(One.Deed)) || !IsClear(One.Face)) continue;
        Witnesses.Add(One.Who);
        Bodies.Add(One.Entity);
    }
    if (bDefense) {
        TArray<FMythicEntityId, TInlineAllocator<8>> Defended;
        for (const auto& Witness : Witnesses) Defended.Add(Witness.Id);
        if (auto* Threats = World.GetSubsystem<UMythicPublicThreatSubsystem>()) Threats->CompleteDefenseWitnessPass(Pending, Defended);
        return;
    }
    auto Seen = FMythicBelief::About(Act, 1.f);
    Seen.Culprit = Act.PerpEntityId;
    for (const auto& Witness : Witnesses) Living.GetMinds()->Learn(Witness.Id, Seen, Act.WorldTime);
    if (Act.CategoryFlags & EMythicEventCategory::Death) {
        const auto Killer = MythicCurrency::ResolveNpc(World, Act.PerpEntityId);
        const auto* Person = Killer.IsSet() ? Killer.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        // People tell of whom they killed themselves.
        if (!Witnesses.IsEmpty() || (Person && Person->GetRoleTag().IsValid())) Living.GetCorpses()->MarkKnown(Act.VictimEntityId);
    }
    if (auto* Justice = World.GetSubsystem<UMythicJusticeSubsystem>()) Justice->Report(Pending, Witnesses);
    auto* Brain = Pending.Verdicts.IsEmpty() ? nullptr : World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    // Whether anybody does something about it is up to them.
    for (int32 I = 0; Brain && I < Witnesses.Num(); ++I) Brain->LookInto(Bodies[I], Witnesses[I].Id, Act.WorldTime);
    if (Pending.bRepeat) return;

    for (const auto& One : Review.Onlookers) {
        const bool bNoticed = One.bStruck || One.bHearsThroughWalls || IsClear(One.Deed);
        if (!bNoticed || One.Severity == EMythicMoralSeverity::Ignore) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, One.Entity);
        auto* Significance = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicSignificanceFragment>() : nullptr;
        if (!Significance) continue;
        Significance->AddRelevantEvents(1);
        auto& Result = Shocked.AddDefaulted_GetRef();
        Result.WitnessEntity = One.Entity;
        Result.Severity = One.Severity;
        Result.ActionMoralVector = Act.MoralVector;
        Result.EventCategoryFlags = Act.CategoryFlags;
        Result.EventSignificance = Act.Significance;
        Result.EventWorldTime = Act.WorldTime;
        Result.EventCell = Act.Cell;
    }
}

void UMythicWitnessPerceptionProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWitnessPerception_Execute);
    auto *World = GetWorld();
    auto *Acts = World ? World->GetSubsystem<UMythicActionEventSubsystem>() : nullptr;
    auto *Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!Acts || !Acts->HasRunnableReviews() || !Living || !Living->IsSystemActive()) return;
    Acts->RebindWitnessClaims();
    if (!Acts->HasRunnableReviews()) return;

    auto &Pending = Acts->GetPendingEvents();
    const auto Air = FMythicAir::Read(*World);
    int32 Budget = FMythicSensesConfig::Get().MaxWitnessEvalsPerFrame;
    for (auto &Act : Pending) {
        if (Budget <= 0) break;
        if (Act.bFullyProcessed || Act.bAwaitingPawn || Act.Review) continue;
        // Finish one incident before yielding. Grid iteration order must not decide who can report.
        Act.Review = ++LastReview;
        auto &Review = Reviews.AddDefaulted_GetRef();
        Review.Act = Act.Review;
        Budget -= 1 + Ask(EntityManager, *Living, Act, Air, Review);
    }

    int32 Answered = 0;
    for (; Answered < Reviews.Num() && Reviews[Answered].Lines.AreReady(); ++Answered) {
        const auto &Review = Reviews[Answered];
        // A loaded world replaces the acts, and its own ones have not been looked into yet.
        auto *Row = Pending.FindByPredicate([&Review](const auto &Act) { return Act.Review == Review.Act; });
        if (!Row) continue;
        Row->bFullyProcessed = true;
        // A conviction can add acts to the store.
        const auto Act = *Row;
        Conclude(EntityManager, *Living, Review, Act, Acts->GetPendingWitnessResults());
    }
    Reviews.RemoveAt(0, Answered);
    Acts->FlushProcessedEvents();
}
