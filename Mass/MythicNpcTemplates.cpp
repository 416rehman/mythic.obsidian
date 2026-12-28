#include "Mass/MythicNpcTemplates.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicNpcPresentation.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntitySubsystem.h"
#include "MassEntityTemplate.h"
#include "MassEntityTemplateRegistry.h"
#include "MassEntityUtils.h"
#include "MassLODFragments.h"
#include "MassLODUtils.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "MassReplicationFragments.h"
#include "MassSimulationLOD.h"
#include "MassSpawnerSubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
using EPurpose = EMythicNpcTemplate;
using EParts = EMythicNpcParts;

bool SupportsPurpose(const FMassArchetypeCompositionDescriptor& Row, EPurpose Purpose) {
    const bool bVisual = Purpose == EPurpose::Visual;
    if (Row.Contains<FMythicNpcVisual>() != bVisual || Row.Contains<FMythicMassPresentationMotion>() != bVisual) return false;
    if (Purpose == EPurpose::Site) {
        return Row.Contains<FTransformFragment>() && !Row.Contains<FMythicIdentityFragment>()
            && !Row.Contains<FMythicNpcAgentFragment>() && !Row.Contains<FMassVelocityFragment>()
            && !Row.Contains<FMythicConditionFragment>();
    }
    if (Row.Contains<FMythicIdentityFragment>() == bVisual || Row.Contains<FMythicConditionFragment>() == bVisual) return false;
    if (bVisual) return !Row.Contains<FMythicNpcAgentFragment>();
    const bool bNpc = Purpose == EPurpose::Npc;
    return Row.Contains<FMythicSignificanceFragment>() == bNpc && Row.Contains<FMythicNPCTag>() == bNpc
        && !Row.Contains<FMythicNpcAgentFragment>() && !Row.Contains<FMythicScheduleFragment>()
        && !Row.Contains<FMythicHabitatFragment>() && !Row.Contains<FMythicDebugNpcTag>()
        && !Row.Contains<FMythicEncounterEntityTag>() && !Row.Contains<FMythicGroupMemberTag>()
        && !Row.Contains<FMythicGroupFragment>() && !Row.Contains<FMythicSoldierTag>()
        && !Row.Contains<FMythicTravelerTag>() && !Row.Contains<FMythicTravelerFragment>();
}

const FMassEntityTemplate& RecordTemplate(UMassSpawnerSubsystem& Spawner, const FMassEntityTemplate& Base, EParts Parts) {
    const auto Id = FMassEntityTemplateIDFactory::MakeFlavor(Base.GetTemplateID(), static_cast<int32>(Parts));
    auto& Registry = Spawner.GetMutableTemplateRegistryInstance();
    if (const auto* Cached = Registry.FindTemplateFromTemplateID(Id)) return Cached->Get();

    FMassEntityTemplateData Record(Base);
    if (EnumHasAnyFlags(Parts, EParts::Schedule)) Record.AddFragment<FMythicScheduleFragment>();
    if (EnumHasAnyFlags(Parts, EParts::Habitat)) Record.AddFragment<FMythicHabitatFragment>();
    if (EnumHasAnyFlags(Parts, EParts::Debug)) Record.AddTag<FMythicDebugNpcTag>();
    if (EnumHasAnyFlags(Parts, EParts::Encounter)) Record.AddTag<FMythicEncounterEntityTag>();
    if (EnumHasAnyFlags(Parts, EParts::Group)) {
        Record.AddTag<FMythicGroupMemberTag>();
        Record.AddFragment<FMythicGroupFragment>();
    }
    if (EnumHasAnyFlags(Parts, EParts::Patrol)) Record.AddTag<FMythicSoldierTag>();
    if (EnumHasAnyFlags(Parts, EParts::Passerby | EParts::Traveler)) Record.AddTag<FMythicTravelerTag>();
    if (EnumHasAnyFlags(Parts, EParts::Traveler)) Record.AddFragment<FMythicTravelerFragment>();
    return Registry.FindOrAddTemplate(Id, MoveTemp(Record)).Get();
}
}

