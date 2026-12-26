
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicErrands.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Settings/MythicPopulationSettings.h"
#include "AI/Party/PartySubsystem.h"
#include "Mass/Processors/BeliefPropagationProcessor.h"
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
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Mass/MythicNpcAgent.h"
#include "Player/MythicPlayerController.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Dialogue/DialogueSelector.h"
#include "World/LivingWorld/Dialogue/MythicDialogueTypes.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "Async/ParallelFor.h"
#include "MassSimulationSubsystem.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CountersTrace.h"

DEFINE_LOG_CATEGORY(LogMythCognition);


TRACE_DECLARE_INT_COUNTER(MythicDecisionRows, TEXT("Mythic/Decision/Scored"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionCells, TEXT("Mythic/Decision/CellsRead"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionExpired, TEXT("Mythic/Decision/RecordsOutsideRetention"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionDeferred, TEXT("Mythic/Decision/Deferred"));
TRACE_DECLARE_INT_COUNTER(MythicDecisionScratch, TEXT("Mythic/Decision/ScratchBytes"));

namespace MythicBrain {
    void VisitEmotions(uint8 Mask, TFunctionRef<void(uint8, FGameplayTag)> Visit) {
        if (Mask & Despair) Visit(Despair, TAG_LIVINGWORLD_EMOTION_DESPAIR);
        if (Mask & Fear) Visit(Fear, TAG_LIVINGWORLD_EMOTION_FEAR);
        if (Mask & Grief) Visit(Grief, TAG_LIVINGWORLD_EMOTION_GRIEF);
        if (Mask & Joy) Visit(Joy, TAG_LIVINGWORLD_EMOTION_JOY);
    }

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
        FMythicFactionId Secret;
        FMythicCellCoord Routine;
        FMythicIntention Intention;
        uint8 Emotions = 0;
        float Scores[DesireTypeCount] = {};
        FMythicCellCoord DefenseTarget;
        FMythicCellCoord GrievanceTarget;
        float Hunger;
        float Thirst;
        float TotalPressure = 0.f;

        FDecision(float HungerAtRead, float ThirstAtRead) : Hunger(HungerAtRead), Thirst(ThirstAtRead) {}

        float &Score(EMythicDesireType Type) { return Scores[static_cast<int32>(Type)]; }

        void ReadBonds(UMythicSocialGraph *SocialGraph, const UMythicFactionDatabase *FactionDB,
                       FMassEntityHandle SourceEntity, FMythicFactionId Faction, double WorldTime,
                       const UMythicDecisionSettings &Rules, float SacrificeThreshold) {
            const float Threat = Pressure[static_cast<int32>(EMythicPressureChannel::Threat)];
            const float Flee = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Flee)];
            const float Fight = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)];
            Score(EMythicDesireType::Flee) = Threat * Flee * (1.f - Fight * Rules.FightSuppression) * Rules.ThreatFlightScale;
            if (!SocialGraph || !FactionDB) {
                return;
            }

            const auto Bonds = SocialGraph->CaptureStrengths(SourceEntity, WorldTime);
            const float Friend = Bonds.Get(EMythicSocialRelation::Friend);
            const float Debt = Bonds.Get(EMythicSocialRelation::Debt);
            const float Closest = FMath::Max3(Friend, Debt, Bonds.Get(EMythicSocialRelation::Family));
            if (Closest > SacrificeThreshold) {
                Score(EMythicDesireType::Flee) *= Rules.ProtectFlightScale;
            }

            const float Strength = Friend > Rules.JoinFriendshipThreshold ? FMath::Max(Friend, Debt) : Debt;
            if (Strength <= 0 || Strength < Rules.JoinMinimumStrength) {
                return;
            }
            float Utility = Bonds.Has(EMythicSocialRelation::Debt) ? Rules.DebtUtility : Strength * Rules.FriendUtility;
            if (const auto Population = FactionDB->GetFactionPopulation(Faction)) {
                if (Population->ControlledCellCount <= Rules.FewCells) {
                    Utility += Rules.DisplacedUtility;
                } else if (Population->Population < Rules.FewMembers) {
                    Utility += Rules.SmallFactionUtility;
                }
            }
            const float Grief = Pressure[static_cast<int32>(EMythicPressureChannel::Grief)];
            Utility += FMath::Min((Threat + Grief) * Rules.PressureUtility, Rules.PressureLimit);
            const float Tend = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Tend)];
            const float Rally = Personality.VentWeights[static_cast<int32>(EMythicVentChannel::Rally)];
            Score(EMythicDesireType::JoinPlayer) = FMath::Max(0.f, Utility * (Rules.BaseAffinity + Tend * Rules.TendAffinity + Rally * Rules.RallyAffinity));
        }

        void UpdateBeliefs(double WorldTime, const FMythicCellRecordRead &Read, FMythicNpcMemory &Memory,
                           const FMythicDecisionUtility &Rules, const FMythicBeliefMemoryConfig &BeliefMemory) {
            if (Memory.RecordEpoch && Memory.RecordEpoch != Read.Epoch) {
                Memory.Beliefs.Reset();
                Intention = {};
            }
            Memory.RecordEpoch = Read.Epoch;
            Memory.LastObservedRecord = Read.LastEventId;
            auto &Memories = Memory.Beliefs;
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
                Belief.InvolvedFaction = Secret.IsValid() ? Secret : Event.PrimaryFaction;
                Belief.Confidence = FMath::Clamp(Event.Significance * Relevance, Rules.MinConfidence, 1.f);
                Belief.FormationTime = WorldTime;
                Belief.LastDecayTime = WorldTime;
                Belief.SourceEventId = Event.EventId;
                UMythicCognitiveBrainSubsystem::Remember(Memories, Belief);
            }

            // Shared observations decay together. A retold belief may have a different timestamp.
            double Previous = WorldTime;
            float Scale = 1.f;
            for (int32 Index = Memories.Num() - 1; Index >= 0; --Index) {
                auto &Belief = Memories[Index];
                const double Last = FMath::Max(Belief.LastDecayTime, Belief.FormationTime);
                if (Last != Previous) {
                    Scale = UMythicCognitiveBrainSubsystem::DecayBeliefConfidence(1.f, BeliefMemory.BeliefConfidenceDecayRate, WorldTime - Last);
                    Previous = Last;
                }
                Belief.Confidence *= Scale;
                Belief.LastDecayTime = WorldTime;
                if (Belief.Confidence < BeliefMemory.BeliefPruneThreshold) {
                    Memories.RemoveAtSwap(Index, 1, EAllowShrinking::No);
                }
            }
            Beliefs = Memories;
        }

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

        void Choose(double Now, float Hysteresis, const FMythicDecisionUtility &Rules, float DespairThreshold) {
            Evaluate(Rules, DespairThreshold);
            int32 Best = 0;
            for (int32 Index = 1; Index < DesireTypeCount; ++Index) {
                if (Scores[Index] > Scores[Best]) Best = Index;
            }
            if (!Intention.IsActive(Now)) Intention = {};
            if (Scores[Best] > 0.f && (!Intention.IsActive(Now)
                || UMythicCognitiveBrainSubsystem::ShouldOverrideIntention(Scores[Best], Score(Intention.Type), Hysteresis))) {
                Intention.Type = static_cast<EMythicDesireType>(Best);
                Intention.Expires = Now + Rules.IntentionSeconds;
                switch (Intention.Type) {
                    case EMythicDesireType::Defend: Intention.TargetCell = DefenseTarget; break;
                    case EMythicDesireType::Avenge: Intention.TargetCell = GrievanceTarget; break;
                    case EMythicDesireType::FollowSchedule: Intention.TargetCell = Routine; break;
                    default: Intention.TargetCell = Home; break;
                }
            }
            if (Intention.IsActive(Now)) Intention.Utility = Score(Intention.Type);
            uint8 Desired = 0;
            if (TotalPressure >= DespairThreshold) {
                Desired |= MythicBrain::Despair;
            }
            if (Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] > Rules.FearThreshold) {
                Desired |= MythicBrain::Fear;
            }
            if (Pressure[static_cast<int32>(EMythicPressureChannel::Grief)] > Rules.GriefThreshold) {
                Desired |= MythicBrain::Grief;
            }
            if (TotalPressure < Rules.JoyThreshold && Intention.IsActive(Now)
                && (Intention.Type == EMythicDesireType::Socialize || Intention.Type == EMythicDesireType::Rest)) {
                Desired |= MythicBrain::Joy;
            }
            Emotions = Desired;
        }
    };

    struct FRecipient {
        FMassEntityHandle Entity;
        FMythicEntityId Id;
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

    explicit FMythicBrainBatch(FMassEntityManager &Manager) : Query(Manager.AsShared()) {
        Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
        Query.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
        Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Query.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly);
        Query.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadOnly);
        Query.AddRequirement<FMythicPersonalityFragment>(EMassFragmentAccess::ReadOnly);
        Query.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly);
        Query.AddRequirement<FMythicSocialFragment>(EMassFragmentAccess::ReadWrite);
    }

    FMassEntityQuery Query;
    TArray<FDecision> Rows;
    TArray<FRecipient> Recipients;
    TMap<FCellKey, int32> CellSlots;
    TArray<FMythicCellRecordRead> Reads;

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
    Errands.Reset();
    DoorsMet.Reset();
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
            Living->CancelNpcAttack(Chunk.GetEntity(Index));
        }
    });
}

