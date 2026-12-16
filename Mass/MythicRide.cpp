#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "Components/CapsuleComponent.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassNavigationFragments.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"

namespace {
FMassArchetypeCompositionDescriptor Ridden() {
    FMassArchetypeCompositionDescriptor Tags;
    Tags.Add<FMythicRiddenTag>();
    Tags.Add<FMassCustomMovementTag>();
    return Tags;
}

void Resume(FMassEntityManager& Manager, FMassEntityHandle Entity) {
    if (Manager.IsEntityActive(Entity)) Manager.RemoveCompositionFromEntity(Entity, Ridden());
}
}

FMythicEntityId UMythicDomesticPopulation::KeeperOf(const FMythicEntityId& Id) const {
    const auto Entity = Find(Id);
    if (!Entity.IsSet()) return {};
    const auto& Manager = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    return Manager.IsEntityActive(Entity) ? Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity).Owner : FMythicEntityId{};
}

const UMythicNpcKindDefinition* UMythicDomesticPopulation::AvailableMount(FMassEntityHandle Entity,
    const FMythicEntityId& Keeper, const FVector& At, bool bCalling, FText* Failure) const {
    if (!Keeper.IsValid() || !Entity.IsSet() || bTending || GetWorld()->IsNetMode(NM_Client)) return nullptr;
    const auto& Manager = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    if (!Manager.IsEntityActive(Entity) || !Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity)
        || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity) || Manager.DoesEntityHaveElement<FMythicRiddenTag>(Entity)) return nullptr;
    const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
    const auto Owner = Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity).Owner;
    if (Owner.IsValid() ? Owner != Keeper : bCalling || Mounts.Contains(Keeper)) return nullptr;
    if (!Agent || Agent->GaitSpeed() <= 0.f) return nullptr;
    if (Agent->TopSpeed() <= 0.f) {
        const auto& Life = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values.Life;
        if (!bCalling || !Life.IsAlive()) return nullptr;
    }
    if (Agent->bEngaged) {
        if (Failure) *Failure = NSLOCTEXT("Mount", "AnimalFighting", "Your mount is fighting. Try again when it's safe.");
        return nullptr;
    }
    const auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto* Kind = WorldOwner->FindKind(Record.GetKindTag());
    if (!Kind || !Kind->Riding.IsRideable()) return nullptr;
    const auto Feet = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
    const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    const float Range = bCalling ? Kind->Riding.CallDistance : Kind->Riding.Action->MaximumRangeCentimeters;
    if (FVector::DistSquared(At, Shape.CenterAt(Feet)) <= FMath::Square(Range)) return Kind;
    if (Failure) *Failure = NSLOCTEXT("Mount", "BeyondCall", "Your mount is too far away. Move closer to call it.");
    return nullptr;
}

bool UMythicDomesticPopulation::Ride(AMythicPlayerController& Controller, FMassEntityHandle Entity, const UMythicNpcKindDefinition& Kind) {
    auto* Rider = Controller.GetPawn<AMythicCharacter_Player>();
    const auto* Player = Controller.GetPlayerState<AMythicPlayerState>();
    auto* World = GetWorld();
    auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* View = Views ? Views->Find(Entity) : nullptr;
    if (!View || !Player || !Rider || Manager.RequiresDeferredCommands()) return false;
    const auto Keeper = Player->GetPersistentEntityId();
    const auto Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
    const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    const FVector Center = Pose.GetLocation() + FVector::UpVector * (Shape.HalfHeight + UMythicIdentitySettings::Get().GroundClearance);
    FMythicOccupiedSeat Occupied;
    Occupied.Rider = Rider;
    Occupied.Kind = &Kind;
    Occupied.Instance = View->Frame.Instance;
    Occupied.Speed = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).TopSpeed();

    TGuardValue<bool> Guard(bTending, true);
    const FTransform Start(FRotator(0., Pose.Rotator().Yaw, 0.), Center);
    auto* Seat = World->SpawnActorDeferred<AMythicRiddenPawn>(AMythicRiddenPawn::StaticClass(), Start,
        &Controller, Rider, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Seat) return false;
    Seat->GetCapsuleComponent()->SetCapsuleSize(Shape.Radius, Shape.HalfHeight);
    Seat->FinishSpawning(Start);
    if (!Seat->Enter(Entity, Occupied)) {
        Seat->Destroy();
        return false;
    }

    auto Tags = Ridden();
    Manager.AddCompositionToEntity_GetDelta(Entity, Tags);
    auto& Saddle = Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Entity);
    Saddle.Seat = Seat;
    ++Saddle.Revision;
    auto& Home = Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity);
    const bool bClaimed = !Home.Owner.IsValid();
    if (bClaimed) {
        Home.Owner = Keeper;
        Mounts.Add(Keeper, Id);
    }
    SelectMount(Keeper, Id);

    // A late route reply or floor probe from before possession must not move the seat.
    auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
    Agent.bEscaping = Agent.bTravel = Agent.bQueued = Agent.bRefresh = Agent.bRunning = Agent.bReplan = false;
    Agent.Request = 0;
    Agent.Floor = {};
    Manager.GetFragmentDataChecked<FMassNavMeshCachedPathFragment>(Entity) = {};
    Manager.GetFragmentDataChecked<FMassNavMeshShortPathFragment>(Entity).Reset();
    auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
    Target.CreateNewAction(EMassMovementAction::Stand, *World);
    Target.Center = Pose.GetLocation();
    Target.DistanceToGoal = 0.f;
    if (auto* Ledger = Player->GetStatLedgerComponent(); bClaimed && Ledger) Ledger->RecordStat(TAG_Stat_Mount_Claimed);
    return true;
}

