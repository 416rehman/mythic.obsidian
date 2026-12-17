#include "World/Entity/MythicCurrencyResolver.h"

#include "AI/NPCs/MythicNpcHusk.h"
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
#include "MassEntityView.h"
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

FMassEntityView MatchNpc(const UWorld& World, FMassEntityHandle Entity, const FMythicEntityId& Expected) {
    const auto* Mass = Entity.IsSet() ? World.GetSubsystem<UMassEntitySubsystem>() : nullptr;
    if (!Mass) return {};
    const auto Row = FMassEntityView::TryMakeView(Mass->GetEntityManager(), Entity);
    const auto* Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
    return Identity && Identity->GetEntityId() == Expected ? Row : FMassEntityView{};
}

FMythicFactionId ReadNpcFaction(const UWorld& World, const FMythicEntityId& Id, const FMassEntityView& Row) {
    if (Row.IsSet()) return Row.GetFragmentData<FMythicIdentityFragment>().GetFaction();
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
    if (const auto *Npc = Cast<AMythicNpcHusk>(Actor)) return Npc->GetEntityId();
    if (const UMythicEntityPresentationComponent *Presentation = Actor->FindComponentByClass<UMythicEntityPresentationComponent>()) {
        const FMythicEntityId AuthorityId = Presentation->GetAuthorityEntityId();
        if (AuthorityId.IsValid()) {
            return AuthorityId;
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

AActor *ResolveActorForEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return nullptr;
    }
    if (const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
        if (APawn *Pawn = Players->GetPawnForEntity(EntityId)) {
            return Pawn;
        }
    }
    if (const auto *Events = World->GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const auto *Entry = Events->GetCombatLifeStates().FindEntry(EntityId); Entry
            && Entry->BoundActor.IsValid() && ResolveEntityId(Entry->BoundActor.Get()) == EntityId) {
            return Entry->BoundActor.Get();
        }
    }
    if (const auto *Presentation = World->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        FMythicEntityPresentationInstance Instance;
        if (Presentation->FindAuthorityInstance(EntityId, Instance)) {
            if (const auto *Comp = Presentation->ResolvePresentationComponent(Instance); Comp && Comp->GetAuthorityEntityId() == EntityId) {
                return Comp->GetOwner();
            }
        }
    }
    return nullptr;
}

FMassEntityView ResolveNpc(const UWorld& World, const FMythicEntityId& Id) {
    if (!Id.IsValid() || Id.GetDomain() != EMythicEntityDomain::LivingWorld) return {};
    if (const auto* Events = World.GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const auto* Entry = Events->GetCombatLifeStates().FindEntry(Id)) {
            const auto Row = MatchNpc(World, Entry->MassEntity, Id);
            if (Row.IsSet()) return Row;
        }
    }
    // The last combat record can outlive a visit.
    const auto* Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    FMythicEntityPresentationInstance Instance;
    if (Registry && Views && Registry->FindAuthorityInstance(Id, Instance)) {
        return MatchNpc(World, Views->Resolve(Instance), Id);
    }
    return {};
}

bool IsPursuing(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Target) {
    if (Npc.GetDomain() != EMythicEntityDomain::LivingWorld || !Target.IsValid()) return false;
    const auto Row = ResolveNpc(World, Npc);
    const auto* Fight = Row.IsValid() ? Row.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
    return Fight && Fight->Opponent == Target;
}

FMythicFactionId ResolveNpcFaction(const UWorld &World, const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) return {};
    return ReadNpcFaction(World, EntityId, ResolveNpc(World, EntityId));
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
        const auto Id = Husk->GetEntityId();
        return ReadNpcFaction(*World, Id, MatchNpc(*World, Husk->GetMassSource(), Id));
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
        const UMythicFactionDatabase::FReadScope Factions(*ResolvedDB);
        if (const auto *Data = Factions.Find(FactionId); Data && Data->FactionTag.IsValid()) {
            return Data->FactionTag;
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