namespace {
FMythicNpcMemory *FindMemory(UMythicPersistentNPCRegistry &People, UMythicPartySubsystem *Party, const FMythicEntityId &Id) {
    if (Party) {
        if (auto *Member = Party->FindMemory(Id)) return Member;
    }
    return People.FindMemory(Id);
}
}

TConstArrayView<FMythicWant> UMythicCognitiveBrainSubsystem::FindWants(const FMythicEntityId &Id) const {
    return Errands ? Errands->FindWants(Id) : TConstArrayView<FMythicWant>();
}

FString UMythicCognitiveBrainSubsystem::DescribeErrand(const FMythicEntityId &Id) const {
    return Errands ? Errands->Describe(Id) : FString();
}

TArray<FString> UMythicCognitiveBrainSubsystem::ExplainErrands(const FMythicEntityId &Id) const {
    const auto *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Errands || !Mass) return {};
    return Errands->Explain(Mass->GetEntityManager(), MythicCurrency::ResolveNpc(*GetWorld(), Id).GetEntity(), Id, UMythicClockSubsystem::Now(*GetWorld()));
}

void UMythicCognitiveBrainSubsystem::RunDue(float DeltaSeconds) {
    check(IsInGameThread());
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    if (!Conversations.IsEmpty()) UpdateConversations(*World);
    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || Clock->IsPaused()) {
        return;
    }
    const double Now = Clock->GetWorldTime();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Mass || !Living || !Living->IsSystemActive()) return;
    auto *People = Living->GetPersistentNPCRegistry();
    auto *Fabric = Living->GetCausalFabric();
    if (!People || !Fabric) return;

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_Batch);
    const bool bRewind = Now < LastTime;
    LastTime = Now;
    if (bRewind) {
        People->ResetMemories();
        Cursor = 0;
    }

    auto &Manager = Mass->GetMutableEntityManager();
    if (!Errands) Errands = MakePimpl<FMythicErrands>(*Living);
    if (bRewind) Errands->Reset(Manager);
    for (const auto &[Id, Door] : DoorsMet) Errands->TryDoor(Manager, Id, Door, Now);
    DoorsMet.Reset();
    Errands->Advance(Manager, Now);
    // Fights and searches cost the most, so searches get the time that the fights of this update leave.
    const bool bNextDue = UMythicClockSubsystem::IsCadenceDue(*World, GetDefault<UMythicClockSettings>()->NpcCombatCadenceId, Fights.DecidedAt);
    const double FightSeconds = Fights.Seconds + (bNextDue ? Fights.NextSeconds : 0.);
    ON_SCOPE_EXIT { Errands->LookAround(Manager, Now, FightSeconds); };
    if (!Batch) Batch = MakePimpl<FMythicBrainBatch>(Manager);
    auto &Work = *Batch;
    Work.Rows.Reset();
    Work.Recipients.Reset();
    Work.CellSlots.Reset();
    const auto &DecisionSettings = UMythicDecisionSettings::Get();
    const auto &Knowledge = UMythicKnowledgeSettings::Get();
    const auto &BeliefMemory = Knowledge.BeliefMemory;
    const int32 Budget = FMythicAdmissionLimits::Resolve(World->GetNetMode(), FMythicMassViewers::Read(*World)).Minds;
    const auto &Rules = DecisionSettings.Utility;
    auto *Party = World->GetSubsystem<UMythicPartySubsystem>();
    auto *Social = Living->GetSocialGraph();
    const auto *Factions = Living->GetFactionDatabase();
    const auto &Cadence = DecisionSettings.Cognition;
    FMythicBeliefSourcePass Pass(Cursor, Budget);
    FMassExecutionContext Context(Manager, DeltaSeconds, false);
    Work.Query.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_FindDue);
        const int32 Num = Chunk.GetNumEntities();
        const int32 Start = Pass.BeginChunk(Num);
        if (Start == Num || (!bRewind && Pass.Remaining <= 0)) return;
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Schedules = Chunk.GetFragmentView<FMythicScheduleFragment>();
        const auto Traits = Chunk.GetFragmentView<FMythicPersonalityFragment>();
        const auto Pressure = Chunk.GetFragmentView<FMythicPsychodynamicFragment>();
        const auto Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
        auto Minds = Chunk.GetMutableFragmentView<FMythicSocialFragment>();
        for (int32 i = Start; i < Num; ++i) {
            auto &Mind = Minds[i];
            const auto &Id = Identities[i];
            if (bRewind) {
                Mind.NextDecision = Now;
                Mind.NextSearch = 0.;
                Mind.Intention = {};
            }
            if (Mind.NextDecision > Now || !Conditions[i].Values.Life.IsAlive()) continue;
            if (Mind.ThinkInterval <= 0.f) {
                FRandomStream Random(Id.GetNameSeed());
                Mind.ThinkInterval = Random.FRandRange(Cadence.CognitiveThinkIntervalMin,
                    FMath::Max(Cadence.CognitiveThinkIntervalMin, Cadence.CognitiveThinkIntervalMax));
                if (Mind.NextDecision < 0.) {
                    Mind.NextDecision = Now + Random.GetFraction() * Mind.ThinkInterval;
                    continue;
                }
            }
            if (Pass.Remaining <= 0) {
                if (bRewind) continue;
                break;
            }
            const auto Entity = Chunk.GetEntity(i);
            Mind.NextDecision = Now + Mind.ThinkInterval;
            float Hunger = 0.f, Thirst = 0.f;
            if (!Living->ReadNpcNeeds(FMassEntityView(Manager, Entity), Id.GetEntityId(), Now, Hunger, Thirst)) continue;
            const auto &Schedule = Schedules[i];
            const auto *Memory = FindMemory(*People, Party, Id.GetEntityId());
            const int32 ReadIndex = Work.Request({Schedule.HomeCell, Memory ? Memory->RecordEpoch : 0,
                Memory ? Memory->LastObservedRecord : 0}, BeliefMemory.MaxFabricQueriesPerThink);
            Work.Recipients.Add({Entity, Id.GetEntityId(), ReadIndex});
            auto &Row = Work.Rows.Emplace_GetRef(Hunger, Thirst);
            Row.Intention = Mind.Intention;
            Row.Personality = Traits[i];
            FMemory::Memcpy(Row.Pressure, Pressure[i].Pressure, sizeof(Row.Pressure));
            if (Id.IsSpy()) Row.Secret = Id.GetTrueFaction();
            Row.Home = Schedule.HomeCell;
            Row.Phase = Schedule.Phase;
            Row.Routine = Schedule.Phase == EMythicSchedulePhase::Work ? Schedule.WorkCell
                : Schedule.Phase == EMythicSchedulePhase::Travel ? Schedule.TravelDestination : Schedule.HomeCell;
            Row.ReadBonds(Social, Factions, Entity, Id.GetFaction(), Now, DecisionSettings, Knowledge.SacrificeThreshold);
            Pass.Consume(i);
        }
    });
    Pass.Finish();
    if (Work.Rows.IsEmpty()) return;

    const double Start = Now - GetDefault<UMythicClockSettings>()->BeliefWindowSeconds;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_Beliefs);
        const auto Reads = MakeArrayView(Work.Reads.GetData(), Work.CellSlots.Num());
        Fabric->ReadCellsSince(Reads, Start, Now, BeliefMemory.MaxFabricQueriesPerThink);
        for (int32 Index = 0; Index < Work.Rows.Num(); ++Index) {
            const auto &Recipient = Work.Recipients[Index];
            const auto &Read = Reads[Recipient.ReadIndex];
            auto *Memory = FindMemory(*People, Party, Recipient.Id);
            if (!Memory && !Read.LastEventId && Read.Events.IsEmpty()) continue;
            if (!Memory) Memory = &People->EditMemory(Recipient.Id);
            Work.Rows[Index].UpdateBeliefs(Now, Read, *Memory, Rules, BeliefMemory);
            TRACE_COUNTER_ADD_IF_NOT_ZERO(MythicDecisionExpired, Read.LostToRetention);
        }
    }
    TRACE_COUNTER_ADD(MythicDecisionCells, Work.CellSlots.Num());
    TRACE_COUNTER_ADD(MythicDecisionRows, Work.Rows.Num());
    TRACE_COUNTER_ADD_IF_NOT_ZERO(MythicDecisionDeferred, Cursor != 0);
    TRACE_COUNTER_SET(MythicDecisionScratch, Work.ScratchBytes());

    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCognition_ScoreBatch);
        const float Despair = DecisionSettings.Behavior.DespairThreshold;
        auto Rows = MakeArrayView(Work.Rows);
        const float Hysteresis = Cadence.DesireHysteresis;
        ParallelFor(TEXT("MythicCognition"), Rows.Num(), FMath::Max(1, Rules.MinParallelDecisions),
            [Rows, &Rules, Now, Hysteresis, Despair](int32 Index) { Rows[Index].Choose(Now, Hysteresis, Rules, Despair); });
    }

    for (int32 Index = 0; Index < Work.Rows.Num(); ++Index) {
        auto &Mind = Manager.GetFragmentDataChecked<FMythicSocialFragment>(Work.Recipients[Index].Entity);
        auto &Row = Work.Rows[Index];
        Mind.Intention = Row.Intention;
        Mind.Emotions = Row.Emotions;
        Row.Beliefs = {};
    }
    // Using something can move Mass rows, so every intention is written first.
    for (const auto &Recipient : Work.Recipients) Errands->Consider(Manager, Recipient.Entity, Recipient.Id, Now);
}

