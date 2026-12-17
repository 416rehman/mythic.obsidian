
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Settings/MythicPopulationSettings.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "AI/Party/MythicPartyTypes.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "AbilitySystemInterface.h"
#include "AbilitySystemComponent.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Mass/MythicNpcAgent.h"
#include "Player/MythicPlayerController.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Dialogue/DialogueSelector.h"
#include "World/LivingWorld/Dialogue/MythicDialogueTypes.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "Async/ParallelFor.h"
#include "MassSimulationSubsystem.h"
#include "ProfilingDebugging/CountersTrace.h"

DEFINE_LOG_CATEGORY(LogMythCognition);


TRACE_DECLARE_INT_COUNTER(MythicDecisionRows, TEXT("Mythic/Decision/Scored"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionCells, TEXT("Mythic/Decision/CellsRead"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionExpired, TEXT("Mythic/Decision/RecordsOutsideRetention"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionDeferred, TEXT("Mythic/Decision/Deferred"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionScratch, TEXT("Mythic/Decision/ScratchBytes"));

namespace MythicBrain {
    enum EEmotion : uint8 {
        Despair = 1 << 0,
        Fear = 1 << 1,
        Grief = 1 << 2,
        Joy = 1 << 3
    };

    float ScheduleUtility(EMythicSchedulePhase Phase, const FMythicDecisionUtility &Rules) {
        return Phase == EMythicSchedulePhase::Work ? Rules.WorkScheduled : Rules.WorkIdle;
    }
}

struct FMythicBrainBatch {
    struct FDecision {
        FMythicPersonalityFragment Personality;
        float Pressure[PressureChannelCount];
        FMythicCellCoord Home;
        EMythicSchedulePhase Phase;
        TConstArrayView<FMythicBelief> Beliefs;
        float Scores[DesireTypeCount] = {};
        FMythicCellCoord DefenseTarget;
        FMythicCellCoord GrievanceTarget;
        float Hunger;
        float Thirst;
        float TotalPressure = 0.f;

        FDecision(float HungerAtRead, float ThirstAtRead) : Hunger(HungerAtRead), Thirst(ThirstAtRead) {}

        float &Score(EMythicDesireType Type) { return Scores[static_cast<int32>(Type)]; }

        void Evaluate(const FMythicDecisionUtility &Rules, float DespairThreshold) {
            const auto Vent = [&](EMythicVentChannel Channel) { return Personality.VentWeights[static_cast<int32>(Channel)]; };
            const float Fight = Vent(EMythicVentChannel::Fight);
            const float Rally = Vent(EMythicVentChannel::Rally);
            const float Exploit = Vent(EMythicVentChannel::Exploit);
            const float Threat = Pressure[static_cast<int32>(EMythicPressureChannel::Threat)];
            const float Grief = Pressure[static_cast<int32>(EMythicPressureChannel::Grief)];
            const float Wrath = Pressure[static_cast<int32>(EMythicPressureChannel::Wrath)];
            const float Injustice = Pressure[static_cast<int32>(EMythicPressureChannel::Injustice)];
            const float Desire = Pressure[static_cast<int32>(EMythicPressureChannel::Desire)];

            DefenseTarget = GrievanceTarget = Home;
            float StrongestNearby = 0.f;
            float Strongest = 0.f;
            float Defense = 0.f;
            float Opportunity = 0.f;
            float Famine = 0.f;
            for (const auto &Belief : Beliefs) {
                if (FMath::Abs(Belief.Cell.X - Home.X) <= Rules.DefenseRadius
                    && FMath::Abs(Belief.Cell.Y - Home.Y) <= Rules.DefenseRadius) {
                    Defense += Belief.Confidence * Rules.DefenseConfidence;
                    if (Belief.Confidence > StrongestNearby) {
                        StrongestNearby = Belief.Confidence;
                        DefenseTarget = Belief.Cell;
                    }
                }
                if (Belief.Confidence > Strongest) {
                    Strongest = Belief.Confidence;
                    GrievanceTarget = Belief.Cell;
                }
                if (Belief.EventTag == TAG_LIVINGWORLD_EVENT_FACTION_FAMINE) {
                    Famine = FMath::Max(Famine, Belief.Confidence);
                }
                if (Belief.Confidence > Rules.OpportunityThreshold) {
                    Opportunity += Rules.OpportunityScale;
                }
            }
            Score(EMythicDesireType::Survive) = Threat * Threat * (Rules.SurvivalBias + Vent(EMythicVentChannel::Flee)) * Rules.SurvivalScale;
            Score(EMythicDesireType::Defend) = Defense * (Fight + Rally * Rules.DefenseLoyalty) * Rules.DefenseScale;
            Score(EMythicDesireType::Avenge) = (Wrath * Rules.WrathWeight + Grief * Rules.GriefWeight) * Fight * Rules.RevengeScale;
            Score(EMythicDesireType::Patrol) = Vent(EMythicVentChannel::Enforce) * Rules.PatrolScale;
            const float Demand = FMath::Max(Hunger, Thirst);
            Score(EMythicDesireType::Trade) = FMath::Max(Exploit, Demand) * FMath::Max(0.f, 1.f - Threat) * Rules.TradeScale;
            Score(EMythicDesireType::Socialize) = (Vent(EMythicVentChannel::Tend) + Rally) * Rules.SocialScale;
            Score(EMythicDesireType::Rest) = Phase == EMythicSchedulePhase::Rest ? Rules.RestScheduled : Rules.RestIdle;
            const float PressureToExploit = FMath::Max(Desire, Hunger * Famine * Exploit);
            Score(EMythicDesireType::Exploit) = FMath::Min(
                (Exploit * Rules.ExploitWeight + PressureToExploit * Rules.DesireWeight) * (1.f + Opportunity), Rules.RoutineCeiling);
            Score(EMythicDesireType::Rally) = Rules.ScoreRoutineDesire(Rally, Injustice, Rules.RallyScale);
            Score(EMythicDesireType::Report) = Rules.ScoreRoutineDesire(Vent(EMythicVentChannel::Report), Injustice, Rules.ReportScale);
            Score(EMythicDesireType::FollowSchedule) = MythicBrain::ScheduleUtility(Phase, Rules);
            for (float Value : Pressure) {
                TotalPressure += Value;
            }
            if (TotalPressure > DespairThreshold) {
                for (int32 Index = 0; Index < DesireTypeCount; ++Index) {
                    const auto Type = static_cast<EMythicDesireType>(Index);
                    if (Type != EMythicDesireType::Flee && Type != EMythicDesireType::Rest) {
                        Scores[Index] *= Rules.DespairScale;
                    }
                }
            }
        }
    };

    struct FRecipient {
        TWeakObjectPtr<UMythicCognitiveBrainComponent> Brain;
        uint32 Activation;
        int32 ReadIndex;
    };

    struct FCellKey {
        FMythicCellCoord Cell;
        uint64 Epoch;
        uint32 Last;

        bool operator==(const FCellKey &Other) const = default;
        friend uint32 GetTypeHash(const FCellKey &Key) {
            return HashCombineFast(GetTypeHash(Key.Cell), HashCombineFast(GetTypeHash(Key.Epoch), Key.Last));
        }
    };

    TArray<FDecision> Rows;
    TArray<FRecipient> Recipients;
    TMap<FCellKey, int32> CellSlots;
    TArray<FMythicCellRecordRead> Reads;
    int32 Deferred = 0;

    int32 Request(FCellKey Key, int32 Limit) {
        if (const int32 *Index = CellSlots.Find(Key)) {
            return *Index;
        }
        const int32 Slot = CellSlots.Num();
        CellSlots.Add(Key, Slot);
        if (Slot == Reads.Num()) {
            Reads.AddDefaulted_GetRef().Events.Reserve(Limit);
        }
        auto &Read = Reads[Slot];
        Read.Cell = Key.Cell;
        Read.Epoch = Key.Epoch;
        Read.LastEventId = Key.Last;
        return Slot;
    }

    SIZE_T ScratchBytes() const {
        SIZE_T Bytes = Rows.GetAllocatedSize() + Recipients.GetAllocatedSize() + CellSlots.GetAllocatedSize() + Reads.GetAllocatedSize();
        for (const auto &Read : Reads) {
            Bytes += Read.Events.GetAllocatedSize();
        }
        return Bytes;
    }
};

void UMythicCognitiveBrainSubsystem::OnWorldBeginPlay(UWorld &World) {
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_Client) {
        if (auto *Simulation = World.GetSubsystem<UMassSimulationSubsystem>()) {
            Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).AddUObject(this, &ThisClass::RunDue);
        }
    }
}

void UMythicCognitiveBrainSubsystem::OnWorldEndPlay(UWorld &World) {
    if (auto *Simulation = World.GetSubsystem<UMassSimulationSubsystem>()) {
        Simulation->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics).RemoveAll(this);
    }
    Conversations.Reset();
    for (const FSlot &Entry : Slots) {
        if (auto *Brain = Entry.Brain.Get()) {
            Brain->Slot = INDEX_NONE;
        }
    }
    Slots.Reset();
    for (const FIdleControllerSlot &Entry : IdleControllers) {
        if (AMythicAIController *Controller = Entry.Controller.Get()) {
            Controller->IdleDecisionSlot = INDEX_NONE;
        }
    }
    IdleControllers.Reset();
    EarliestIdle = 0.0;
    for (const FScheduledControllerSlot &Entry : ScheduledControllers) {
        if (AMythicAIController *Controller = Entry.Controller.Get()) {
            Controller->BehaviorDecisionSlot = INDEX_NONE;
        }
    }
    ScheduledControllers.Reset();
    EarliestScheduled = 0.0;
    Super::OnWorldEndPlay(World);
}

void UMythicCognitiveBrainSubsystem::CheckPlayerThreats(UWorld& World, TArrayView<FPlayerThreat> Players) {
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDecision_CheckPlayerThreats);
    int32 Remaining = 0;
    for (auto& Player : Players) {
        Player.bKnownToHostiles = false;
        Remaining += Player.Id.IsValid();
    }
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Remaining || !Mass || World.GetNetMode() == NM_Client) return;

    const auto Now = UMythicClockSubsystem::Now(World);
    auto& Manager = Mass->GetMutableEntityManager();
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Query.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadOnly);
    FMassExecutionContext Context(Manager, 0.f, false);
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        if (!Remaining) return;
        for (const auto& Fight : Chunk.GetFragmentView<FMythicNpcFightFragment>()) {
            const bool bRemembered = Now < Fight.RememberUntil;
            if (!Fight.Opponent.IsValid() && !bRemembered) continue;
            for (auto& Player : Players) {
                if (Player.bKnownToHostiles || !Player.Id.IsValid()) continue;
                if (Fight.Opponent != Player.Id && !(bRemembered && Fight.Focus == Player.Id)) continue;
                Player.bKnownToHostiles = true;
                if (!--Remaining) return;
            }
        }
    });
}