bool MythicNpcSpawner::PrepareTemplates(UWorld& World) {
    if (!World.GetSubsystem<UMassSpawnerSubsystem>()) return false;
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Template = Settings.Agents.Template.LoadSynchronous();
    const auto* Agent = Template ? &Template->GetOrCreateEntityTemplate(World) : nullptr;
    if (!Settings.Agents.IsValid() || !Agent || !SupportsAgents(*Agent)
        || (!World.IsNetMode(NM_Standalone) && !Agent->GetCompositionDescriptor().Contains<FMassReplicationLODFragment>())) {
        UE_LOG(LogMass, Error, TEXT("Invalid NPC agent settings or composition in Mythic Population"));
        return false;
    }
    const auto& Templates = Settings.NpcTemplates;
    TSet<FGuid> Seen;
    Seen.Add(Template->GetConfig().GetGuid());
    for (uint8 Index = 0; Index < static_cast<uint8>(EPurpose::Count); ++Index) {
        const auto Purpose = static_cast<EPurpose>(Index);
        const auto* Path = Templates.Find(Purpose);
        const auto* Config = Path ? Path->LoadSynchronous() : nullptr;
        if (!Config || !Config->GetConfig().GetGuid().IsValid() || Seen.Contains(Config->GetConfig().GetGuid())
            || !SupportsPurpose(Config->GetOrCreateEntityTemplate(World).GetCompositionDescriptor(), Purpose)) {
            UE_LOG(LogMass, Error, TEXT("Invalid or duplicate NPC template for %s in Mythic Population: %s"),
                *UEnum::GetValueAsString(Purpose), *GetPathNameSafe(Config));
            return false;
        }
        if (Purpose == EPurpose::Site && !World.IsNetMode(NM_Standalone) && !World.IsNetMode(NM_Client)
            && !Config->GetOrCreateEntityTemplate(World).GetCompositionDescriptor().Contains<FMassReplicationLODFragment>()) {
            UE_LOG(LogMass, Error, TEXT("The site template needs Mass Replication on the server."));
            return false;
        }
        Seen.Add(Config->GetConfig().GetGuid());
    }
    return true;
}

TArray<FMassEntityHandle> MythicNpcSpawner::CreateEntities(FMassEntityManager& Manager, EMythicNpcTemplate Template, int32 Count,
    TFunctionRef<void(TConstArrayView<FMassEntityHandle>)> Initialize, EMythicNpcParts Parts) {
    if (Count <= 0 || Manager.RequiresDeferredCommands()) return {};
    if (Template == EPurpose::Npc) {
        if (!EnumHasAnyFlags(Parts, EParts::Schedule | EParts::Habitat)) return {};
        const auto Scheduled = EParts::Group | EParts::Patrol | EParts::Passerby | EParts::Traveler;
        if (EnumHasAnyFlags(Parts, Scheduled) && !EnumHasAnyFlags(Parts, EParts::Schedule)) return {};
    } else if (Parts != EParts::None) {
        return {};
    }
    UWorld* World = Manager.GetWorld();
    auto* Spawner = UWorld::GetSubsystem<UMassSpawnerSubsystem>(World);
    if (!Spawner || &Spawner->GetEntityManagerChecked() != &Manager) return {};
    const auto* Path = UMythicPopulationSettings::Get().NpcTemplates.Find(Template);
    const auto* Config = Path ? Path->Get() : nullptr;
    if (!Config) return {};
    const auto& Base = Config->GetOrCreateEntityTemplate(*World);
    if (!SupportsPurpose(Base.GetCompositionDescriptor(), Template)) return {};
    const auto& Definition = Template == EPurpose::Npc ? RecordTemplate(*Spawner, Base, Parts) : Base;

    TArray<FMassEntityHandle> Entities;
    const auto Creation = Spawner->SpawnEntities(Definition, Count, Entities);
    if (!Creation || Entities.Num() != Count) return {};
    Initialize(Entities);
    return Entities;
}

