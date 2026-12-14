#include "World/Entity/MythicCurrencyResolver.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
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

FGameplayTag FindAuthoredFactionTag(const AActor *Actor) {
    if (!Actor) {
        return FGameplayTag();
    }
    if (const AMythicNPCCharacter *Npc = Cast<AMythicNPCCharacter>(Actor)) {
        if (Npc->GetNPCDataRef().Faction.IsValid()) {
            return Npc->GetNPCDataRef().Faction;
        }
    }
    if (const AMythicVendor *Vendor = Cast<AMythicVendor>(Actor)) {
        if (Vendor->GetVendorFactionTag().IsValid()) {
            return Vendor->GetVendorFactionTag();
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
        const FMassEntityHandle Entity = Brain->GetSourceEntity();
        const UWorld *World = Actor->GetWorld();
        const UMassEntitySubsystem *Mass = (Entity.IsSet() && World) ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
            if (const FMythicIdentityFragment *Identity = Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity)) {
                if (Identity->EntityId.IsValid()) {
                    return Identity->EntityId;
                }
            }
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
    if (const UMythicCognitiveBrainComponent *Brain = Actor->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
        const FMassEntityHandle Entity = Brain->GetSourceEntity();
        const UMassEntitySubsystem *Mass = (Entity.IsSet() && World) ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
        if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
            if (const FMythicIdentityFragment *Identity = Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Entity)) {
                if (Identity->Faction.IsValid()) {
                    return Identity->Faction;
                }
            }
        }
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