void UMythicCognitiveBrainSubsystem::ClosePlayerEngagements(const FMythicEntityId& Player) {
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDecision_ClosePlayerEngagements);
    auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Mass || !Living || !Player.IsValid()) return;

    auto& Manager = Mass->GetMutableEntityManager();
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    // A strike can kill a player inside a Mass update. The outer pass owns deferred commands.
    FMassExecutionContext Context(Manager, 0.f, false);
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
        auto Agents = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        for (int32 Index = 0; Index < Fights.Num(); ++Index) {
            auto& Fight = Fights[Index];
            if (Fight.Focus == Player) {
                Fight.Focus.Reset();
                Fight.RememberUntil = 0.;
                Fight.bOrdered = false;
            }
            if (Fight.Opponent != Player) continue;
            Fight.Opponent.Reset();
            Fight.Reaction = EMythicEncounterMode::Idle;
            auto& Agent = Agents[Index];
            Agent.bEngaged = Agent.bHold = false;
            Agent.bReplan = true;
            ReleaseStrike(Identities[Index].GetEntityId());
            Living->CancelHuskRequest(Chunk.GetEntity(Index));
        }
    });
}

void UMythicCognitiveBrainSubsystem::Register(UMythicCognitiveBrainComponent &Brain) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || World->GetNetMode() == NM_Client || Brain.Slot != INDEX_NONE) {
        return;
    }
    const auto &Cognition = UMythicDecisionSettings::Get().Cognition;
    if (!Batch) {
        Batch = MakePimpl<FMythicBrainBatch>();
        const int32 Capacity = UMythicPopulationSettings::Get().MindsPerPlayer;
        Slots.Reserve(Capacity);
        Batch->Rows.Reserve(Capacity);
        Batch->Recipients.Reserve(Capacity);
        Batch->CellSlots.Reserve(Capacity);
        Batch->Reads.Reserve(Capacity);
    }

    uint32 Seed = HashCombineFast(GetTypeHash(Brain.HomeCell), GetTypeHash(Brain.Faction));
    if (const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>(); Brain.SourceEntity.IsSet() && Mass) {
        const auto &Manager = Mass->GetEntityManager();
        if (Manager.IsEntityValid(Brain.SourceEntity)) {
            if (const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Brain.SourceEntity)) {
                Seed = Identity->GetNameSeed();
            }
        }
    }
    FRandomStream Random(Seed);
    const float Interval = Random.FRandRange(Cognition.CognitiveThinkIntervalMin,
        FMath::Max(Cognition.CognitiveThinkIntervalMin, Cognition.CognitiveThinkIntervalMax));
    const double Next = Clock->GetWorldTime() + Random.GetFraction() * Interval;
    Earliest = Slots.IsEmpty() ? Next : FMath::Min(Earliest, Next);
    Brain.Slot = Slots.Add({&Brain, Next, Interval});
    ++Brain.Activation;
}

void UMythicCognitiveBrainSubsystem::Remove(int32 Index) {
    if (auto *Brain = Slots[Index].Brain.Get()) {
        Brain->Slot = INDEX_NONE;
    }
    Slots.RemoveAtSwap(Index, 1, EAllowShrinking::No);
    if (Slots.IsValidIndex(Index)) {
        if (auto *Moved = Slots[Index].Brain.Get()) {
            Moved->Slot = Index;
        }
    }
}

void UMythicCognitiveBrainSubsystem::RemoveIdleControllerSlot(int32 Index) {
    if (!IdleControllers.IsValidIndex(Index)) {
        return;
    }
    if (AMythicAIController *Controller = IdleControllers[Index].Controller.Get()) {
        Controller->IdleDecisionSlot = INDEX_NONE;
    }
    IdleControllers.RemoveAtSwap(Index, 1, EAllowShrinking::No);
    if (IdleControllers.IsValidIndex(Index)) {
        if (AMythicAIController *Moved = IdleControllers[Index].Controller.Get()) {
            Moved->IdleDecisionSlot = Index;
        }
    }
}

void UMythicCognitiveBrainSubsystem::RemoveScheduledControllerSlot(int32 Index) {
    if (!ScheduledControllers.IsValidIndex(Index)) {
        return;
    }
    if (AMythicAIController *Controller = ScheduledControllers[Index].Controller.Get()) {
        Controller->BehaviorDecisionSlot = INDEX_NONE;
    }
    ScheduledControllers.RemoveAtSwap(Index, 1, EAllowShrinking::No);
    if (ScheduledControllers.IsValidIndex(Index)) {
        if (AMythicAIController *Moved = ScheduledControllers[Index].Controller.Get()) {
            Moved->BehaviorDecisionSlot = Index;
        }
    }
}

