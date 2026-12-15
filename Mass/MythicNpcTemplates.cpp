#include "Mass/MythicNpcTemplates.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "Mass/EntityFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassWildlife.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityUtils.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassReplicationFragments.h"
#include "MassSpawnerSubsystem.h"
#include "MassSpringMovementFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
using EPurpose = EMythicNpcTemplate;

bool SupportsPurpose(const FMassArchetypeCompositionDescriptor& Row, EPurpose Purpose) {
    const bool bModular = Purpose == EPurpose::ModularVisual;
    const bool bSingle = Purpose == EPurpose::SingleVisual;
    if (Row.Contains<FMythicMassHumanoidVisual>() != bModular || Row.Contains<FMythicMassAnimalVisual>() != bSingle) return false;
    if (Purpose == EPurpose::Site) {
        return Row.Contains<FTransformFragment>() && !Row.Contains<FMythicIdentityFragment>()
            && !Row.Contains<FMythicNpcAgentFragment>() && !Row.Contains<FMassVelocityFragment>()
            && !Row.Contains<FMythicConditionFragment>();
    }
    const bool bRecord = !bModular && !bSingle;
    if (Row.Contains<FMythicIdentityFragment>() != bRecord || Row.Contains<FMythicConditionFragment>() != bRecord) return false;
    if (!bRecord) {
        return bSingle || (Row.Contains<FMythicMassPresentationMotion>() && Row.Contains<FTransformFragment>()
            && Row.Contains<FMassDesiredMovementFragment>() && Row.Contains<FSpringMovementRuntime>()
            && Row.Contains<FCharacterTrajectoryFragment>() && Row.Contains<FSpringMovementSettings>()
            && Row.Contains<FCharacterTrajectoryParameters>());
    }

    const bool bActive = Purpose != EPurpose::BodyLink;
    const bool bEcology = Purpose == EPurpose::Ecology || Purpose == EPurpose::DebugEcology || Purpose == EPurpose::EncounterEcology;
    const bool bScheduled = bActive && !bEcology;
    return Row.Contains<FMythicSignificanceFragment>() == bActive
        && Row.Contains<FMythicNPCTag>() == bScheduled && Row.Contains<FMythicScheduleFragment>() == bScheduled
        && Row.Contains<FMythicCreatureTag>() == bEcology && Row.Contains<FMythicCreatureFragment>() == bEcology
        && Row.Contains<FMythicDebugPedTag>() == (Purpose == EPurpose::DebugScheduled || Purpose == EPurpose::DebugEcology)
        && Row.Contains<FMythicEncounterEntityTag>() == (Purpose == EPurpose::EncounterScheduled || Purpose == EPurpose::EncounterEcology)
        && Row.Contains<FMythicGroupMemberTag>() == (Purpose == EPurpose::Group)
        && Row.Contains<FMythicGroupFragment>() == (Purpose == EPurpose::Group)
        && Row.Contains<FMythicSoldierTag>() == (Purpose == EPurpose::Patrol)
        && Row.Contains<FMythicTravelerTag>() == (Purpose == EPurpose::Passerby || Purpose == EPurpose::Traveler)
        && Row.Contains<FMythicTravelerFragment>() == (Purpose == EPurpose::Traveler);
}
}

bool MythicPedFactory::PrepareTemplates(UWorld& World) {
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

TArray<FMassEntityHandle> MythicPedFactory::CreateEntities(FMassEntityManager& Manager, EMythicNpcTemplate Template, int32 Count,
    TFunctionRef<void(TConstArrayView<FMassEntityHandle>)> Initialize) {
    if (Count <= 0 || Manager.RequiresDeferredCommands()) return {};
    UWorld* World = Manager.GetWorld();
    auto* Spawner = UWorld::GetSubsystem<UMassSpawnerSubsystem>(World);
    if (!Spawner || &Spawner->GetEntityManagerChecked() != &Manager) return {};
    const auto* Path = UMythicPopulationSettings::Get().NpcTemplates.Find(Template);
    const auto* Config = Path ? Path->Get() : nullptr;
    if (!Config) return {};
    const auto& Definition = Config->GetOrCreateEntityTemplate(*World);
    if (!SupportsPurpose(Definition.GetCompositionDescriptor(), Template)) return {};

    TArray<FMassEntityHandle> Entities;
    const auto Creation = Spawner->SpawnEntities(Definition, Count, Entities);
    if (!Creation || Entities.Num() != Count) return {};
    Initialize(Entities);
    return Entities;
}

FMassEntityHandle MythicPedFactory::CreateBodyLink(FMassEntityManager& Manager, const FMythicIdentityFragment& Identity) {
    const auto Entities = CreateEntities(Manager, EPurpose::BodyLink, 1, [&](TConstArrayView<FMassEntityHandle> Batch) {
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Batch[0]) = Identity;
    });
    return Entities.IsEmpty() ? FMassEntityHandle{} : Entities[0];
}

