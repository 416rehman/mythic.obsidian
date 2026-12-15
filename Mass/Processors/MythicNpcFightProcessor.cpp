#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureAIController.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Pawn.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassNavigationFragments.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
struct FOpponent {
    FMythicEntityId Id;
    FMythicEntityInstanceHandle Handle;
    FPrimaryAssetId Definition;
    FMythicKindId Kind;
    FVector Position;
    FVector Forward;
    FVector Velocity;
    float Strength;
    FMassViewerHandle Viewer;
    double SupportArea = 0.;
};

using FPlayers = TArray<FOpponent, TInlineAllocator<4>>;

void GatherPlayers(UWorld& World, const UMythicLivingWorldSubsystem& Living, FPlayers& Out) {
    const auto& Tuning = MythicEncounter::GetTuning();
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        auto* Pawn = Viewer.Pawn.Get();
        if (!Viewer.bTracksBody || Viewer.bLoading || !Pawn || !Pawn->GetActorEnableCollision()) continue;
        auto* Presentation = Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
        if (!Presentation || !Presentation->GetAuthorityEntityId().IsValid()) continue;
        const FMythicEntityInstanceHandle Target(Viewer.Instance, Presentation);
        if (!Target.IsValid()) continue;
        const auto Condition = MythicEncounter::ReadCondition(*Pawn, &Living, Tuning.Utility.CapabilityExponent, Tuning);
        if (Condition.Readiness <= 0.f) continue;
        Out.Add({Presentation->GetAuthorityEntityId(), Target, Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId,
            Living.GetKindRelations().Find(Presentation->GetAuthorityKind()), Pawn->GetActorLocation(),
            Pawn->GetActorForwardVector(), Pawn->GetVelocity(), Condition.Strength, Viewer.Handle});
    }
}

void Support(FMythicNpcAgentFragment& Agent, FMassMoveTargetFragment& Move, FOpponent& Player,
             EMythicEngagementAction Action, const FVector& Offset, float Reach, float Radius, float Gap) {
    // Allocate area by body width so a mixed group can leave a clear path to the target.
    const double Width = Radius * 2. + Gap;
    const double Distance = FMath::Sqrt(FMath::Square(Reach + Width) + Player.SupportArea / UE_DOUBLE_PI);
    Player.SupportArea += Width * Width;
    const FVector Outward = Offset.GetSafeNormal2D();
    const double Range = Offset.Size2D();
    const bool bCircle = Action == EMythicEngagementAction::Circle;
    const bool bHold = !bCircle && Range >= Distance - Radius
        && (Action == EMythicEngagementAction::Wait || Range <= Distance + Radius);
    FVector Direction = Outward.IsNearlyZero() ? Player.Forward : Outward;
    if (bCircle && Range >= Distance - Radius) {
        Direction = (Outward * Distance + FVector::CrossProduct(Outward, FVector::UpVector) * Width).GetSafeNormal2D();
    }
    Agent.Pursue(Player.Position + Direction * Distance, Radius, bHold);
    if (bHold) Move.Forward = -Outward;
}