void UMythicCognitiveBrainSubsystem::RegisterIdleController(AMythicAIController &Controller, float Interval) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || Interval <= 0.0f) {
        return;
    }
    const double Next = World->GetTimeSeconds() + Interval;
    if (IdleControllers.IsValidIndex(Controller.IdleDecisionSlot) && IdleControllers[Controller.IdleDecisionSlot].Controller.Get() == &Controller) {
        FIdleControllerSlot &Existing = IdleControllers[Controller.IdleDecisionSlot];
        Existing.Interval = Interval;
        Existing.Next = Next;
        EarliestIdle = FMath::Min(EarliestIdle, Next);
        return;
    }
    EarliestIdle = IdleControllers.IsEmpty() ? Next : FMath::Min(EarliestIdle, Next);
    Controller.IdleDecisionSlot = IdleControllers.Add({&Controller, Next, Interval});
}

void UMythicCognitiveBrainSubsystem::UnregisterIdleController(AMythicAIController &Controller) {
    check(IsInGameThread());
    const int32 Index = Controller.IdleDecisionSlot;
    if (IdleControllers.IsValidIndex(Index) && IdleControllers[Index].Controller.Get() == &Controller) {
        RemoveIdleControllerSlot(Index);
        return;
    }
    Controller.IdleDecisionSlot = INDEX_NONE;
}

void UMythicCognitiveBrainSubsystem::ScheduleControllerBehavior(AMythicAIController &Controller, float Delay) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    const double Candidate = World->GetTimeSeconds() + FMath::Max(0.0, static_cast<double>(Delay));
    if (ScheduledControllers.IsValidIndex(Controller.BehaviorDecisionSlot) && ScheduledControllers[Controller.BehaviorDecisionSlot].Controller.Get() == &Controller) {
        FScheduledControllerSlot &Existing = ScheduledControllers[Controller.BehaviorDecisionSlot];
        if (Existing.Next > Candidate) {
            Existing.Next = Candidate;
            EarliestScheduled = FMath::Min(EarliestScheduled, Candidate);
        }
        return;
    }
    EarliestScheduled = ScheduledControllers.IsEmpty() ? Candidate : FMath::Min(EarliestScheduled, Candidate);
    Controller.BehaviorDecisionSlot = ScheduledControllers.Add({&Controller, Candidate});
}

void UMythicCognitiveBrainSubsystem::UnregisterScheduledController(AMythicAIController &Controller) {
    check(IsInGameThread());
    const int32 Index = Controller.BehaviorDecisionSlot;
    if (ScheduledControllers.IsValidIndex(Index) && ScheduledControllers[Index].Controller.Get() == &Controller) {
        RemoveScheduledControllerSlot(Index);
        return;
    }
    Controller.BehaviorDecisionSlot = INDEX_NONE;
}

void UMythicCognitiveBrainSubsystem::RunDueControllers(UWorld &World) {
    if (World.GetNetMode() == NM_Client || World.IsPaused()) {
        return;
    }
    if (IdleControllers.IsEmpty() && ScheduledControllers.IsEmpty()) {
        return;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDecision_Controllers);
    const double Now = World.GetTimeSeconds();

    if (!IdleControllers.IsEmpty() && Now >= EarliestIdle) {
        TArray<TWeakObjectPtr<AMythicAIController>, TInlineAllocator<64>> DueIdle;
        double NextEarliest = MAX_dbl;
        for (int32 i = IdleControllers.Num() - 1; i >= 0; --i) {
            FIdleControllerSlot &Entry = IdleControllers[i];
            AMythicAIController *Controller = Entry.Controller.Get();
            if (!IsValid(Controller) || Entry.Interval <= 0.0f) {
                RemoveIdleControllerSlot(i);
                continue;
            }
            if (Entry.Next <= Now) {
                DueIdle.Add(Controller);
                Entry.Next = Now + Entry.Interval;
            }
            NextEarliest = FMath::Min(NextEarliest, Entry.Next);
        }
        EarliestIdle = IdleControllers.IsEmpty() ? 0.0 : NextEarliest;
        for (const TWeakObjectPtr<AMythicAIController> &WeakController : DueIdle) {
            if (AMythicAIController *Controller = WeakController.Get()) {
                Controller->TickIdleBehavior();
            }
        }
    }

    if (!ScheduledControllers.IsEmpty() && Now >= EarliestScheduled) {
        TArray<TWeakObjectPtr<AMythicAIController>, TInlineAllocator<64>> DueScheduled;
        double NextEarliest = MAX_dbl;
        for (int32 i = ScheduledControllers.Num() - 1; i >= 0; --i) {
            FScheduledControllerSlot &Entry = ScheduledControllers[i];
            AMythicAIController *Controller = Entry.Controller.Get();
            if (!IsValid(Controller)) {
                RemoveScheduledControllerSlot(i);
                continue;
            }
            if (Entry.Next <= Now) {
                DueScheduled.Add(Controller);
                RemoveScheduledControllerSlot(i);
                continue;
            }
            NextEarliest = FMath::Min(NextEarliest, Entry.Next);
        }
        EarliestScheduled = ScheduledControllers.IsEmpty() ? 0.0 : NextEarliest;
        for (const TWeakObjectPtr<AMythicAIController> &WeakController : DueScheduled) {
            if (AMythicAIController *Controller = WeakController.Get()) {
                Controller->RunScheduledBehavior();
            }
        }
    }
}

