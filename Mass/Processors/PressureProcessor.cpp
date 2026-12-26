
#include "Mass/Processors/PressureProcessor.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicDecisionSettings.h"
#include "Algo/MaxElement.h"
#include "Engine/World.h"

namespace {
/** A strong feeling that takes hold of those around. */
struct FSpreadingFeeling {
    FMythicCellCoord Cell;
    /** Unset when it takes hold of everybody. */
    FMythicFactionId Faction;
    FMythicFeelings Felt;
    int32 Radius = 0;

    bool Reaches(const FMythicIdentityFragment &Identity) const {
        return FMath::Abs(Identity.Cell.X - Cell.X) + FMath::Abs(Identity.Cell.Y - Cell.Y) <= Radius
            && (!Faction.IsValid() || Identity.GetFaction() == Faction);
    }
};

FMythicFeelings FindReaction(const FMythicWitnessResult &Seen, const FMythicPressureTuning &Rules) {
    float Severity = 0.f;
    switch (Seen.Severity) {
    case EMythicMoralSeverity::Disapprove: Severity = Rules.DisapproveSeverityScale; break;
    case EMythicMoralSeverity::Condemn: Severity = Rules.CondemnSeverityScale; break;
    case EMythicMoralSeverity::Hostile: Severity = Rules.HostileSeverityScale; break;
    default: return {};
    }
    Severity *= Seen.EventSignificance;

    FMythicFeelings Felt;
    auto &Threat = Felt[EMythicPressureChannel::Threat];
    const auto Is = [&Seen](uint16 Category) { return (Seen.EventCategoryFlags & Category) != 0; };
    if (Is(EMythicEventCategory::Combat)) {
        Threat += Severity;
        Felt[EMythicPressureChannel::Wrath] += Severity * Rules.CombatWrathScale;
    }
    if (Is(EMythicEventCategory::Crime)) Felt[EMythicPressureChannel::Injustice] += Severity;
    if (Is(EMythicEventCategory::Death)) Felt[EMythicPressureChannel::Grief] += Severity * Rules.DeathGriefScale;
    if (Is(EMythicEventCategory::Magic)) Threat += Severity * Rules.MagicThreatScale;
    if (Is(EMythicEventCategory::Environment)) Threat += Severity * Rules.EnvironmentThreatScale;
    if (Felt.IsZero()) Threat += Severity * Rules.DefaultThreatScale;
    return Felt;
}
}

UMythicPressureProcessor::UMythicPressureProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicWitnessPerceptionProcessor::StaticClass()->GetFName());

    HydratedEntityQuery.RegisterWithProcessor(*this);
}

void UMythicPressureProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    HydratedEntityQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HydratedEntityQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    HydratedEntityQuery.AddRequirement<FMythicPersonalityFragment>(EMassFragmentAccess::ReadOnly);
    HydratedEntityQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    HydratedEntityQuery.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
}

void UMythicPressureProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPressure_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    if (!CachedActionSubsystem.IsValid()) {
        CachedActionSubsystem = World->GetSubsystem<UMythicActionEventSubsystem>();
    }
    auto *ActionSub = CachedActionSubsystem.Get();
    if (!ActionSub || ActionSub->GetPendingWitnessResults().IsEmpty()) {
        return;
    }
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Living->IsSystemActive()) {
        return;
    }

    const auto &Settings = UMythicDecisionSettings::Get();
    const auto &Behavior = Settings.Behavior;
    const auto &Rules = Settings.Pressure;
    const double Now = UMythicClockSubsystem::Now(*World);
    auto &Minds = *Living->GetMinds();

    TMap<FMassEntityHandle, FMythicFeelings> Reactions;
    for (const auto &Seen : ActionSub->GetPendingWitnessResults()) Reactions.FindOrAdd(Seen.WitnessEntity).Add(FindReaction(Seen, Rules));

    TArray<FSpreadingFeeling> Spreading;
    for (const auto &[Entity, Felt] : Reactions) {
        const auto Row = FMassEntityView::TryMakeView(EntityManager, Entity);
        if (!Row.IsSet() || Row.HasTag<FMythicDeadTag>()) continue;
        const auto &Identity = Row.GetFragmentData<FMythicIdentityFragment>();
        const auto &Id = Identity.GetEntityId();
        Minds.Feel(Id, Felt, Now);
        Row.GetFragmentData<FMythicSignificanceFragment>().bDirty = true;

        const auto *Personality = Row.GetFragmentDataPtr<FMythicPersonalityFragment>();
        if (!Personality) continue;
        const auto Feelings = Minds.ReadFeelings(Id, Now);
        auto Strongest = EMythicPressureChannel::COUNT;
        for (int32 Index = 0; Index < PressureChannelCount; ++Index) {
            const auto Feeling = static_cast<EMythicPressureChannel>(Index);
            // Nobody gets over a loss by acting on it.
            if (Feeling == EMythicPressureChannel::Grief || Felt[Feeling] <= 0.f) continue;
            if (Strongest == EMythicPressureChannel::COUNT || Feelings[Feeling] > Feelings[Strongest]) Strongest = Feeling;
        }
        if (Strongest == EMythicPressureChannel::COUNT || Feelings[Strongest] < Behavior.VentThreshold) continue;

        const auto Weights = MakeArrayView(Personality->VentWeights);
        const auto Outlet = static_cast<EMythicVentChannel>(Algo::MaxElement(Weights) - Weights.GetData());
        if (Outlet == EMythicVentChannel::Enforce) {
            auto &Call = Spreading.Add_GetRef({Identity.Cell, Identity.GetFaction()});
            Call.Felt[EMythicPressureChannel::Injustice] = Feelings[Strongest] * Rules.GuardAssistShare;
            Call.Radius = FMath::RoundToInt32(Behavior.GuardAssistRadius);
        } else if (Outlet == EMythicVentChannel::Flee) {
            auto &Panic = Spreading.Add_GetRef({Identity.Cell});
            Panic.Felt[EMythicPressureChannel::Threat] = Feelings[Strongest] * Rules.FleeContagionShare;
            Panic.Radius = FMath::RoundToInt32(Behavior.EmotionalContagionRadius);
        }
        Minds.Relieve(Id, Strongest, Rules.PostVentRetainFraction, Now);
    }

    if (int32 Left = Rules.MaxDeferredBoostsPerFrame; !Spreading.IsEmpty()) {
        HydratedEntityQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            for (int32 Index = 0; Index < Identities.Num() && Left > 0; ++Index) {
                for (const auto &Feeling : Spreading) {
                    if (Left <= 0 || !Feeling.Reaches(Identities[Index])) continue;
                    Minds.Feel(Identities[Index].GetEntityId(), Feeling.Felt, Now);
                    --Left;
                }
            }
        });
    }

    ActionSub->FlushProcessedWitnessResults();
}
