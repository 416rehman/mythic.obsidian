#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"

class UMythicPersistentNPCRegistry;
class UMythicRoleDatabase;
class UMythicLivingWorldSettings;
class UWorld;
struct FMythicArchetypeContext;
struct FMassEntityManager;
struct FMythicArchetypeRow;
struct FMythicCreatureSpeciesRow;
struct FMythicResourceStock;
struct FMythicSpawnPoint;
enum class EMythicSettlementEconomy : uint8;

struct FMythicPedSpawnRequest {
    FVector Location = FVector::ZeroVector;
    FGameplayTag Role;
    FGameplayTag Faction;
    FGameplayTag Species;
    int32 Count = 1;
    TOptional<int32> Seed;
};

struct FMythicPedSpawnResult {
    int32 Requested = 0;
    int32 Queued = 0;
    FString Error;
};

struct FMythicHumanoidPedData {
    FMythicIdentityFragment Identity;
    FMythicScheduleFragment Schedule;
};

struct FMythicCreaturePedData {
    FMythicIdentityFragment Identity;
    FMythicCreatureFragment Creature;
};

namespace MythicPedFactory {
    constexpr int32 MaxPedsPerRequest = 16;
    constexpr int32 MaxEmbodiedDebugPeds = MaxPedsPerRequest;

    FMythicPedSpawnResult QueueAmbientPeds(UWorld &World, const FMythicPedSpawnRequest &Request);

    void CreateHumanoidEntities(FMassEntityManager &Manager, TConstArrayView<FMythicHumanoidPedData> Peds, bool bDebug = false);
    void CreateCreatureEntities(FMassEntityManager &Manager, TConstArrayView<FMythicCreaturePedData> Peds, bool bDebug = false);

    bool GenerateCreature(UMythicPersistentNPCRegistry &Registry, const FMythicCreatureSpeciesRow &Species,
        FMythicCellCoord Cell, uint16 PackId, TOptional<uint32> Seed, const FMythicSpawnPoint *LivestockAnchor,
        FMythicCreaturePedData &Out);

    EMythicSettlementEconomy ResolveEconomy(EMythicSettlementEconomy Authored, const FMythicResourceStock &FactionBaseProduction);
    float ResolveDayFactor(const UWorld &World, const UMythicLivingWorldSettings &Settings);
    FGameplayTag DeriveArchetype(TConstArrayView<FMythicArchetypeRow> Catalog, const FMythicArchetypeContext &Context,
        uint32 NameHash, const FMythicArchetypeRow *&OutChosen);
    FGameplayTag ResolveGeneratedRole(TConstArrayView<FMythicArchetypeRow> Catalog, const UMythicRoleDatabase *RoleDB,
        const FMythicArchetypeContext &Context, uint32 NameHash);
}