FMassEntityHandle MythicNpcSpawner::CreateBodyLink(FMassEntityManager& Manager, const FMythicIdentityFragment& Identity) {
    const auto Entities = CreateEntities(Manager, EPurpose::BodyLink, 1, [&](TConstArrayView<FMassEntityHandle> Batch) {
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Batch[0]) = Identity;
    });
    return Entities.IsEmpty() ? FMassEntityHandle{} : Entities[0];
}

namespace {
uint32 BodySeed(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const FMythicNpcProfile& Kind) {
    const bool bSeeded = Manager.DoesEntityHaveElement<FMythicDebugNpcTag>(Entity);
    return FMythicNpcVariation::IdentitySeed(Identity.GetEntityId(), Kind.KindSeed,
        bSeeded ? TOptional<uint32>(Identity.GetNameSeed()) : TOptional<uint32>());
}

float PersonScale(const FMythicIdentityFragment& Identity, const UMythicNpcKindDefinition& Kind) {
    if (Kind.Rig() != EMythicNpcRig::Modular) return 1.f;
    return UMythicPopulationSettings::Get().BodyShapes.SampleStature(Identity.GetNameSeed()).Scale;
}

float RoamRadius(const UMythicTerritoryGrid& Grid) {
    return UMythicPopulationSettings::Get().Agents.RoamCells * Grid.GetCellSize();
}

/** What an NPC gains when players come near. */
FMassElementBitSet AgentElements(const FMassEntityTemplate& Definition) {
    auto Elements = Definition.GetCompositionDescriptor().GetElementsBitSet();
    // An initially Off row would lose its obstacle before the first viewer distance update.
    Elements.Remove<FMassOffLODTag>();
    Elements.Add<FMassLowLODTag>();
    Elements.Add<FMassInNavigationObstacleGridTag>();
    return Elements;
}

/** What an NPC gains when UMythicSignificanceProcessor lets it think. */
FMassElementBitSet MindElements(const FMassElementBitSet& Record) {
    FMassElementBitSet Mind;
    Mind.Add<FMythicHydratedTag>();
    if (Record.Contains<FMythicScheduleFragment>()) {
        Mind.Add<FMythicPersonalityFragment>();
        Mind.Add<FMythicSocialFragment>();
    }
    return Mind;
}

/** Registers every version that a group can have: far or near, thinking or not, at each distance level, and dead. */
void RegisterVersions(FMassEntityManager& Manager, const FMassElementBitSet& Record, const FMassElementBitSet& Agent) {
    if (!Record.Contains<FMythicNPCTag>() || !Record.Contains<FMythicSignificanceFragment>() || Record.Contains<FMythicHydratedTag>()
        || Record.Contains<FMythicNpcAgentFragment>() || Record.Contains<FMythicDeadTag>()) return;
    const FMassElementBitSet Thinking = Record + MindElements(Record);
    Manager.CreateArchetype(Thinking);
    for (const auto* Far : {&Record, &Thinking}) {
        for (const auto Level : {EMassLOD::Low, EMassLOD::Medium, EMassLOD::High}) {
            FMassElementBitSet Near = *Far + Agent;
            Near.Remove<FMassLowLODTag>();
            Near.Add(UE::MassLOD::GetLODTagFromLOD(Level));
            Manager.CreateArchetype(Near);
            Near.Add<FMythicDeadTag>();
            Manager.CreateArchetype(Near);
        }
    }
}

void SetAgentComposition(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities,
    const FMassEntityTemplate& Definition, const UMythicNpcKindDefinition* Kind) {
    FMassElementBitSet Add, Remove;
    if (Kind) {
        Add = AgentElements(Definition);
    } else {
        Remove = Definition.GetCompositionDescriptor().GetElementsBitSet();
        Remove.Add<FMassHighLODTag>();
        Remove.Add<FMassMediumLODTag>();
        Remove.Add<FMassLowLODTag>();
        Remove.Add<FMassInNavigationObstacleGridTag>();
    }
    TArray<FMassArchetypeEntityCollection> Collections;
    UE::Mass::Utils::CreateEntityCollections(Manager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
    for (const auto& Collection : Collections) {
        // UE 5.9's batch move copies the old chunk layout on a cache miss. Variable tick needs the destination layout.
        const auto Current = Manager.GetArchetypeComposition(Collection.GetArchetype());
        Manager.CreateArchetype(Current.GetElementsBitSet() + Add - Remove);
    }
    if (!Kind) {
        Manager.BatchChangeCompositionForEntities(Collections, Add, Remove);
        return;
    }
    auto Shared = Definition.GetSharedFragmentValues();
    auto Gait = Shared.GetConstSharedFragmentStruct(FMassMovementParameters::StaticStruct()).Get<FMassMovementParameters>();
    const auto& Body = Kind->Body;
    Gait.DefaultDesiredSpeed = Kind->Presentation.WalkSpeed;
    Gait.MaxSpeed = Kind->Presentation.RunSpeed;
    Gait.MinSpeed = Body.StopSpeed;
    Gait.MinSpeedAccelerating = Body.StartSpeed;
    Gait.MaxAcceleration = Gait.MaxSpeed / Body.AccelerationSeconds;
    auto Fragment = Manager.GetOrCreateConstSharedFragment(Gait.GetValidated());
    Shared.ReplaceSharedFragments(MakeArrayView(&Fragment, 1));
    Manager.BatchChangeCompositionForEntities(Collections, Add, Remove, Shared);
}
}

namespace MythicNpcSpawner {
void WatchNewGroups(UWorld& World) {
    auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Definition = UMythicPopulationSettings::Get().Agents.Template.Get()->GetOrCreateEntityTemplate(World);
    // Mass sorts all of its steps again in the update after it meets a new combination of data, which can take milliseconds.
    // One group brings more than ten of them, so they arrive together.
    Manager.GetOnNewArchetypeEvent().AddWeakLambda(&World,
        [&Manager, Agent = AgentElements(Definition)](const FMassArchetypeHandle& New) {
            RegisterVersions(Manager, Manager.GetArchetypeComposition(New).GetElementsBitSet(), Agent);
        });
}

bool CanIntroduce(const FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living,
    FMassEntityHandle Entity, const FMythicIdentityFragment& Identity, const FVector& Feet) {
    auto* World = Living.GetWorld();
    const auto* Kind = Living.FindKind(Identity.GetKindTag());
    const auto* Grid = Living.GetTerritoryGrid();
    if (!World || !Kind || !Grid) return false;
    const auto& Policy = UMythicIdentitySettings::Get();
    FMythicPlacementParams Params(Policy);
    Params.bRequireConcealment = !Identity.bHasEnteredWorld;
    Kind->Body.SetDimensions(Params);
    float Scale = PersonScale(Identity, *Kind);
    if (Manager.DoesEntityHaveElement<FMythicHabitatFragment>(Entity)) {
        // Leave room for a full patrol before a new arrival can notice the player.
        if (!Identity.bHasEnteredWorld &&
            FMythicMassViewers::Read(*World).WithinRange(Feet, Kind->Body.Sight + RoamRadius(*Grid))) return false;
        Scale *= Kind->Presentation.Variation.Roll(BodySeed(Manager, Entity, Identity, Kind->Profile)).BodyScale;
    }
    Params.CapsuleRadius *= Scale;
    Params.CapsuleHalfHeight *= Scale;
    const auto Center = Feet + FVector::UpVector * (Params.CapsuleHalfHeight + Policy.GroundClearance);
    return MythicPlacement::CheckSpawn(World, Params, Center) == EMythicSpawnPlacementResult::Ready;
}

FBuild ResolveBuild(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicIdentityFragment& Identity,
    const UMythicNpcKindDefinition& Kind) {
    FBuild Result;
    Result.Seed = Identity.GetNameSeed();
    Result.Scale = Kind.Body.Scale * PersonScale(Identity, Kind);
    if (!Manager.DoesEntityHaveElement<FMythicHabitatFragment>(Entity)) return Result;
    Result.Seed = BodySeed(Manager, Entity, Identity, Kind.Profile);
    Result.Individual = Kind.Presentation.Variation.Roll(Result.Seed);
    const bool bMount = Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity);
    Result.Scale = bMount ? Kind.Riding.Scale : Result.Scale * Result.Individual.BodyScale;
    Result.Coat = bMount ? Kind.Riding.Coat : Result.Individual.CoatIndex;
    return Result;
}

void ActivateAgents(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, TConstArrayView<FAgentSite> Sites) {
    UWorld* World = Manager.GetWorld();
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Template = Settings.Agents.Template.Get();
    const auto* Grid = Living.GetTerritoryGrid();
    if (!Template || !Grid || !World || World->GetNetMode() == NM_Client || Sites.IsEmpty()) return;
    const auto& Definition = Template->GetOrCreateEntityTemplate(*World);

    TArray<FMassEntityHandle> Entities;
    Entities.Reserve(Sites.Num());
    TArray<const UMythicNpcKindDefinition*, TInlineAllocator<32>> Kinds;
    Kinds.Reserve(Sites.Num());
    for (const auto& Site : Sites) {
        if (Manager.IsEntityActive(Site.Entity) && !Manager.DoesEntityHaveElement<FMythicDeadTag>(Site.Entity)
            && Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(Site.Entity)
            && !Manager.DoesEntityHaveElement<FMythicRiddenTag>(Site.Entity)
            && !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Site.Entity)) {
            const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Site.Entity);
            const auto* Kind = Identity ? Living.FindKind(Identity->GetKindTag()) : nullptr;
            if (!ensureMsgf(Kind, TEXT("Agent admission needs a registered kind."))) continue;
            Kinds.Add(Kind);
            Entities.Add(Site.Entity);
        }
    }
    if (Entities.IsEmpty()) return;

    auto& Obstacles = World->GetSubsystemChecked<UMassNavigationSubsystem>()->GetObstacleGridMutable();
    TMap<const UMythicNpcKindDefinition*, TArray<FMassEntityHandle, TInlineAllocator<8>>> Groups;
    for (int32 i = 0; i < Entities.Num(); ++i) Groups.FindOrAdd(Kinds[i]).Add(Entities[i]);
    for (const auto& [Kind, Rows] : Groups) SetAgentComposition(Manager, Rows, Definition, Kind);

    const double Now = UMythicClockSubsystem::Now(*World);
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto& Decisions = UMythicDecisionSettings::Get();
    const auto& Schedule = Decisions.Schedule;
    FMassMovementParameters Walk;
    Walk.DefaultDesiredSpeedVariance = Schedule.ResidentWalkSpeedVariance;
    int32 Next = 0;
    for (const auto& Site : Sites) {
        if (!Entities.IsValidIndex(Next) || Site.Entity != Entities[Next]) continue;
        const auto* Kind = Kinds[Next];
        const auto Entity = Entities[Next++];
        Manager.SetEntityFragmentValues(Entity, Definition.GetInitialFragmentValues());
        Manager.GetFragmentDataChecked<FMassSimulationLODFragment>(Entity).LOD = EMassLOD::Low;
        auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        Identity.bHasEnteredWorld = true;
        auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
        auto& Animation = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
        const auto* Habitat = Manager.GetFragmentDataPtr<FMythicHabitatFragment>(Entity);
        auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity);
        const auto& Body = Kind->Body;
        const auto Build = ResolveBuild(Manager, Entity, Identity, *Kind);
        Animation.Scale = Build.Scale;
        Animation.Seed = Build.Seed;
        Animation.Coat = Build.Coat;
        Animation.LocomotionSet = Identity.GetKindTag();
        Animation.StartedAt = Now;
        Agent.RoamRadius = RoamRadius(*Grid);
        if (Habitat) {
            const auto& Look = Kind->Presentation;
            Agent.StrideScale = Animation.Scale;
            Agent.Speed = Look.WalkSpeed * Animation.Scale;
            Agent.RunSpeed = Look.RunSpeed * Animation.Scale;
            Fight.bYoung = Build.Individual.Age == EMythicNpcAge::Young;
            Fight.Temperament = Build.Individual.Temperament;
        } else {
            Walk.DefaultDesiredSpeed = Kind->Presentation.WalkSpeed;
            Agent.Speed = Manager.DoesEntityHaveElement<FMythicTravelerTag>(Entity)
                ? Settings.Traveler.TravelerSpeedCmPerSec : Walk.GenerateDesiredSpeed({}, Identity.GetNameSeed());
            Agent.StrideScale = Agent.Speed / Kind->Presentation.WalkSpeed;
            Agent.RunSpeed = Kind->Presentation.RunSpeed * Agent.StrideScale;
        }
        const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity.GetAssignment());
        if (Job && Job->bPracticeTarget) Agent.Speed = Agent.RunSpeed = 0.f;
        if (const auto* Row = Manager.GetFragmentDataPtr<FMythicConditionFragment>(Entity); Row && Row->Values.IsSet()) {
            Living.RefreshAgentMovement(Entity, *Row, Now);
        }
        Agent.JumpHeight = Body.JumpHeight * Animation.Scale;
        Shape.Radius = Body.Radius * Animation.Scale;
        Shape.CenterHeightOffset = Shape.HalfHeight = Body.HalfHeight * Animation.Scale;
        Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius = Shape.Radius;
        Manager.GetFragmentDataChecked<FAgentHeightFragment>(Entity).Height = Shape.HalfHeight * 2.f;
        auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
        Pose.SetLocation(Site.Position);

        // Admission can run after Mass updates the grid. Index the capsule before publishing the first frame.
        FMassNavigationObstacleItem Item;
        Item.Entity = Entity;
        if (Manager.DoesEntityHaveElement<FMassAvoidanceColliderFragment>(Entity)) Item.ItemFlags |= EMassNavigationObstacleFlags::HasColliderData;
        const auto Bounds = FBox::BuildAABB(Site.Position, FVector(Shape.Radius, Shape.Radius, 0.));
        Manager.GetFragmentDataChecked<FMassNavigationObstacleGridCellLocationFragment>(Entity).CellLoc = Obstacles.Add(Item, Bounds);
        if (const auto* Post = Manager.GetFragmentDataPtr<FMythicPlacementFragment>(Entity)) {
            Pose.SetRotation(FRotator(0., Post->Facing, 0.).Quaternion());
            if (Post->bStationary) Agent.RoamRadius = 0.f;
        }
        Target.Center = Site.Position;
        Target.Forward = Pose.GetRotation().GetForwardVector();
        Target.SlackRadius = Shape.Radius;
        Target.CreateNewAction(EMassMovementAction::Stand, *World);
        Agent.Anchor = Site.Position;
        Site.SetFloor(Agent.Floor);
        if (Identity.GetRoleTag().IsValid()) {
            const auto Person = FMythicNPCGenerator::FindPersonality(Living, Identity);
            const auto Lean = [&Person](EMythicVentChannel From) {
                return Person.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)] - Person.VentWeights[static_cast<int32>(From)];
            };
            Fight.Nerve = Lean(EMythicVentChannel::Flee);
            Fight.Ruthlessness = Lean(EMythicVentChannel::Tend);
        }
        Fight.Awareness = Job ? Job->SightRadius : Body.Sight;
        Fight.Pursuit = Job ? Job->LoseSightRadius : Body.LoseSight;
        if (Habitat && Habitat->IsDomestic()) {
            if (const auto* Home = Manager.GetFragmentDataPtr<FMythicDomesticFragment>(Entity)) Agent.Anchor = Home->Center;
            Agent.RoamRadius = FMath::Min(Agent.RoamRadius, Habitat->LivestockRadius);
            continue;
        }
        if (!Body.HasAttack()) continue;
        if (Body.Strike) {
            Fight.NaturalWindup = Body.Windup;
            Fight.Reach = Body.Reach * Animation.Scale;
        } else {
            const auto* Role = Living.GetRoleCatalog().Find(Identity.GetRoleTag());
            const bool bTrained = Role && Role->CanFight();
            const auto* Belongings = Living.GetPersistentNPCRegistry()->FindNpcInventory(Identity.GetEntityId());
            // Anybody else fights only with what they picked up.
            if (bTrained || (Belongings && !Belongings->InventorySnapshot.IsEmpty())) Living.MassCombat().QueueEquipment(Entity);
            if (!bTrained) continue;
            Fight.Reach = Decisions.MeleeAttackRange;
        }
        Fight.StartingPressure = EstimatePressure(Living, Identity);
        Fight.bRanged = Body.StrikeTags.HasTag(Decisions.RangedReach);
    }
    if (Views) {
        for (const auto Entity : Entities) Views->Publish(Manager, Living, Entity);
    }
}