namespace {
void SetAgentComposition(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities,
    const FMassEntityTemplate& Definition, bool bActive) {
    const auto& Movement = Definition.GetCompositionDescriptor().GetElementsBitSet();
    FMassElementBitSet Remove;
    if (!bActive) {
        Remove = Movement;
        Remove.Add<FMassHighLODTag>();
        Remove.Add<FMassMediumLODTag>();
        Remove.Add<FMassLowLODTag>();
        Remove.Add<FMassInReplicationGridTag>();
        Remove.Add<FMassInNavigationObstacleGridTag>();
    }
    const FMassElementBitSet Empty;
    const auto& Add = bActive ? Movement : Empty;
    TArray<FMassArchetypeEntityCollection> Collections;
    UE::Mass::Utils::CreateEntityCollections(Manager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
    for (const auto& Collection : Collections) {
        // UE 5.9's batch move copies the old chunk layout on a cache miss. Variable tick needs the destination layout.
        const auto Current = Manager.GetArchetypeComposition(Collection.GetArchetype());
        Manager.CreateArchetype(Current.GetElementsBitSet() + Add - Remove);
    }
    if (bActive) Manager.BatchChangeCompositionForEntities(Collections, Add, Remove, Definition.GetSharedFragmentValues());
    else Manager.BatchChangeCompositionForEntities(Collections, Add, Remove);
}
}

namespace MythicPedFactory {
void ActivateAgents(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, TConstArrayView<FAgentSite> Sites) {
    UWorld* World = Manager.GetWorld();
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Template = Settings.Agents.Template.Get();
    const auto* Grid = Living.GetTerritoryGrid();
    if (!Template || !Grid || !World || World->GetNetMode() == NM_Client || Sites.IsEmpty()) return;
    const auto& Definition = Template->GetOrCreateEntityTemplate(*World);

    TArray<FMassEntityHandle> Entities;
    Entities.Reserve(Sites.Num());
    for (const auto& Site : Sites) {
        if (Manager.IsEntityActive(Site.Entity) && !Manager.DoesEntityHaveElement<FMythicDeadTag>(Site.Entity)
            && Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(Site.Entity)
            && !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Site.Entity)) {
            Entities.Add(Site.Entity);
        }
    }
    if (Entities.IsEmpty()) return;

    SetAgentComposition(Manager, Entities, Definition, true);

