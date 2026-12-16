#include "World/Entity/MythicCurrencyResolver.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Trading/MythicPlayerStall.h"

namespace MythicCurrency {
namespace {
const UMythicFactionDatabase *ResolveFactionDB(const UWorld *World, const UMythicFactionDatabase *ExplicitDB) {
    if (ExplicitDB || !World) {
        return ExplicitDB;
    }
    const UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    return LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
}

const AActor *UnwrapControllerPawn(const AActor *Actor) {
    if (const AController *Controller = Cast<AController>(Actor)) {
        if (const APawn *Pawn = Controller->GetPawn()) {
            return Pawn;
        }
    }
    return Actor;
}

const FMythicIdentityFragment *ResolveNpcIdentity(const UWorld *World, FMassEntityHandle Entity) {
    const auto *Mass = World && Entity.IsSet() ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass || !Mass->GetEntityManager().IsEntityValid(Entity)) return nullptr;
    return Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
}

FMassEntityHandle ResolveActiveNpc(const UWorld& World, const FMythicEntityId& Id) {
    if (const auto* Events = World.GetSubsystem<UMythicActionEventSubsystem>()) {
        const auto* Entry = Events->GetCombatLifeStates().FindEntry(Id);
        if (Entry && Entry->MassEntity.IsSet()) return Entry->MassEntity;
    }
    // Agents with no combat history still have an authority instance.
    const auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityPresentationInstance Instance;
    if (Registry && Registry->FindAuthorityInstance(Id, Instance)) {
        if (const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
            const auto Entity = Views->Resolve(Instance);
            if (Entity.IsSet()) return Entity;
        }
    }
    return FMythicLifeRules::ResolveMassEntity(&World, ResolveActorForEntity(&World, Id));
}

FMythicFactionId ReadNpcFaction(const UWorld &World, const FMythicEntityId &Id, FMassEntityHandle Entity) {
    // A recycled body or handle must never lend its next occupant's allegiance to the old id.
    if (const auto *Row = ResolveNpcIdentity(&World, Entity); Row && Row->GetEntityId() == Id) {
        return Row->GetFaction();
    }
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    if (!Registry) return {};
    if (const auto *Resident = Registry->FindResident(Id)) return Resident->Faction;
    const auto *Record = Registry->FindIdentityRecord(Id);
    return Record ? Record->Origin.Faction : FMythicFactionId{};
}

FGameplayTag FindAuthoredFactionTag(const AActor *Actor) {
    if (!Actor) {
        return FGameplayTag();
    }
    if (const AMythicNPCCharacter *Npc = Cast<AMythicNPCCharacter>(Actor)) {
        if (Npc->GetNPCDataRef().Faction.IsValid()) {
            return Npc->GetNPCDataRef().Faction;
        }
    }
    if (const UMythicOwnershipComponent *Ownership = Actor->FindComponentByClass<UMythicOwnershipComponent>()) {
        if (Ownership->GetOwnership().OwnerFactionTag.IsValid()) {
            return Ownership->GetOwnership().OwnerFactionTag;
        }
    }
    if (const AMythicSettlement *Settlement = Cast<AMythicSettlement>(Actor)) {
        if (Settlement->InitialFactionTag.IsValid()) {
            return Settlement->InitialFactionTag;
        }
    }
    return FGameplayTag();
}
}

FMythicEntityId ResolveEntityId(const AActor *Actor) {
    if (!IsValid(Actor)) {
        return {};
    }
    if (const AMythicPlayerState *PlayerState = Cast<AMythicPlayerState>(Actor)) {
        if (PlayerState->GetPersistentEntityId().IsValid()) {
            return PlayerState->GetPersistentEntityId();
        }
    }
    if (const AController *Controller = Cast<AController>(Actor)) {
        if (const AMythicPlayerState *PlayerState = Controller->GetPlayerState<AMythicPlayerState>()) {
            if (PlayerState->GetPersistentEntityId().IsValid()) {
                return PlayerState->GetPersistentEntityId();
            }
        }
        if (const APawn *Pawn = Controller->GetPawn()) {
            Actor = Pawn;
        }
    }
    if (const APawn *Pawn = Cast<APawn>(Actor)) {
        if (const AMythicPlayerState *PlayerState = Pawn->GetPlayerState<AMythicPlayerState>()) {
            if (PlayerState->GetPersistentEntityId().IsValid()) {
                return PlayerState->GetPersistentEntityId();
            }
        }
    }
    if (const UMythicEntityPresentationComponent *Presentation = Actor->FindComponentByClass<UMythicEntityPresentationComponent>()) {
        const FMythicEntityId AuthorityId = Presentation->GetAuthorityEntityId();
        if (AuthorityId.IsValid()) {
            return AuthorityId;
        }
    }
    if (const AMythicNPCCharacter *Npc = Cast<AMythicNPCCharacter>(Actor)) {
        const FMythicEntityId CombatId = Npc->GetCombatEntityId();
        if (CombatId.IsValid()) {
            return CombatId;
        }
    }
    if (const UMythicCognitiveBrainComponent *Brain = Actor->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
        if (const auto *Identity = ResolveNpcIdentity(Actor->GetWorld(), Brain->GetSourceEntity())) {
            if (Identity->GetEntityId().IsValid()) return Identity->GetEntityId();
        }
    }
    if (const UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Actor)) {
        const FMythicEntityId BoundId = Life->GetBoundEntityId();
        if (BoundId.IsValid()) {
            return BoundId;
        }
    }
    if (const IMythicSaveableActor *Saveable = Cast<IMythicSaveableActor>(Actor)) {
        const FMythicEntityId SaveId = Saveable->GetSaveableActorId();
        if (SaveId.IsValid()) {
            return SaveId;
        }
    }
    return {};
}

