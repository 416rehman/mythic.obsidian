#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureAIController.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Pawn.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassNavigationFragments.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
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
    if (Views) Views->Update(Manager, *Living);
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
    Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Kinds = Chunk.GetFragmentView<FMythicCreatureFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
        auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
        auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        auto Targets = Chunk.GetMutableFragmentView<FMassMoveTargetFragment>();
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
            const bool bInReach = DistanceSquared <= FMath::Square(Fight.Reach);
            if (!bStriking && (!bInReach || Fight.Opponent != Target.Id)) Brain->ReleaseStrike(Attacker);
            Fight.Opponent = Target.Id;
            const FVector Outward = Offset.GetSafeNormal2D();
            if (Views && (!Kinds.IsEmpty() || Body)) Views->Publish(Manager, *Living, Entity);
            const bool bFacing = FVector::DotProduct(Frame.GetRotation().GetForwardVector(), -Outward) > Facing;
            if (!bStriking && bInReach && bFacing) {
                Contenders.Add({Entity, DistanceSquared, Fight.LastStrike, Selected});
            } else {
                const float Stop = Kinds.IsEmpty() ? UMythicDecisionSettings::Get().PursueAcceptanceRadius
                    : Fight.Reach * Rules.StrikeApproachFraction;
                Agent.Pursue(Target.Position + Outward * FMath::Max(0.f, Stop - Shape.Radius), Shape.Radius, bInReach || bStriking);
                if (Agent.bHold) Targets[i].Forward = -Outward;
                Living->RequestHusk(Entity, Attacker, bStriking ? EMythicHuskDemand::Strike : EMythicHuskDemand::Effect,
                    Target.Viewer, DistanceSquared, Until);
            }
        }
    });

    // A fixed chunk order lets the same attackers reacquire every free slot.
    Contenders.Sort([](const FContender& A, const FContender& B) {
        if (A.LastStrike != B.LastStrike) return A.LastStrike < B.LastStrike;
        if (A.DistanceSquared != B.DistanceSquared) return A.DistanceSquared < B.DistanceSquared;
        return A.Entity.AsNumber() < B.Entity.AsNumber();
    });
    int32 Reserved = 0;
    for (const auto Candidate : Contenders) {
        const auto Entity = Candidate.Entity;
        const auto& Target = Players[Candidate.Player];
        const auto& Attacker = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        const auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity);
        const auto Offset = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation() - Target.Position;
        const auto Role = FMythicEngagementSlots::RoleFor(Fight.bRanged, Offset, Target.Forward);
        const auto Action = Brain->RequestStrike(Attacker, Target.Id, Role, Target.Definition);
        const bool bStrike = Action == EMythicEngagementAction::Strike;
        // A Stand request here would cancel a circling path every time.
        auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
        const float Radius = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity).Radius;
        const FVector Outward = Offset.GetSafeNormal2D();
        if (Action == EMythicEngagementAction::Circle) {
            const auto Tangent = FVector::CrossProduct(Outward, FVector::UpVector);
            Agent.Pursue(Target.Position + Tangent * Fight.Reach, Radius, false);
        } else {
            Agent.Pursue(Target.Position, Radius, true);
            Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity).Forward = -Outward;
        }
        const bool bAdmitted = Living->RequestHusk(Entity, Attacker, bStrike ? EMythicHuskDemand::Strike : EMythicHuskDemand::Effect,
            Target.Viewer, Candidate.DistanceSquared, Until);
        if (bStrike) {
            if (bAdmitted) Contenders[Reserved++] = Candidate;
            else Brain->ReleaseStrike(Attacker);
        }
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