void UMythicDomesticPopulation::EndRide(FMassEntityHandle Animal, const AMythicRiddenPawn& Seat) {
    auto& Manager = Seat.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (!Manager.IsEntityActive(Animal)) return;
    auto* Saddle = Manager.GetFragmentDataPtr<FMythicSaddleFragment>(Animal);
    if (!Saddle || Saddle->Seat.Get() != &Seat) return;
    Saddle->Seat.Reset();
    ++Saddle->Revision;
    if (auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Animal)) {
        const auto Pose = Seat.GroundPose();
        Agent->Anchor = Pose.GetLocation();
        Agent->Floor.Reset(Agent->Anchor);
        Agent->bReplan = true;
        Manager.GetFragmentDataChecked<FTransformFragment>(Animal).GetMutableTransform() = Pose;
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Animal).Value = FVector::ZeroVector;
        Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Animal).Center = Agent->Anchor;
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Animal).SpawnOverridePos = Agent->Anchor;
        Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Animal).Facing = Pose.Rotator().Yaw;
    }
    if (Manager.RequiresDeferredCommands()) {
        Manager.Defer().PushCommand<FMassDeferredChangeCompositionCommand>([Entity = Animal](FMassEntityManager& Flushing) {
            Resume(Flushing, Entity);
        });
    } else {
        Resume(Manager, Animal);
    }
}

bool UMythicDomesticPopulation::CallMount(const FMythicEntityId& Keeper, const AMythicCharacter_Player& Rider, FText& Failure) {
    Failure = FText::GetEmpty();
    if (!AMythicRiddenPawn::CanRide(Rider, &Failure)) return false;
    const auto Selected = SelectedMount(Keeper);
    if (!Selected.IsValid()) {
        Failure = NSLOCTEXT("Mount", "Unclaimed", "Mount a trained animal at the stable first.");
        return false;
    }
    const auto Entity = Find(Selected);
    const auto At = Rider.GetActorLocation();
    if (!AvailableMount(Entity, Keeper, At, true, &Failure)) {
        if (Failure.IsEmpty()) Failure = NSLOCTEXT("Mount", "Unavailable", "Your mount cannot travel right now.");
        return false;
    }
    auto& Manager = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
    const auto Feet = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation();
    const auto* Capsule = Rider.GetCapsuleComponent();
    const float Radius = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity).Radius;
    const FVector Goal = At - FVector::UpVector * Capsule->GetScaledCapsuleHalfHeight()
        + (Feet - At).GetSafeNormal2D() * (Radius + Capsule->GetScaledCapsuleRadius());
    if (FVector::DistSquaredXY(Feet, Goal) <= FMath::Square(Radius)) {
        Failure = NSLOCTEXT("Mount", "BesideYou", "Your mount is already beside you.");
        return false;
    }
    if (Agent.bTravel && FVector::DistSquaredXY(Agent.Destination, Goal) <= FMath::Square(Radius)) {
        Failure = NSLOCTEXT("Mount", "OnTheWay", "Your mount is on its way.");
        return false;
    }
    Agent.bEscaping = false;
    Agent.TravelTo(Goal);
    return true;
}
