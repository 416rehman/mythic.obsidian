#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"

class UMythicPersistentNPCRegistry;
enum class EMythicEntityIdentityProvenance : uint8;
struct FMythicPersistentEntityIdentityRecord;
struct FMythicResidentRecord;
class UMythicLivingWorldSubsystem;
class UWorld;
struct FMythicArchetypeContext;
struct FMassEntityManager;
struct FMythicNpcOrigin;
struct FMythicHabitatAdmission;
struct FMythicResourceStock;
enum class EMythicSettlementEconomy : uint8;

enum class EMythicSpawnPointPurpose : uint8;
enum class EMythicPedProjection : uint8 { Population, Debug, Encounter };
enum class EMythicPedPurpose : uint8 { Ambient, Ecology, Pen, Mount, Resident, HostileCamp, Ambush, Encounter, Dispatch, Designer, Group, Patrol, Passerby, Traveler };

struct FMythicPedSpawnRequest {
    FVector Location = FVector::ZeroVector;
    FGameplayTag Role;
    FGameplayTag Faction;
    // A splinter faction can govern a settlement without having a tag.
    FMythicFactionId SourceFaction;
    FGameplayTag Species;
    FGuid AuthoredGuid;
    FGameplayTag NamedType;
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
    FMythicResidentRecord MakeResident() const;
};

struct FMythicCreaturePedData {
    FMythicIdentityFragment Identity;
    FMythicCreatureFragment Creature;
};

namespace MythicPedFactory {
    constexpr int32 MaxPedsPerRequest = 16;
    constexpr int32 MaxEmbodiedDebugPeds = MaxPedsPerRequest;

    bool CreateGeneratedIdentity(UMythicPersistentNPCRegistry& Registry, EMythicEntityIdentityProvenance Provenance,
        FMythicIdentityFragment& Row, bool bCivilianDemographics, TOptional<uint32> SeedOverride = {});
    FMythicIdentityFragment LinkPlayer(const FMythicEntityId& Id, FGameplayTag Kind);
    FMythicIdentityFragment ProjectNpc(const FMythicPersistentEntityIdentityRecord& Record, FMythicCellCoord Cell,
        FGameplayTag Kind, FGameplayTag Role, FMythicFactionId Faction, FMythicFactionId TrueFaction = {});
    FMythicIdentityFragment ProjectResident(const FMythicPersistentEntityIdentityRecord& Record,
        const FMythicResidentRecord& Resident, FMythicCellCoord Cell, FGameplayTag Kind);
    const FMythicNpcOrigin* ResolveOrigin(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);

    FMythicPedSpawnResult QueueAmbientPeds(UWorld &World, const FMythicPedSpawnRequest &Request);

    TArray<FMassEntityHandle> CreateHumanoidEntities(FMassEntityManager& Manager, TConstArrayView<FMythicHumanoidPedData> Peds,
        EMythicPedProjection Projection = EMythicPedProjection::Population);
    TArray<FMassEntityHandle> CreateCreatureEntities(FMassEntityManager& Manager, TConstArrayView<FMythicCreaturePedData> Peds,
        EMythicPedProjection Projection = EMythicPedProjection::Population);

    bool Resolve(const UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request, FMythicCreaturePedData& Out);
    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicPedSpawnRequest& Request, FMythicCreaturePedData& Out);

    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicHabitatAdmission& Admission, double Now,
        FMythicCreaturePedData& Out);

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
        FGameplayTag NamedType;
        bool bPracticeTarget = false;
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