#if WITH_DEV_AUTOMATION_TESTS
float UMythicCognitiveBrainSubsystem::LastScore(FMassEntityHandle Entity, EMythicDesireType Type) const {
    if (Batch && Type != EMythicDesireType::COUNT) {
        const int32 Index = Batch->Recipients.IndexOfByPredicate([Entity](const auto &Item) { return Item.Entity == Entity; });
        if (Index != INDEX_NONE) return Batch->Rows[Index].Score(Type);
    }
    return 0.f;
}
#endif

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

    bool Resolve(UWorld &World, const FMythicEntityId &Speaker) {
        Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        Row = MythicCurrency::ResolveNpc(World, Speaker);
        Id = Speaker;
        if (!Living || !Living->CanRespond(Row, Id, UMythicClockSubsystem::Now(World))) return false;
        const auto *Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
        const auto *Identity = Row.GetFragmentDataPtr<FMythicIdentityFragment>();
        if (!Agent || !Agent->CanPauseForTalk() || !Identity || Identity->GetEntityId() != Id) return false;
        Post = Living->GetRoleCatalog().FindAssignment(Identity->GetAssignment());
        if (IsPracticeTarget()) {
            if (Post->PracticeInstructions.IsEmpty()) return false;
            Action = Post->ReadAction;
        } else {
            const auto *Kind = Living->FindKind(Identity->GetKindTag());
            if (!Kind || !Identity->GetRoleTag().IsValid()) return false;
            Action = Kind->TalkAction;
        }
        if (!IsValid(Action) || !Action->ActionTag.IsValid()) return false;
        Revision = FMath::Max(1u, HashCombineFast(GetTypeHash(Id), GetTypeHash(Action->ActionTag)));
        return true;
    }

    bool IsPracticeTarget() const { return Post && Post->bPracticeTarget; }

    bool Speak(AMythicPlayerController &Viewer) const {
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
            const auto *Memory = FindMemory(*Living->GetPersistentNPCRegistry(), Viewer.GetWorld()->GetSubsystem<UMythicPartySubsystem>(), Id);
            return SelectNpcLine(*Living, Role, Faction, Schedule ? Schedule->HomeCell : Identity.Cell,
                Mind ? Mind->Pressure : nullptr, Memory ? TConstArrayView<FMythicBelief>(Memory->Beliefs) : TConstArrayView<FMythicBelief>(),
                Name, &Viewer);
        })) return false;
        const auto *Registry = Viewer.GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
        FMythicEntityPresentationInstance Subject;
        auto *Knowledge = Player->GetEntityViewerKnowledgeComponent();
        if (Knowledge && Registry && Registry->FindAuthorityInstance(Id, Subject)) {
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
        && Talk.Resolve(*World, Speaker) && !Talk.IsPracticeTarget()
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
        Mind ? Mind->Pressure : nullptr, Speaker.Memory.Beliefs, Speaker.CachedDisplayName.ToString(), &Viewer, true, Impact);
    if (!Notice.Text.IsEmpty()) Viewer.ClientRaiseHudNotice(Notice);
}