void UMythicCognitiveBrainSubsystem::RunDue(float DeltaSeconds) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    if (!Conversations.IsEmpty()) UpdateConversations(*World);
    RunDueControllers(*World);
    if (Slots.IsEmpty()) {
        return;
    }
    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || Clock->IsPaused()) {
        return;
    }
    const double Now = Clock->GetWorldTime();
    if (Now < LastTime) {
        // Discard memories formed in the abandoned future, even when a restored record reuses its IDs.
        for (auto &Entry : Slots) {
            Entry.Next = Now;
            if (auto *Brain = Entry.Brain.Get()) {
                Brain->ResetTimeline();
            }
        }
        Earliest = Now;
    }
    LastTime = Now;
    if (Now < Earliest) {
        return;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_Batch);
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    const auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!Mass || !Living || !Living->IsSystemActive()) {
        return;
    }

    auto &Work = *Batch;
    Work.Rows.Reset();
    Work.Recipients.Reset();
    Work.CellSlots.Reset();
    Work.Deferred = 0;
    Earliest = MAX_dbl;
    const auto &Manager = Mass->GetEntityManager();
    const auto &DecisionSettings = UMythicDecisionSettings::Get();
    const auto &BeliefMemory = UMythicKnowledgeSettings::Get().BeliefMemory;
    const int32 Budget = FMythicAdmissionLimits::Resolve(World->GetNetMode(), FMythicMassViewers::Read(*World)).Minds;
    const auto &Rules = DecisionSettings.Utility;
    const int32 Num = Slots.Num();
    int32 Resume = INDEX_NONE;
    bool bExpired = false;
    for (int32 Offset = 0; Offset < Num; ++Offset) {
        const int32 Index = (Cursor + Offset) % Num;
        auto &Entry = Slots[Index];
        if (Entry.Next > Now) {
            Earliest = FMath::Min(Earliest, Entry.Next);
            continue;
        }
        if (Work.Rows.Num() >= Budget) {
            if (Resume == INDEX_NONE) {
                Resume = Index;
            }
            ++Work.Deferred;
            Earliest = Now;
            continue;
        }
        auto *Brain = Entry.Brain.Get();
        if (!Brain) {
            bExpired = true;
            continue;
        }
        Entry.Next = Now + Entry.Interval;
        Earliest = FMath::Min(Earliest, Entry.Next);
        const auto Entity = Brain->SourceEntity;
        float Hunger = 0.f, Thirst = 0.f;
        if (Entity.IsSet()) {
            if (!Manager.IsEntityValid(Entity)) {
                continue;
            }
            const FMassEntityView View(Manager, Entity);
            const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
            if (!Identity || !Living->ReadNpcNeeds(View, Identity->GetEntityId(), Now, Hunger, Thirst)) continue;
            if (const auto *Psyche = View.GetFragmentDataPtr<FMythicPsychodynamicFragment>()) {
                FMemory::Memcpy(Brain->PressureChannels, Psyche->Pressure, sizeof(Brain->PressureChannels));
            } else {
                FMemory::Memzero(Brain->PressureChannels);
            }
            Brain->CacheSchedule(View.GetFragmentDataPtr<FMythicScheduleFragment>());
        }
        const auto Social = Brain->CaptureSocialDecision(Now);
        const int32 ReadIndex = Work.Request({Brain->HomeCell, Brain->RecordEpoch, Brain->LastObservedRecord},
            BeliefMemory.MaxFabricQueriesPerThink);
        Work.Recipients.Add({Brain, Brain->Activation, ReadIndex});
        auto &Row = Work.Rows.Emplace_GetRef(Hunger, Thirst);
        Row.Personality = Brain->Personality;
        FMemory::Memcpy(Row.Pressure, Brain->PressureChannels, sizeof(Row.Pressure));
        Row.Home = Brain->HomeCell;
        Row.Phase = Brain->CachedSchedulePhase;
        Row.Score(EMythicDesireType::JoinPlayer) = Social.Join;
        Row.Score(EMythicDesireType::Flee) = Social.Flee;
    }
    if (bExpired) {
        for (int32 Index = Slots.Num() - 1; Index >= 0; --Index) {
            if (!Slots[Index].Brain.IsValid()) {
                Remove(Index);
            }
        }
    }
    Cursor = Resume == INDEX_NONE ? 0 : Resume;
    if (Work.Rows.IsEmpty()) {
        return;
    }
    const double Start = Now - GetDefault<UMythicClockSettings>()->BeliefWindowSeconds;
    const auto Reads = MakeArrayView(Work.Reads.GetData(), Work.CellSlots.Num());
    Living->GetCausalFabric()->ReadCellsSince(Reads, Start, Now, BeliefMemory.MaxFabricQueriesPerThink);
    for (int32 Index = 0; Index < Work.Rows.Num(); ++Index) {
        const auto &Recipient = Work.Recipients[Index];
        auto &Brain = *Recipient.Brain.Get();
        const auto &Read = Reads[Recipient.ReadIndex];
        Brain.UpdateBeliefs(Now, Read, Work.Rows[Index].Hunger);
        Work.Rows[Index].Beliefs = Brain.Beliefs;
        TRACE_COUNTER_ADD_IF_NOT_ZERO(MythicDecisionExpired, Read.LostToRetention);
    }
    TRACE_COUNTER_ADD(MythicDecisionCells, Work.CellSlots.Num());
    TRACE_COUNTER_ADD(MythicDecisionRows, Work.Rows.Num());
    TRACE_COUNTER_ADD_IF_NOT_ZERO(MythicDecisionDeferred, Work.Deferred);
    TRACE_COUNTER_SET(MythicDecisionScratch, Work.ScratchBytes());

    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_ScoreBatch);
        const FMythicDecisionUtility Weights = Rules;
        const float Despair = DecisionSettings.Behavior.DespairThreshold;
        auto Rows = MakeArrayView(Work.Rows);
        ParallelFor(TEXT("MythicCognition"), Rows.Num(), FMath::Max(1, Weights.MinParallelDecisions),
            [Rows, &Weights, Despair](int32 Index) { Rows[Index].Evaluate(Weights, Despair); });
    }

    // Publish all decisions before any ability callback can send orders or return another body to the pool.
    for (int32 Index = 0; Index < Work.Rows.Num(); ++Index) {
        auto &Brain = *Work.Recipients[Index].Brain.Get();
        const auto &Row = Work.Rows[Index];
        auto &Desires = Brain.LastDesires;
        Desires.SetNum(DesireTypeCount);
        for (int32 Type = 0; Type < DesireTypeCount; ++Type) {
            Desires[Type].Type = static_cast<EMythicDesireType>(Type);
            Desires[Type].Utility = Row.Scores[Type];
        }
        Desires[static_cast<int32>(EMythicDesireType::Defend)].TargetCell = Row.DefenseTarget;
        Desires[static_cast<int32>(EMythicDesireType::Avenge)].TargetCell = Row.GrievanceTarget;
        Desires[static_cast<int32>(EMythicDesireType::Rest)].TargetCell = Row.Home;
        Desires[static_cast<int32>(EMythicDesireType::Patrol)].TargetCell = Row.Home;
        Desires[static_cast<int32>(EMythicDesireType::FollowSchedule)].TargetCell = Brain.CachedWorkCell;
        Brain.ValidateIntention(Now);
        Brain.CommitIntention(Now, Rules);
    }
    for (int32 Index = 0; Index < Work.Rows.Num(); ++Index) {
        const auto &Recipient = Work.Recipients[Index];
        auto *Brain = Recipient.Brain.Get();
        if (Brain && Brain->Slot != INDEX_NONE && Brain->Activation == Recipient.Activation) {
            Brain->ApplyEmotions(Work.Rows[Index].TotalPressure, Rules);
        }
    }
}

UMythicCognitiveBrainComponent::UMythicCognitiveBrainComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    bWantsInitializeComponent = false;
    CachedSchedulePhase = EMythicSchedulePhase::Idle;
}


void UMythicCognitiveBrainComponent::BeginPlay() {
    Super::BeginPlay();

    if (GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    Decisions = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (UMythicLivingWorldSubsystem *LW = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
        FactionDB = LW->GetFactionDatabase();
        SocialGraph = LW->GetSocialGraph();
    }

    if (!Decisions || !FactionDB) {
        UE_LOG(LogMythCognition, Warning,
               TEXT("CognitiveBrain: Could not cache living world references. Brain disabled."));
        return;
    }

    Beliefs.Reserve(UMythicKnowledgeSettings::Get().BeliefMemory.MaxBeliefsPerBrain);
    LastDesires.Reserve(DesireTypeCount);

    StartThinking();
}

void UMythicCognitiveBrainComponent::StartThinking() {
    check(IsInGameThread());
    if (bInitialized && FactionDB && Decisions) {
        Decisions->Register(*this);
    }
}

void UMythicCognitiveBrainComponent::ResetTimeline() {
    Beliefs.Reset();
    LastDesires.Reset();
    LastObservedRecord = 0;
    RecordEpoch = 0;
    CurrentIntention = {};
}

void UMythicCognitiveBrainComponent::ResetForReuse() {
    StopThinking();
    ResetTimeline();
    SourceEntity = {};
    CachedSchedulePhase = EMythicSchedulePhase::Idle;
    CachedWorkCell = {};
    FMemory::Memzero(PressureChannels);
}

void UMythicCognitiveBrainComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopThinking();
    if (SourceEntity.IsSet()) {
        if (auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
            if (Living->FindEmbodiedActor(SourceEntity) == GetOwner()) Living->UnregisterEmbodiedActor(SourceEntity);
        }
    }
    Super::EndPlay(EndPlayReason);
}

