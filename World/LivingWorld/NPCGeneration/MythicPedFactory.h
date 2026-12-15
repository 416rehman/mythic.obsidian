#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"

class UMythicLivingWorldSubsystem;
class UWorld;
struct FMythicArchetypeContext;
struct FMassEntityManager;
struct FMythicResourceStock;
enum class EMythicSettlementEconomy : uint8;

enum class EMythicSpawnPointPurpose : uint8;
enum class EMythicPedProjection : uint8 { Population, Debug, Encounter };
enum class EMythicPedPurpose : uint8 { Ambient, Ecology, Resident, HostileCamp, Ambush, Encounter, Group, Patrol, Passerby, Traveler };

struct FMythicPedSpawnRequest {
    FVector Location = FVector::ZeroVector;
    FGameplayTag Role;
    FGameplayTag Faction;
    // A splinter faction can govern a settlement without having a tag.
    FMythicFactionId SourceFaction;
    FGameplayTag Species;
    int32 Count = 1;
    TOptional<int32> Seed;
    TOptional<EMythicSettlementEconomy> SettlementEconomy;
    EMythicPedPurpose Purpose = EMythicPedPurpose::Ambient;
    FMythicCellCoord Cell;
    uint16 PackId = 0;
    float LivestockRadius = 0.f;
};

struct FMythicPedSpawnResult {
    int32 Requested = 0;
    int32 Queued = 0;
    FString Error;
};

struct FMythicHumanoidPedData {
    FMythicIdentityFragment Identity;
    FMythicScheduleFragment Schedule;

    void Initialize(FMassEntityManager& Manager, FMassEntityHandle Entity) const;
};

struct FMythicCreaturePedData {
    FMythicIdentityFragment Identity;
    FMythicCreatureFragment Creature;
};

namespace MythicPedFactory {
    constexpr int32 MaxPedsPerRequest = 16;
    constexpr int32 MaxEmbodiedDebugPeds = MaxPedsPerRequest;

    FMythicPedSpawnResult QueueAmbientPeds(UWorld &World, const FMythicPedSpawnRequest &Request);

    TArray<FMassEntityHandle> CreateHumanoidEntities(FMassEntityManager& Manager, TConstArrayView<FMythicHumanoidPedData> Peds,
        EMythicPedProjection Projection = EMythicPedProjection::Population);
    TArray<FMassEntityHandle> CreateCreatureEntities(FMassEntityManager& Manager, TConstArrayView<FMythicCreaturePedData> Peds,
        EMythicPedProjection Projection = EMythicPedProjection::Population);

    bool Resolve(const UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request, FMythicCreaturePedData& Out);
    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request, FMythicCreaturePedData& Out);

    EMythicSettlementEconomy ResolveEconomy(EMythicSettlementEconomy Authored, const FMythicResourceStock &FactionBaseProduction);
    struct FRoleCatalog;

    // Reuse the distribution for the whole cell. Only the name seed differs between residents.
    struct FRoleBatch {
        struct FCandidate {
            float End;
            FGameplayTag Role;
        };
        TArray<FCandidate> Candidates;
        FMythicFactionId Faction;
        FMythicCellCoord Cell;
        EMythicPedPurpose Purpose = EMythicPedPurpose::Ambient;
        bool bCivilianPopulation = false;
        const FRoleCatalog* Owner = nullptr;
        FGameplayTag RequestedRole;
        FGameplayTag RequestedFaction;
        FMythicFactionId RequestedSourceFaction;
        TOptional<EMythicSettlementEconomy> SettlementEconomy;

        bool Build(const FRoleCatalog& Roles, const FMythicArchetypeContext& Context,
            EMythicSpawnPointPurpose Anchor, FGameplayTag Requested = {});
        FGameplayTag Select(uint32 Seed) const;
    };

    bool Resolve(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request, FRoleBatch& Out);
    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request,
        const FRoleBatch& Batch, FMythicHumanoidPedData& Out);
}