void UMythicCognitiveBrainSubsystem::GatherActions(const FMythicParticipant &User, const FMythicEntityId &Subject,
    TArray<FMythicWorldActionOffer> &Offers) const {
    FNpcConversation Speaker;
    if (!Speaker.Resolve(*GetWorld(), Subject)) return;
    const auto Effect = Speaker.IsPracticeTarget() ? FMythicActionEffect::ChangesNothing() : FMythicActionEffect::TellsNews();
    Offers.Emplace(*Speaker.Action, Effect, Speaker.Revision);
}

bool UMythicCognitiveBrainSubsystem::Perform(FMythicParticipant &User, const FMythicEntityId &Subject,
    const FMythicWorldActionOffer &Offer, FGameplayTag &Failure) {
    FNpcConversation Speaker;
    if (Speaker.Resolve(*GetWorld(), Subject)) {
        if (Speaker.IsPracticeTarget()) {
            User.Tell(Speaker.Post->PracticeInstructions, EMythicNews::Reading);
            return true;
        }
        if (User.TalkTo(Subject)) return true;
    }
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicCognitiveBrainSubsystem::ShareNews(const FMythicEntityId &First, const FMythicEntityId &Second) {
    auto &World = *GetWorld();
    auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    if (!People || First == Second) return false;
    auto *Party = World.GetSubsystem<UMythicPartySubsystem>();
    const auto &Knowledge = UMythicKnowledgeSettings::Get();
    const auto Collect = [&](const FMythicEntityId &Speaker) {
        TArray<FMythicBelief> News;
        if (const auto *Memory = FindMemory(*People, Party, Speaker)) {
            for (const auto &Belief : Memory->Beliefs) {
                if (!UMythicPartySubsystem::ShouldShareBelief(Belief, Knowledge.MaxBeliefPropagationHops)) continue;
                auto &Told = News.Add_GetRef(Belief);
                Told.Confidence *= 1.f - Knowledge.BeliefPropagationDecay;
                ++Told.PropagationHops;
            }
        }
        return News;
    };
    const auto Hear = [&](const FMythicEntityId &Listener, TConstArrayView<FMythicBelief> News) {
        if (News.IsEmpty()) return;
        auto *Memory = FindMemory(*People, Party, Listener);
        if (!Memory) Memory = &People->EditMemory(Listener);
        for (const auto &Belief : News) Remember(Memory->Beliefs, Belief);
    };
    // Both sides are read first, so nobody is told their own news back.
    const auto FromFirst = Collect(First);
    const auto FromSecond = Collect(Second);
    Hear(Second, FromFirst);
    Hear(First, FromSecond);
    return true;
}

bool UMythicCognitiveBrainSubsystem::TalkToPlayer(AMythicPlayerController &Viewer, const FMythicEntityId &Subject) {
    FNpcConversation Speaker;
    if (!Speaker.Resolve(*GetWorld(), Subject) || Speaker.IsPracticeTarget() || !Speaker.Speak(Viewer)) return false;
    auto &Agent = Speaker.Row.GetFragmentData<FMythicNpcAgentFragment>();
    if (!Agent.bConversing) {
        Agent.bConversing = true;
        Agent.bReplan = true;
    }
    auto &Talk = Conversations.FindOrAdd(Speaker.Row.GetEntity());
    Talk.Speaker = Speaker.Id;
    auto *Player = Viewer.GetPlayerState<AMythicPlayerState>();
    if (!Talk.Listeners.ContainsByPredicate([Player](const FListener &Listener) { return Listener.Player == Player; })) {
        Talk.Listeners.Add({Player});
    }
    return true;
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

float UMythicCognitiveBrainSubsystem::DecayBeliefConfidence(float Confidence, float DecayRate, double DeltaSeconds) {
    const double Delta = FMath::Max(0.0, DeltaSeconds);
    return Confidence * FMath::Exp(-DecayRate * static_cast<float>(Delta));
}

bool UMythicCognitiveBrainSubsystem::ShouldOverrideIntention(float BestUtility, float CurrentUtility, float Hysteresis) {
    return BestUtility >= CurrentUtility + Hysteresis;
}