void UMythicCognitiveBrainComponent::StopThinking() {
    check(IsInGameThread());
    if (Slot != INDEX_NONE) {
        if (Decisions && Decisions->Slots.IsValidIndex(Slot) && Decisions->Slots[Slot].Brain.Get() == this) {
            Decisions->Remove(Slot);
        }
        Slot = INDEX_NONE;
        ++Activation;
    }
    bInitialized = false;
    SetEmotions(0);
}

void UMythicCognitiveBrainComponent::InitializeBrain(
    FMythicFactionId InFaction,
    FMythicCellCoord InHomeCell,
    const FMythicPersonalityFragment &InPersonality,
    FMassEntityHandle InSourceEntity,
    FMythicFactionId InTrueFaction,
    FGameplayTag InRole) {
    check(IsInGameThread());
    if (GetWorld() && GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    if (SourceEntity != InSourceEntity || HomeCell != InHomeCell) {
        ResetForReuse();
    }
    Faction = InFaction;
    HomeCell = InHomeCell;
    Personality = InPersonality;
    SourceEntity = InSourceEntity;
    TrueFaction = InTrueFaction.IsValid() ? InTrueFaction : InFaction;
    Role = InRole;
    bInitialized = true;
    StartThinking();

    UE_LOG(LogMythCognition, Verbose,
           TEXT("BDI Brain initialized: Faction=%d, Home=%s, Role=%s"),
           Faction.Index, *HomeCell.ToString(), *Role.ToString());
}


FText UMythicCognitiveBrainComponent::GetDisplayName() const {
    if (SourceEntity.IsSet()) {
        if (UMassEntitySubsystem *Ess = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld())) {
            if (Ess->GetEntityManager().IsEntityValid(SourceEntity)) {
                if (const FMythicIdentityFragment *Id = Ess->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(SourceEntity)) {
                    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
                    const UMythicPersistentNPCRegistry *Registry = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
                    return FText::FromString(FMythicNPCGenerator::ResolveName(Registry, Id->GetEntityId(), Id->GetNameSeed(), Faction));
                }
            }
        }
    }
    return FText::GetEmpty();
}

namespace {
FText SelectNpcLine(UMythicLivingWorldSubsystem &Living, FGameplayTag Role, FMythicFactionId Faction,
                    FMythicCellCoord HomeCell, const float *PressureChannels, TConstArrayView<FMythicBelief> Beliefs,
                    FString Name, AActor *InteractingPlayer, bool bCompanionCommentary = false, float PlayerActionMoralScore = 0.f) {
    const auto* FactionDB = Living.GetFactionDatabase();
    FMythicDialogueContext Context;
    Context.RoleTag = Role;

    Context.bIsCompanionCommentary = bCompanionCommentary;
    Context.PlayerActionMoralScore = PlayerActionMoralScore;

    FMythicFactionData FactionData;
    const bool bHasFactionData = (FactionDB && FactionDB->GetFaction(Faction, FactionData));
    if (bHasFactionData) {
        Context.FactionTag = FactionData.FactionTag;
    }

    float MaxPressure = 0.0f;
    for (int32 i = 0; PressureChannels && i < PressureChannelCount; ++i) {
        if (PressureChannels[i] > MaxPressure) {
            MaxPressure = PressureChannels[i];
            Context.DominantPressureChannel = i;
        }
    }
    Context.PressureChannels = PressureChannels;
    Context.PressureChannelCount = PressureChannels ? PressureChannelCount : 0;

    FMythicDialogueResult Result = FMythicDialogueSelector::SelectTemplate(Living.GetRoleCatalog().Dialogue, Context);
    if (!Result.IsValid()) {
        return FText::GetEmpty();
    }

    FMythicDialogueVariables Vars;
    if (bHasFactionData) {
        Vars.FactionName = FactionData.DisplayName.ToString();
    }

    if (Context.DominantPressureChannel >= 0 && Context.DominantPressureChannel < PressureChannelCount) {
        switch (static_cast<EMythicPressureChannel>(Context.DominantPressureChannel)) {
        case EMythicPressureChannel::Threat:
            Vars.SpeakerMood = TEXT("afraid");
            break;
        case EMythicPressureChannel::Injustice:
            Vars.SpeakerMood = TEXT("indignant");
            break;
        case EMythicPressureChannel::Grief:
            Vars.SpeakerMood = TEXT("grieving");
            break;
        case EMythicPressureChannel::Shame:
            Vars.SpeakerMood = TEXT("ashamed");
            break;
        case EMythicPressureChannel::Desire:
            Vars.SpeakerMood = TEXT("yearning");
            break;
        case EMythicPressureChannel::Wrath:
            Vars.SpeakerMood = TEXT("furious");
            break;
        default:
            break;
        }
    }

    if (const APlayerController *PC = Cast<APlayerController>(InteractingPlayer)) {
        if (const AMythicPlayerState *PS = Cast<AMythicPlayerState>(PC->PlayerState)) {
            Vars.TargetName = PS->GetPlayerName();
            if (const UMythicFactionStandingComponent *Standing = PS->GetFactionStanding()) {
                const float Rep = Standing->GetStanding(Faction);
                if (Rep <= Standing->GetHostileThreshold()) {
                    Vars.PlayerReputationDescriptor = TEXT("hostile");
                }
                else if (Rep >= Standing->GetFriendlyThreshold()) {
                    Vars.PlayerReputationDescriptor = TEXT("friendly");
                }
                else {
                    Vars.PlayerReputationDescriptor = TEXT("neutral");
                }
            }
        }
    }

    Vars.NPCName = MoveTemp(Name);

    const FMythicBelief *Recent = nullptr;
    for (const auto &Belief : Beliefs) {
        if (Belief.EventTag.IsValid() && (!Recent || Belief.Confidence > Recent->Confidence)) {
            Recent = &Belief;
        }
    }
    if (Recent) {
        Vars.RecentEvent = UMythicWorldChronicleSubsystem::EventTagToReadable(Recent->EventTag);
    }

    FMythicSettlementData HomeSettlement;
    if (Living.CopySettlementAtCell(HomeCell, HomeSettlement)) {
        Vars.SettlementName = HomeSettlement.DisplayName.ToString();
    }

    return FMythicDialogueSelector::ResolveVariables(Result.Template->DialogueText, Vars);
}

struct FNpcConversation {
    UMythicContextActionDefinition *Action = nullptr;
    const FMythicNpcAssignment *Post = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    FMassEntityView Row;
    FMythicEntityId Id;
    uint32 Revision = 0;

    bool Resolve(UWorld *World, AController *Viewer, FMythicEntityPresentationInstance Subject) {
        if (!World || !IsValid(Viewer) || !Viewer->IsA<AMythicPlayerController>() || Viewer->GetWorld() != World || !Viewer->GetPawn()) return false;
        const auto *Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
        const auto *Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (!Registry || !Views || !Mass || !Living || !Registry->ResolveAuthorityEntity(Subject, Id)) return false;
        Row = FMassEntityView::TryMakeView(Mass->GetEntityManager(), Views->Resolve(Subject));
        if (!Living->CanRespond(Row, Id, UMythicClockSubsystem::Now(*World))) return false;
        const auto *Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
        const auto *Identity = Row.GetFragmentDataPtr<FMythicIdentityFragment>();
        if (!Agent || !Agent->CanPauseForTalk() || !Identity || Identity->GetEntityId() != Id) return false;
        Post = Living->GetRoleCatalog().FindAssignment(Identity->GetAssignment());
        if (Post && Post->bPracticeTarget) {
            if (Post->PracticeInstructions.IsEmpty()) return false;
            Action = Post->ReadAction;
        } else {
            const auto *Kind = Living->FindKind(Identity->GetKindTag());
            if (!Kind || !Identity->GetRoleTag().IsValid()) return false;
            Action = Kind->TalkAction;
        }
        if (!IsValid(Action) || !Action->ActionTag.IsValid()) return false;
        Revision = FMath::Max(1u, HashCombineFast(GetTypeHash(Subject), GetTypeHash(Action->ActionTag)));
        return true;
    }