    const double Now = UMythicClockSubsystem::Now(*World);
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto& Decisions = UMythicDecisionSettings::Get();
    const auto& Schedule = Decisions.Schedule;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    FMassMovementParameters Walk;
    Walk.DefaultDesiredSpeed = Schedule.ResidentWalkSpeed;
    Walk.DefaultDesiredSpeedVariance = Schedule.ResidentWalkSpeedVariance;
    int32 Next = 0;
    for (const auto& Site : Sites) {
        if (!Entities.IsValidIndex(Next) || Site.Entity != Entities[Next]) continue;
        const auto Entity = Entities[Next++];
        Manager.SetEntityFragmentValues(Entity, Definition.GetInitialFragmentValues());
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity);
        auto& Animation = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
        FMythicPlacementParams Placement;
        const auto* Creature = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
        auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity);
        const auto* Class = Creature ? Living.FindCreatureEmbodimentClass(Creature->SpeciesId) : Living.GetRoleBodyClass();
        MythicPlacement::SetCapsuleDimensions(Class, Placement);
        Animation.LocomotionSet = Identity.GetKindTag();
        Animation.Seed = Identity.GetNameSeed();
        Animation.StartedAt = Now;
        Agent.Speed = Walk.GenerateDesiredSpeed({}, Identity.GetNameSeed());
        Agent.RoamRadius = Settings.Agents.RoamCells * Grid->GetCellSize();
        if (Creature) {
            const bool bSeeded = Manager.DoesEntityHaveElement<FMythicDebugPedTag>(Entity);
            Animation.Seed = FMythicCreatureVariationProfile::IdentitySeed(Identity.GetEntityId(), Creature->SpeciesId,
                bSeeded ? TOptional<uint32>(Animation.Seed) : TOptional<uint32>());
            if (const auto *Look = Living.FindCreaturePresentation(Creature->SpeciesId)) {
                const auto Roll = Look->Variation.Roll(Animation.Seed);
                Animation.Scale = Roll.BodyScale;
                Agent.Speed = Look->WalkSpeed * Roll.BodyScale;
                Agent.RunSpeed = Look->RunSpeed * Roll.BodyScale;
                Fight.Temperament = Roll.Temperament;
                Animation.Coat = Roll.CoatIndex;
            }
        }
        Shape.Radius = Placement.CapsuleRadius * Animation.Scale;
        Shape.CenterHeightOffset = Shape.HalfHeight = Placement.CapsuleHalfHeight * Animation.Scale;
        Manager.GetFragmentDataChecked<FAgentRadiusFragment>(Entity).Radius = Shape.Radius;
        Manager.GetFragmentDataChecked<FAgentHeightFragment>(Entity).Height = Shape.HalfHeight * 2.f;
        auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
        Pose.SetLocation(Site.Position);
        if (const auto* Post = Manager.GetFragmentDataPtr<FMythicPlacementFragment>(Entity)) {
            Pose.SetRotation(FRotator(0., Post->Facing, 0.).Quaternion());
            if (Post->bStationary) Agent.RoamRadius = 0.f;
        }
        Target.Center = Site.Position;
        Target.Forward = Pose.GetRotation().GetForwardVector();
        Target.SlackRadius = Shape.Radius;
        Target.CreateNewAction(EMassMovementAction::Stand, *World);
        Agent.Anchor = Site.Position;
        if (Creature && Creature->IsDomestic()) {
            if (const auto* Home = Manager.GetFragmentDataPtr<FMythicDomesticFragment>(Entity)) Agent.Anchor = Home->Center;
            Agent.RoamRadius = FMath::Min(Agent.RoamRadius, Creature->LivestockRadius);
            continue;
        }
        if (!Creature && Manager.DoesEntityHaveElement<FMythicTravelerTag>(Entity)) Agent.Speed = Settings.Traveler.TravelerSpeedCmPerSec;
        const auto* Profile = Class ? Class->GetDefaultObject<AMythicNPCCharacter>() : nullptr;
        const auto* Attack = Profile ? Profile->GetAttackAbility().GetDefaultObject() : nullptr;
        if (!Attack) continue;
        if (const auto* Natural = Cast<AMythicCreatureCharacter>(Profile)) {
            if (Natural->GetStrikeLength() <= 0.f) continue;
            Fight.Reach = Natural->GetStrikeReach() * Animation.Scale;
        } else {
            const auto* Role = Living.GetRoleCatalog().Find(Identity.GetRoleTag());
            if (!Role || !Role->CanFight()) continue;
            Fight.bHostile = Role->IsHostile();
            Fight.Reach = Decisions.MeleeAttackRange;
        }
        Fight.bRanged = Attack->GetAssetTags().HasTag(Decisions.RangedReach);
        Fight.Awareness = FMath::Max(Rules.MinimumAwarenessRange, Profile->GetNPCDataRef().SightRadius);
        Fight.Pursuit = FMath::Max(Fight.Awareness, Profile->GetNPCDataRef().LoseSightRadius);
    }
    if (Views) {
        for (const auto Entity : Entities) {
            if (Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Entity)
                || Manager.DoesEntityHaveElement<FMythicPlacementFragment>(Entity)) Views->Publish(Manager, Living, Entity);
        }
    }
}

void ReleaseAgents(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Entities) {
    const auto* Template = UMythicPopulationSettings::Get().Agents.Template.Get();
    if (Entities.IsEmpty() || !Template) return;
    TArray<FMassEntityHandle> Active;
    auto* Brain = Manager.GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto* Views = Manager.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    Active.Reserve(Entities.Num());
    for (const auto Entity : Entities) {
        if (!Manager.IsEntityActive(Entity) || !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity)) continue;
        Active.Add(Entity);
        if (Brain) Brain->ReleaseStrike(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
        const auto* Kind = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
        if (Kind && Kind->IsDomestic() && !Kind->bPlayerOwned) continue;
        auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        const auto& Transform = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
        Identity.SpawnOverridePos = Transform.GetLocation();
        if (auto* Post = Manager.GetFragmentDataPtr<FMythicPlacementFragment>(Entity)) Post->Facing = Transform.Rotator().Yaw;
        Identity.bHasSpawnOverride = true;
    }
    if (Views) Views->Forget(Active);
    if (!Active.IsEmpty()) SetAgentComposition(Manager, Active, Template->GetOrCreateEntityTemplate(*Manager.GetWorld()), false);
}
}