bool WantsFight(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const FMythicCreatureFragment& Kind, const FMythicNpcFightFragment& Fight, const FOpponent& Player,
    const FVector& Offset, double DistanceSquared, bool bStruck) {
    const auto& Relations = Living.GetKindRelations();
    const auto Stance = Relations.Get(Relations.FromSource(Kind.SpeciesId), Player.Kind);
    if (!bStruck && Stance.Predation <= 0.f && Stance.Competition <= 0.f) return false;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    FMythicEncounterUtilityInput Input;
    Input.bSeen = true;
    Input.bCanEngage = true;
    Input.bHitUs = bStruck;
    Input.Predation = Stance.Predation;
    Input.Competition = Stance.Competition;
    Input.Threat = bStruck ? FMath::Max(Stance.Threat, Rules.StruckThreat) : Stance.Threat;
    Input.Aggression = FMath::Clamp(Kind.CurrentAggression, 0.f, 1.f);
    Input.Temperament = Fight.Temperament;
    Input.Proximity = 1.f - FMath::Clamp(static_cast<float>(FMath::Sqrt(DistanceSquared)) / Fight.Pursuit, 0.f, 1.f);
    Input.Approach = FMath::Clamp(static_cast<float>(FVector::DotProduct(Player.Velocity, Offset.GetSafeNormal2D()))
        / Rules.FullApproachSpeed, 0.f, 1.f);
    float Thirst = 0.f;
    Living.ReadNpcNeeds(Entity, Identity.GetEntityId(), Input.Hunger, Thirst);
    if (const auto* Body = Living.FindHusk(Entity)) {
        const auto Self = MythicEncounter::ReadCondition(*Body, &Living, Rules.CapabilityExponent, Tuning);
        const auto Assessment = MythicEncounter::Assess(Input.Threat, Kind.EcologicalPressure, Self.Strength, Player.Strength, Tuning);
        Input.Readiness = Self.Readiness;
        Input.Advantage = Assessment.Advantage;
        Input.Risk = Assessment.Risk;
    }
    const auto Choice = ChooseMythicEncounterUtility(Input, Tuning);
    return Choice.Mode == EMythicEncounterMode::Hunt || Choice.Mode == EMythicEncounterMode::Defend
        || Choice.Mode == EMythicEncounterMode::Contest;
}

int32 SelectOpponent(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const FMythicCreatureFragment* Kind, const FMythicNpcFightFragment& Fight, const FVector& Center, const FVector& Anchor,
    const FPlayers& Players, double Now) {
    if (Fight.Reach <= 0.f || Players.IsEmpty()) return INDEX_NONE;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const bool bRecall = Now < Fight.RememberUntil;
    const bool bLeashed = FVector::DistSquaredXY(Anchor, Center) > FMath::Square(Rules.PursuitLeash);
    int32 Current = INDEX_NONE;
    int32 Best = INDEX_NONE;
    double Nearest = TNumericLimits<double>::Max();
    for (int32 i = 0; i < Players.Num(); ++i) {
        const auto& Player = Players[i];
        const bool bKnown = Fight.Opponent == Player.Id;
        const bool bFocus = bRecall && Fight.Focus == Player.Id;
        if (!bFocus && (bLeashed || (bRecall && Fight.bOrdered) || (!Kind && !Fight.bHostile))) continue;
        const FVector Offset = Center - Player.Position;
        const double Dist = Offset.SizeSquared();
        const float Range = bFocus && Fight.bOrdered ? Fight.Pursuit * Rules.OrderedAwarenessScale
            : (bFocus || bKnown) ? Fight.Pursuit : Fight.Awareness;
        if (Dist > FMath::Square(Range) || (!bFocus && !bKnown && Dist >= Nearest)) continue;
        if (Kind && !(bFocus && Fight.bOrdered) && !WantsFight(Living, Entity, Identity, *Kind, Fight, Player, Offset, Dist, bFocus)) continue;
        if (!bKnown && !FMythicCombatQueryResolver::HasLineOfSight(*Living.GetWorld(), Center, Player.Position, nullptr,
            Player.Handle.Component->GetOwner())) continue;
        if (bFocus) return i;
        if (bKnown) {
            if (!bRecall || Fight.Focus == Fight.Opponent) return i;
            Current = i;
            continue;
        }
        Best = i;
        Nearest = Dist;
    }
    return Current != INDEX_NONE ? Current : Best;
}
}

UMythicNpcFightProcessor::UMythicNpcFightProcessor() : Agents(*this) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UMythicNpcPathProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteBefore.Add(UMythicActorSpawnProcessor::StaticClass()->GetFName());
}

void UMythicNpcFightProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcFightProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcFights);
    UWorld& World = *Manager.GetWorld();
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Living || !Brain || !Living->IsSystemActive()) return;
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    // Publish this decision before the bubble samples the rank, including newly engaged agents.
    ON_SCOPE_EXIT { if (Views) Views->Update(Manager, *Living); };
    const double Now = UMythicClockSubsystem::Now(World);
    if (!UMythicClockSubsystem::TryStepCadence(&World, GetDefault<UMythicClockSettings>()->HuskCadenceId, LastDecision)) {
        Living->ServiceHusks(Manager, Now);
        return;
    }

    const auto* Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Cadence) return;
    const double Until = Now + Cadence->IntervalSeconds;
    FPlayers Players;
    GatherPlayers(World, *Living, Players);
    Contenders.Reset();
    const float Facing = GetDefault<UMythicCombatSettings>()->CreatureStrikeMinFacingDot;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const auto& Decisions = UMythicDecisionSettings::Get();
    const auto& Navigation = UMythicPopulationSettings::Get().Agents;
    TArray<int32, TInlineAllocator<4>> Demand;
    Demand.SetNumZeroed(Players.Num());
    Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Kinds = Chunk.GetFragmentView<FMythicCreatureFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
        auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Fight = Fights[i];
            auto& Agent = Routes[i];
            if (Fight.Reach <= 0.f && !Agent.bEngaged) continue;
            Fight.bAssessed = true;
            const auto Entity = Chunk.GetEntity(i);
            const auto& Identity = Identities[i];
            const auto& Attacker = Identity.GetEntityId();
            const auto& Frame = Transforms[i].GetTransform();
            const auto& Shape = Shapes[i];
            const FVector Center = Frame.GetLocation() + FVector::UpVector * Shape.CenterHeightOffset;
            const int32 Selected = SelectOpponent(*Living, Entity, Identity, Kinds.IsEmpty() ? nullptr : &Kinds[i],
                Fight, Center, Agent.Anchor, Players, Now);
            if (Selected == INDEX_NONE) {
                if (Agent.bEngaged) {
                    Fight.Opponent.Reset();
                    Agent.bEngaged = Agent.bHold = false;
                    Agent.bReplan = true;
                    Brain->ReleaseStrike(Attacker);
                    Living->CancelHuskRequest(Entity);
                }
                continue;
            }

            const auto& Target = Players[Selected];
            const FVector Offset = Center - Target.Position;
            const double DistanceSquared = Offset.SizeSquared();
            const auto* Body = Living->FindHusk(Entity);
            const bool bStriking = Body && Body->HasStrikeSlot(Target.Handle.Component->GetOwner());
            bool bReserved = bStriking || Brain->GetEngagements().Holds(Attacker);
            if (bReserved && !bStriking && (Fight.Opponent != Target.Id || Now >= Fight.ApproachUntil)) {
                Brain->ReleaseStrike(Attacker);
                Fight.LastStrike = Now;
                bReserved = false;
            }
            Fight.Opponent = Target.Id;
            if (Views && !Kinds.IsEmpty() && !Agent.bEngaged) Views->Publish(Manager, *Living, Entity);
            ++Demand[Selected];
            const bool bRecent = Fight.LastStrike > 0. && Now - Fight.LastStrike < Decisions.StrikeRotationSeconds;
            const auto Role = FMythicEngagementSlots::RoleFor(Fight.bRanged, Offset, Target.Forward);
            Contenders.Add({Entity, DistanceSquared, Selected, bStriking, bReserved, !bReserved && bRecent, Role});
        }
    });

    FMythicPopulationAdmission::ShareHusks(World.GetNetMode(), Demand);
    Contenders.Sort([](const FContender& A, const FContender& B) {
        if (A.bStriking != B.bStriking) return A.bStriking;
        if (A.DistanceSquared != B.DistanceSquared) return A.DistanceSquared < B.DistanceSquared;
        return A.Entity.AsNumber() < B.Entity.AsNumber();
    });
    // Reserve every role, including distant flanks, before giving the closest supporters any spare places.
    for (const bool bRecent : {false, true}) {
        for (auto& Candidate : Contenders) {
            if (Candidate.bRecent != bRecent) continue;
            const auto& Target = Players[Candidate.Player];
            const auto& Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Candidate.Entity).GetEntityId();
            int32& Remaining = Demand[Candidate.Player];
            Candidate.Action = Candidate.bStriking ? EMythicEngagementAction::Strike
                : Brain->RequestStrike(Id, Target.Id, Candidate.Role, Target.Definition, Remaining > 0);
            if (Candidate.Action == EMythicEngagementAction::Strike) --Remaining;
        }
    }
    int32 Reserved = 0;
    for (const auto Candidate : Contenders) {
        const auto Entity = Candidate.Entity;
        auto& Target = Players[Candidate.Player];
        const FMassEntityView Row(Manager, Entity);
        const auto& Attacker = Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId();
        const auto& Frame = Row.GetFragmentData<FTransformFragment>().GetTransform();
        const auto& Shape = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
        auto& Fight = Row.GetFragmentData<FMythicNpcFightFragment>();
        auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        auto& Move = Row.GetFragmentData<FMassMoveTargetFragment>();
        const FVector Offset = Frame.GetLocation() - Target.Position;
        const bool bStrike = Candidate.Action == EMythicEngagementAction::Strike;
        const bool bInReach = Candidate.DistanceSquared <= FMath::Square(Fight.Reach);
        bool bStartStrike = false;
        if (bStrike) {
            const FVector Outward = Offset.GetSafeNormal2D();
            if (!Candidate.bReserved) {
                const float Speed = FMath::Max(Agent.RunSpeed, Agent.Speed);
                Fight.ApproachUntil = Now + Navigation.RetrySeconds + (Speed > 0.f ? Offset.Size2D() / Speed : 0.);
            }
            const float Stop = Row.GetFragmentDataPtr<FMythicCreatureFragment>()
                ? Fight.Reach * Rules.StrikeApproachFraction : Decisions.PursueAcceptanceRadius;
            Agent.Pursue(Target.Position + Outward * FMath::Max(0.f, Stop - Shape.Radius), Shape.Radius, bInReach || Candidate.bStriking);
            if (Agent.bHold) Move.Forward = -Outward;
            bStartStrike = bInReach && !Candidate.bStriking && FVector::DotProduct(Frame.GetRotation().GetForwardVector(), -Outward) > Facing;
        } else {
            Support(Agent, Move, Target, Candidate.Action, Offset, Fight.Reach, Shape.Radius, Decisions.SupportSpacing);
        }

        int32& Remaining = Demand[Candidate.Player];
        if (!bStrike && Remaining <= 0) {
            Living->CancelHuskRequest(Entity);
            continue;
        }
        if (!Living->RequestHusk(Entity, Attacker, bStrike ? EMythicHuskDemand::Strike : EMythicHuskDemand::Effect,
                                Target.Viewer, Candidate.DistanceSquared, Until)) {
            if (bStrike) Brain->ReleaseStrike(Attacker);
            continue;
        }
        if (!bStrike) --Remaining;
        if (bStartStrike) Contenders[Reserved++] = Candidate;
    }
    Living->ServiceHusks(Manager, Now);
    for (int32 i = 0; i < Reserved; ++i) {
        const auto& Candidate = Contenders[i];
        auto* Body = Living->FindHusk(Candidate.Entity);
        if (Body && Body->TryStrike(Players[Candidate.Player].Handle)) {
            Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Candidate.Entity).LastStrike = Now;
        } else if (Body || !Living->HasHuskDemand(Candidate.Entity)) {
            Brain->ReleaseStrike(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Candidate.Entity).GetEntityId());
        }
    }
}