    bool Validate(UWorld *World, AController *Viewer, FMythicEntityPresentationInstance Subject, FGameplayTag ActionTag,
                  int64 ObservedRevision, FGameplayTag &Failure) {
        if (!Resolve(World, Viewer, Subject) || Action->ActionTag != ActionTag) {
            Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
            return false;
        }
        if (ObservedRevision != Revision) {
            Failure = CONTEXT_ACTION_REASON_STALE;
            return false;
        }
        Failure = {};
        return true;
    }

    bool Speak(AMythicPlayerController &Viewer, FMythicEntityPresentationInstance Subject) const {
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Dialogue;
        if (Post && Post->bPracticeTarget) {
            Notice.Text = Post->PracticeInstructions;
            Viewer.ClientRaiseHudNotice(Notice);
            return true;
        }

        const auto &Identity = Row.GetFragmentData<FMythicIdentityFragment>();
        const auto Faction = Identity.GetFaction();
        const auto Role = Identity.GetRoleTag();
        const auto Named = Post ? Post->QuestNpcTag : FGameplayTag();
        const auto Name = FMythicNPCGenerator::ResolveName(Living->GetPersistentNPCRegistry(), Id, Identity.GetNameSeed(), Faction);
        const FText IntroductionName = FText::FromString(Name);
        const auto *Player = Viewer.GetPlayerState<AMythicPlayerState>();
        auto *Dialogue = Player ? Player->GetDialogueComponent() : nullptr;
        FMythicFactionData Data;
        const auto *Factions = Living->GetFactionDatabase();
        const auto Tag = Factions && Factions->GetFaction(Faction, Data) ? Data.FactionTag : FGameplayTag();
        if (!Dialogue || !Dialogue->TryStartDialogue(Id, Named, Role, Tag, IntroductionName, [&] {
            const auto *Schedule = Row.GetFragmentDataPtr<FMythicScheduleFragment>();
            const auto *Mind = Row.GetFragmentDataPtr<FMythicPsychodynamicFragment>();
            return SelectNpcLine(*Living, Role, Faction, Schedule ? Schedule->HomeCell : Identity.Cell,
                                 Mind ? Mind->Pressure : nullptr, {}, Name, &Viewer);
        })) return false;
        if (auto *Knowledge = Player->GetEntityViewerKnowledgeComponent()) {
            FMythicEntityKnowledgeView Introduction;
            Introduction.bNameKnown = !Name.IsEmpty();
            Introduction.RecognizedName = IntroductionName;
            Knowledge->AuthorityLearnAndGrantRecognition(Subject, Id, Introduction);
        }
        Viewer.RecordConversation(Named, Post ? Post->QuestOffer.Get() : nullptr);
        return true;
    }
};
}

bool UMythicCognitiveBrainSubsystem::CanConverse(const AMythicPlayerState *Player, const FMythicEntityId &Speaker, float *RefreshSeconds) {
    auto *Viewer = Player ? Cast<AMythicPlayerController>(Player->GetPlayerController()) : nullptr;
    if (!Viewer || !Viewer->HasAuthority() || Viewer->PlayerState != Player) return false;
    auto *World = Viewer->GetWorld();
    const auto *Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityPresentationInstance Subject;
    FNpcConversation Talk;
    return Registry && Registry->FindAuthorityInstance(Speaker, Subject)
        && Talk.Resolve(World, Viewer, Subject) && Talk.Id == Speaker && !(Talk.Post && Talk.Post->bPracticeTarget)
        && Viewer->CanContinueContextAction(Subject, *Talk.Action, RefreshSeconds);
}

void UMythicCognitiveBrainSubsystem::UpdateConversations(UWorld &World) {
    const auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return;
    const auto &Manager = Mass->GetEntityManager();
    const double Now = World.GetTimeSeconds();
    for (auto It = Conversations.CreateIterator(); It; ++It) {
        const auto Row = FMassEntityView::TryMakeView(Manager, It.Key());
        auto &Talk = It.Value();
        const auto *Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        auto *Agent = Identity && Identity->GetEntityId() == Talk.Speaker ? Row.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
        const bool bAvailable = Agent && Agent->CanPauseForTalk() && !Row.HasTag<FMythicDeadTag>();
        Talk.Listeners.RemoveAllSwap([&](FListener &Listener) {
            auto *Player = Listener.Player.Get();
            auto *Dialogue = Player ? Player->GetDialogueComponent() : nullptr;
            if (!Dialogue || !Dialogue->IsSpeakingTo(Talk.Speaker)) return true;
            if (bAvailable && Player->GetPawn()) {
                if (Now < Listener.NextCheck) return false;
                float Interval;
                if (CanConverse(Player, Talk.Speaker, &Interval)) {
                    Listener.NextCheck = Now + Interval;
                    return false;
                }
            }
            Dialogue->ServerEndDialogue(Dialogue->GetCurrentNode().Revision);
            return true;
        }, EAllowShrinking::No);
        if (Talk.Listeners.IsEmpty()) {
            if (Agent) Agent->bConversing = false;
            It.RemoveCurrent();
            continue;
        }
        const FVector Direction = (Talk.Listeners[0].Player->GetPawn()->GetActorLocation()
            - Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation()).GetSafeNormal2D();
        if (!Direction.IsNearlyZero()) Row.GetFragmentData<FMassMoveTargetFragment>().Forward = Direction;
    }
}

void UMythicCognitiveBrainSubsystem::ShareReaction(AMythicPlayerController &Viewer, const FMythicPartyMember &Speaker, float Impact) {
    auto &World = *Viewer.GetWorld();
    auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto Row = MythicCurrency::ResolveNpc(World, Speaker.PersistedEntityId);
    if (!Living || !Living->CanRespond(Row, Speaker.PersistedEntityId, UMythicClockSubsystem::Now(World))) return;
    const auto *Mind = Row.GetFragmentDataPtr<FMythicPsychodynamicFragment>();
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Dialogue;
    Notice.Text = SelectNpcLine(*Living, Speaker.PersistedRoleTag, Speaker.OriginalFaction, Speaker.PersistedSpawnCell,
        Mind ? Mind->Pressure : nullptr, Speaker.SharedBeliefs, Speaker.CachedDisplayName.ToString(), &Viewer, true, Impact);
    if (!Notice.Text.IsEmpty()) Viewer.ClientRaiseHudNotice(Notice);
}

void UMythicCognitiveBrainSubsystem::GatherContextActions_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer> &OutOffers) const {
    FNpcConversation Speaker;
    if (!Speaker.Resolve(GetWorld(), Viewer, Subject)) return;
    auto &Offer = OutOffers.AddDefaulted_GetRef();
    Offer.Definition = Speaker.Action;
    Offer.Availability = EMythicContextActionAvailability::Available;
    Offer.SourceRevision = Speaker.Revision;
}

bool UMythicCognitiveBrainSubsystem::CanExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag ActionTag, int64 Revision, FGameplayTag &Failure) const {
    return FNpcConversation().Validate(GetWorld(), Viewer, Subject, ActionTag, Revision, Failure);
}