float EstimatePressure(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
    const auto* Origin = ResolveOrigin(Living, Identity);
    const auto* Kind = Living.FindKind(Identity.GetKindTag());
    if (!Origin || !Kind) return 0.f;
    const auto& Body = Kind->Body;
    const auto Scale = FMythicNpcCombatSpec::ResolveScaling(*Living.GetWorld(), Identity.GetEntityId(), Origin->CombatLevel,
        Kind->ResolveTier(Living.GetRoleCatalog().FindAssignment(Identity.GetAssignment())), Body.PartyHealth, Body.PartyDamage, true);
    return static_cast<float>(FMythicCombatPresentationProjectionRules::EstimateStartingPressure(Living.GetWorld(), Body.Effects)
        * Scale.HealthMult * Scale.DamageMult);
}

void ReleaseAgents(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities) {
    const auto* Template = UMythicPopulationSettings::Get().Agents.Template.Get();
    if (Entities.IsEmpty() || !Template) return;
    TArray<FMassEntityHandle> Active;
    auto *Living = Manager.GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    auto* Brain = Manager.GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto* Views = Manager.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    Active.Reserve(Entities.Num());
    for (const auto Entity : Entities) {
        if (!Manager.IsEntityActive(Entity) || !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity)) continue;
        Active.Add(Entity);
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        const auto Id = Identity.GetEntityId();
        if (Brain) Brain->ReleaseStrike(Id);
        if (Registry && Identity.GetRoleTag().IsValid() && !Registry->CommitEquipment(Id, true)) {
            UE_LOG(LogMass, Error, TEXT("Retaining pending gear wear for %s"), *Id.ToDebugString());
        }
        const auto* Kind = Manager.GetFragmentDataPtr<FMythicHabitatFragment>(Entity);
        if (Kind && Kind->IsDomestic() && !Kind->bPlayerOwned) continue;
        const auto& Transform = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
        Identity.SpawnOverridePos = Transform.GetLocation();
        if (auto* Post = Manager.GetFragmentDataPtr<FMythicPlacementFragment>(Entity)) Post->Facing = Transform.Rotator().Yaw;
        Identity.bHasSpawnOverride = true;
    }
    if (Views) Views->Forget(Active);
    if (!Active.IsEmpty()) SetAgentComposition(Manager, Active, Template->GetOrCreateEntityTemplate(*Manager.GetWorld()), nullptr);
}
}