const AActor *ResolveActorForEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return nullptr;
    }
    if (const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
        if (const APawn *Pawn = Players->GetPawnForEntity(EntityId)) {
            return Pawn;
        }
    }
    if (const auto *Events = World->GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const auto *Entry = Events->GetCombatLifeStates().FindEntry(EntityId); Entry && Entry->BoundActor.IsValid()) {
            return Entry->BoundActor.Get();
        }
    }
    if (const auto *Presentation = World->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        FMythicEntityPresentationInstance Instance;
        if (Presentation->FindAuthorityInstance(EntityId, Instance)) {
            if (const auto *Comp = Presentation->ResolvePresentationComponent(Instance)) {
                return Comp->GetOwner();
            }
        }
    }
    return nullptr;
}

bool IsPursuing(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Target) {
    if (Npc.GetDomain() != EMythicEntityDomain::LivingWorld || !Target.IsValid()) return false;
    const auto Entity = ResolveActiveNpc(World, Npc);
    const auto* Identity = ResolveNpcIdentity(&World, Entity);
    if (!Identity || Identity->GetEntityId() != Npc) return false;
    const auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity);
    return Fight && Fight->Opponent == Target;
}

FMythicFactionId ResolveNpcFaction(const UWorld &World, const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) return {};
    return ReadNpcFaction(World, EntityId, ResolveActiveNpc(World, EntityId));
}

uint32 EntityKeyHash(const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) {
        return 0u;
    }
    const uint32 Hash = GetTypeHash(EntityId);
    return Hash != 0u ? Hash : 1u;
}

uint32 ResolveEntityKeyHash(const AActor *Actor) {
    return EntityKeyHash(ResolveEntityId(Actor));
}

FMythicFactionId ResolveActorFaction(const AActor *Actor, const UMythicFactionDatabase *FactionDB) {
    Actor = UnwrapControllerPawn(Actor);
    if (!IsValid(Actor)) {
        return FMythicFactionId();
    }

    const UWorld *World = Actor->GetWorld();
    if (const auto *Husk = Cast<AMythicNpcHusk>(Actor); World && Husk) {
        return ReadNpcFaction(*World, Husk->GetEntityId(), Husk->GetMassSource());
    }
    if (const UMythicCognitiveBrainComponent *Brain = Actor->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
        const auto Entity = Brain->GetSourceEntity();
        if (World && Entity.IsSet()) return ReadNpcFaction(*World, ResolveEntityId(Actor), Entity);
        if (Brain->GetFaction().IsValid()) {
            return Brain->GetFaction();
        }
    }

    if (const AMythicVendor *Vendor = Cast<AMythicVendor>(Actor)) {
        if (Vendor->GetVendorFaction().IsValid()) {
            return Vendor->GetVendorFaction();
        }
    }

    if (const AMythicSettlement *Settlement = Cast<AMythicSettlement>(Actor)) {
        if (Settlement->GetSettlementData().GoverningFaction.IsValid()) {
            return Settlement->GetSettlementData().GoverningFaction;
        }
    }

    const FGameplayTag AuthoredTag = FindAuthoredFactionTag(Actor);
    if (AuthoredTag.IsValid()) {
        if (const UMythicFactionDatabase *ResolvedDB = ResolveFactionDB(World, FactionDB)) {
            return ResolvedDB->FindFactionId(AuthoredTag);
        }
    }

    if (Actor->IsA<AMythicPlayerStall>()) {
        return ResolveLocationFaction(World, Actor->GetActorLocation());
    }

    return FMythicFactionId();
}

FGameplayTag ResolveActorFactionTag(const AActor *Actor, const UMythicFactionDatabase *FactionDB) {
    Actor = UnwrapControllerPawn(Actor);
    if (!IsValid(Actor)) {
        return FGameplayTag();
    }

    const UMythicFactionDatabase *ResolvedDB = ResolveFactionDB(Actor->GetWorld(), FactionDB);
    const FMythicFactionId FactionId = ResolveActorFaction(Actor, ResolvedDB);
    if (FactionId.IsValid() && ResolvedDB) {
        FMythicFactionData Data;
        if (ResolvedDB->GetFaction(FactionId, Data) && Data.FactionTag.IsValid()) {
            return Data.FactionTag;
        }
    }
    return FindAuthoredFactionTag(Actor);
}

FMythicFactionId ResolveLocationFaction(const UWorld *World, const FVector &Location) {
    UMythicLivingWorldSubsystem *LivingWorld = World ? UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World) : nullptr;
    const UMythicTerritoryGrid *Grid = LivingWorld ? LivingWorld->GetTerritoryGrid() : nullptr;
    if (!LivingWorld || !Grid) {
        return FMythicFactionId();
    }
    const FMythicCellCoord Cell = Grid->WorldToCell(Location);
    FMythicSettlementData Settlement;
    if (LivingWorld->CopySettlementAtCell(Cell, Settlement) && Settlement.GoverningFaction.IsValid()) {
        return Settlement.GoverningFaction;
    }
    return Grid->GetDominantFaction(Cell);
}
}