bool UMythicCognitiveBrainSubsystem::ExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag ActionTag, int64 Revision, FGameplayTag &Failure) {
    FNpcConversation Speaker;
    if (!Speaker.Validate(GetWorld(), Viewer, Subject, ActionTag, Revision, Failure)) return false;
    auto &Controller = *CastChecked<AMythicPlayerController>(Viewer);
    if (!Speaker.Speak(Controller, Subject)) {
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    if (Speaker.Post && Speaker.Post->bPracticeTarget) return true;

    auto &Agent = Speaker.Row.GetFragmentData<FMythicNpcAgentFragment>();
    if (!Agent.bConversing) {
        Agent.bConversing = true;
        Agent.bReplan = true;
    }
    auto &Talk = Conversations.FindOrAdd(Speaker.Row.GetEntity());
    Talk.Speaker = Speaker.Id;
    auto *Player = Controller.GetPlayerState<AMythicPlayerState>();
    if (!Talk.Listeners.ContainsByPredicate([Player](const FListener &Listener) { return Listener.Player == Player; })) {
        Talk.Listeners.Add({Player});
    }
    return true;
}

FText UMythicCognitiveBrainComponent::SelectDialogue(AActor *InteractingPlayer, bool bCompanionCommentary, float PlayerActionMoralScore) const {
    auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    if (!bInitialized || !Living) return FText::GetEmpty();

    return SelectNpcLine(*Living, Role, Faction, HomeCell, PressureChannels, GetBeliefs(), GetDisplayName().ToString(),
        InteractingPlayer, bCompanionCommentary, PlayerActionMoralScore);
}

void UMythicCognitiveBrainComponent::InjectBelief(const FMythicBelief &Belief) {
    check(IsInGameThread());
    if (Slot == INDEX_NONE) {
        return;
    }
    UMythicCognitiveBrainSubsystem::Remember(Beliefs, Belief);
}

void UMythicCognitiveBrainSubsystem::Remember(TArray<FMythicBelief> &Beliefs, const FMythicBelief &Belief) {
    for (auto &Existing : Beliefs) {
        if (Existing.SourceEventId != Belief.SourceEventId) continue;
        if (Belief.SourceEventId || (Existing.EventTag == Belief.EventTag && Existing.Cell == Belief.Cell
            && Existing.InvolvedFaction == Belief.InvolvedFaction)) {
            if (Belief.FormationTime > Existing.FormationTime ||
                (Belief.FormationTime == Existing.FormationTime && Belief.Confidence > Existing.Confidence)) Existing = Belief;
            return;
        }
    }
    Beliefs.Add(Belief);
}

void UMythicCognitiveBrainComponent::OnSignificantEvent(const FGameplayTag &EventTag, FMythicCellCoord EventCell) {
    check(IsInGameThread());
    if (Slot != INDEX_NONE) {
        Decisions->Slots[Slot].Next = 0.;
        Decisions->Earliest = 0.;
    }
}

void UMythicCognitiveBrainComponent::ApplyEmotions(float TotalPressure, const FMythicDecisionUtility &Rules) {
    uint8 Desired = 0;
    if (TotalPressure >= UMythicDecisionSettings::Get().Behavior.DespairThreshold) {
        Desired |= MythicBrain::Despair;
    }
    if (PressureChannels[static_cast<int32>(EMythicPressureChannel::Threat)] > Rules.FearThreshold) {
        Desired |= MythicBrain::Fear;
    }
    if (PressureChannels[static_cast<int32>(EMythicPressureChannel::Grief)] > Rules.GriefThreshold) {
        Desired |= MythicBrain::Grief;
    }
    if (TotalPressure < Rules.JoyThreshold && CurrentIntention.bValid
        && (CurrentIntention.Desire.Type == EMythicDesireType::Socialize || CurrentIntention.Desire.Type == EMythicDesireType::Rest)) {
        Desired |= MythicBrain::Joy;
    }
    SetEmotions(Desired);
}

void UMythicCognitiveBrainComponent::SetEmotions(uint8 Desired) {
    const uint8 Changed = Desired ^ ActiveEmotions;
    if (!Changed) {
        return;
    }
    auto *Owner = Cast<IAbilitySystemInterface>(GetOwner());
    auto *ASC = Owner ? Owner->GetAbilitySystemComponent() : nullptr;
    if (!ASC) {
        return;
    }
    // A tag change can synchronously return a body to the pool. Only retract this brain's contribution.
    const auto Apply = [this, ASC, Desired, Changed, Expected = Activation](uint8 Bit, FGameplayTag Tag) {
        if (!(Changed & Bit) || Activation != Expected) {
            return;
        }
        ActiveEmotions ^= Bit;
        if (Desired & Bit) {
            ASC->AddLooseGameplayTag(Tag, 1, EGameplayTagReplicationState::TagOnly);
        } else if (ASC->HasMatchingGameplayTag(Tag)) {
            ASC->RemoveLooseGameplayTag(Tag, 1, EGameplayTagReplicationState::TagOnly);
        }
    };
    Apply(MythicBrain::Despair, TAG_LIVINGWORLD_EMOTION_DESPAIR);
    Apply(MythicBrain::Fear, TAG_LIVINGWORLD_EMOTION_FEAR);
    Apply(MythicBrain::Grief, TAG_LIVINGWORLD_EMOTION_GRIEF);
    Apply(MythicBrain::Joy, TAG_LIVINGWORLD_EMOTION_JOY);
}

void UMythicCognitiveBrainComponent::UpdateBeliefs(double WorldTime, const FMythicCellRecordRead &Read, float Hunger) {
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognitiveBrain_UpdateBeliefs);

    if (Slot == INDEX_NONE) {
        return;
    }
    if (RecordEpoch && RecordEpoch != Read.Epoch) {
        ResetTimeline();
    }
    RecordEpoch = Read.Epoch;
    LastObservedRecord = Read.LastEventId;
    if (!Read.Events.IsEmpty()) {
        const auto &Rules = GetDefault<UMythicDecisionSettings>()->Utility;
        const auto Vent = [&](EMythicVentChannel Channel) { return Personality.VentWeights[static_cast<int32>(Channel)]; };
        for (const auto &Event : Read.Events) {
            float Relevance = Rules.BaseRelevance;
            if (Event.CategoryFlags & EMythicEventCategory::Combat) {
                Relevance += Vent(EMythicVentChannel::Fight) * Rules.FightRelevance;
            }
            if (Event.CategoryFlags & EMythicEventCategory::Crime) {
                Relevance += Vent(EMythicVentChannel::Enforce) * Rules.EnforceRelevance;
                Relevance += Vent(EMythicVentChannel::Report) * Rules.ReportRelevance;
            }
            if (Event.CategoryFlags & EMythicEventCategory::Social) {
                Relevance += Vent(EMythicVentChannel::Rally) * Rules.RallyRelevance;
                Relevance += Vent(EMythicVentChannel::Tend) * Rules.TendRelevance;
            }
            if (Event.EventTag == TAG_LIVINGWORLD_EVENT_FACTION_FAMINE) {
                Relevance = FMath::Max(Relevance, Hunger);
            }
            if (Relevance < Rules.MinRelevance) {
                continue;
            }
            FMythicBelief Belief;
            Belief.EventTag = Event.EventTag;
            Belief.Cell = Event.Cell;
            Belief.InvolvedFaction = IsSpyBrain() ? TrueFaction : Event.PrimaryFaction;
            Belief.Confidence = FMath::Clamp(Event.Significance * Relevance, Rules.MinConfidence, 1.f);
            Belief.FormationTime = WorldTime;
            Belief.LastDecayTime = WorldTime;
            Belief.SourceEventId = Event.EventId;
            InjectBelief(Belief);
        }
    }

    // Most memories were last visited together. A retelling can have its own decay time.
    const auto &BeliefMemory = UMythicKnowledgeSettings::Get().BeliefMemory;
    double Previous = WorldTime;
    float Scale = 1.f;
    for (int32 Index = Beliefs.Num() - 1; Index >= 0; --Index) {
        auto &Belief = Beliefs[Index];
        const double Last = FMath::Max(Belief.LastDecayTime, Belief.FormationTime);
        if (Last != Previous) {
            Scale = DecayBeliefConfidence(1.f, BeliefMemory.BeliefConfidenceDecayRate, WorldTime - Last);
            Previous = Last;
        }
        Belief.Confidence *= Scale;
        Belief.LastDecayTime = WorldTime;
        if (Belief.Confidence < BeliefMemory.BeliefPruneThreshold) {
            Beliefs.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        }
    }
}

float UMythicCognitiveBrainComponent::DecayBeliefConfidence(float Confidence, float DecayRate, double DeltaSeconds) {
    const double Delta = FMath::Max(0.0, DeltaSeconds);
    return Confidence * FMath::Exp(-DecayRate * static_cast<float>(Delta));
}

void UMythicCognitiveBrainComponent::ValidateIntention(double WorldTime) {
    if (!CurrentIntention.bValid) {
        return;
    }

    const double Elapsed = WorldTime - CurrentIntention.CommitTime;
    if (Elapsed > static_cast<double>(CurrentIntention.TimeoutSeconds)) {
        UE_LOG(LogMythCognition, Verbose, TEXT("Intention timed out: %d"), static_cast<int32>(CurrentIntention.Desire.Type));
        CurrentIntention.Reset();
    }
}

bool UMythicCognitiveBrainComponent::ShouldOverrideIntention(float BestUtility, float CurrentUtility, float Hysteresis) {
    return BestUtility >= CurrentUtility + Hysteresis;
}

void UMythicCognitiveBrainComponent::CommitIntention(double WorldTime, const FMythicDecisionUtility &Rules) {
    int32 BestIndex = -1;
    float BestUtility = -1.0f;

    for (int32 i = 0; i < LastDesires.Num(); ++i) {
        if (LastDesires[i].Utility > BestUtility) {
            BestUtility = LastDesires[i].Utility;
            BestIndex = i;
        }
    }

    if (BestIndex < 0 || BestUtility <= 0.0f) {
        return;
    }

    const float Hysteresis = UMythicDecisionSettings::Get().Cognition.DesireHysteresis;

    if (CurrentIntention.bValid) {
        const int32 CurrentDesireIndex = static_cast<int32>(CurrentIntention.Desire.Type);
        if (CurrentDesireIndex < LastDesires.Num()) {
            const float CurrentUtility = LastDesires[CurrentDesireIndex].Utility;
            if (!ShouldOverrideIntention(BestUtility, CurrentUtility, Hysteresis)) {
                return;
            }
        }
    }

    CommitDesire(LastDesires[BestIndex], WorldTime, Rules);
}

void UMythicCognitiveBrainComponent::CommitDesire(const FMythicDesire &Desire, double WorldTime,
                                                  const FMythicDecisionUtility &Rules) {
    CurrentIntention.Desire = Desire;
    CurrentIntention.CommitTime = WorldTime;
    CurrentIntention.TimeoutSeconds = Rules.IntentionSeconds;
    CurrentIntention.bStarted = false;
    CurrentIntention.bValid = true;

    UE_LOG(LogMythCognition, Verbose,
           TEXT("New intention: Type=%d, Utility=%.2f"),
           static_cast<int32>(CurrentIntention.Desire.Type),
           CurrentIntention.Desire.Utility);
}

void UMythicCognitiveBrainComponent::CacheSchedule(const FMythicScheduleFragment *Schedule) {
    CachedSchedulePhase = Schedule ? Schedule->Phase : EMythicSchedulePhase::Idle;
    CachedWorkCell = Schedule ? Schedule->WorkCell : FMythicCellCoord();
}

void UMythicCognitiveBrainComponent::ResumeSchedule() {
    if (!bInitialized) {
        return;
    }
    const auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    const auto *Schedule = Mass && SourceEntity.IsSet() && Mass->GetEntityManager().IsEntityValid(SourceEntity)
        ? Mass->GetEntityManager().GetFragmentDataPtr<FMythicScheduleFragment>(SourceEntity) : nullptr;
    CacheSchedule(Schedule);

    // End the pursuit without erasing the beliefs, social ties or pressure that informed it.
    const auto &Rules = GetDefault<UMythicDecisionSettings>()->Utility;
    FMythicDesire Routine;
    Routine.Type = EMythicDesireType::FollowSchedule;
    Routine.Utility = MythicBrain::ScheduleUtility(CachedSchedulePhase, Rules);
    Routine.TargetCell = Schedule ? Schedule->HomeCell : HomeCell;
    if (CachedSchedulePhase == EMythicSchedulePhase::Work) {
        Routine.TargetCell = CachedWorkCell;
    } else if (CachedSchedulePhase == EMythicSchedulePhase::Travel && Schedule) {
        Routine.TargetCell = Schedule->TravelDestination;
    } else if (CachedSchedulePhase == EMythicSchedulePhase::Rest) {
        Routine.Type = EMythicDesireType::Rest;
        Routine.Utility = Rules.RestScheduled;
    }
    CommitDesire(Routine, UMythicClockSubsystem::Now(*GetWorld()), Rules);
}

UMythicCognitiveBrainComponent::FSocialDecision UMythicCognitiveBrainComponent::CaptureSocialDecision(double WorldTime) const {
    const auto &Rules = *GetDefault<UMythicDecisionSettings>();
    const float Threat = PressureChannels[static_cast<int32>(EMythicPressureChannel::Threat)];
    const float Flee = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Flee)];
    const float Fight = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)];
    FSocialDecision Scores;
    Scores.Flee = Threat * Flee * (1.f - Fight * Rules.FightSuppression) * Rules.ThreatFlightScale;
    if (!SocialGraph || !SourceEntity.IsSet()) {
        return Scores;
    }

    const auto Bonds = SocialGraph->CaptureStrengths(SourceEntity, WorldTime);
    const float Friend = Bonds.Get(EMythicSocialRelation::Friend);
    const float Debt = Bonds.Get(EMythicSocialRelation::Debt);
    const float Closest = FMath::Max3(Friend, Debt, Bonds.Get(EMythicSocialRelation::Family));
    if (Closest > GetDefault<UMythicKnowledgeSettings>()->SacrificeThreshold) {
        Scores.Flee *= Rules.ProtectFlightScale;
    }

    const float Strength = Friend > Rules.JoinFriendshipThreshold ? FMath::Max(Friend, Debt) : Debt;
    if (Strength <= 0 || Strength < Rules.JoinMinimumStrength) {
        return Scores;
    }
    float Utility = Bonds.Has(EMythicSocialRelation::Debt) ? Rules.DebtUtility : Strength * Rules.FriendUtility;
    if (const auto Population = FactionDB->GetFactionPopulation(Faction)) {
        if (Population->ControlledCellCount <= Rules.FewCells) {
            Utility += Rules.DisplacedUtility;
        } else if (Population->Population < Rules.FewMembers) {
            Utility += Rules.SmallFactionUtility;
        }
    }
    const float Grief = PressureChannels[static_cast<int32>(EMythicPressureChannel::Grief)];
    Utility += FMath::Min((Threat + Grief) * Rules.PressureUtility, Rules.PressureLimit);
    const float Tend = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Tend)];
    const float Rally = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Rally)];
    Scores.Join = FMath::Max(0.f, Utility * (Rules.BaseAffinity + Tend * Rules.TendAffinity + Rally * Rules.RallyAffinity));
    return Scores;
}
