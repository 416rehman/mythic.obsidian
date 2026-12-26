#pragma once

#include "CoreMinimal.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcTemplates.h"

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
enum class EMythicNpcPurpose : uint8 { Ambient, Ecology, Pen, Mount, Resident, HostileCamp, Ambush, Encounter, Dispatch, Designer, Group, Patrol, Passerby, Traveler };

struct FMythicNpcSpawnRequest {
    FVector Location = FVector::ZeroVector;
    FGameplayTag Role;
    FGameplayTag Faction;
    // A splinter faction can govern a settlement without having a tag.
    FMythicFactionId SourceFaction;
    FGameplayTag Kind;
    FGuid AuthoredGuid;
    FGameplayTag Assignment;
    int32 Count = 1;
    TOptional<int32> Seed;
    TOptional<EMythicSettlementEconomy> SettlementEconomy;
    EMythicNpcPurpose Purpose = EMythicNpcPurpose::Ambient;
    FMythicCellCoord Cell;
    uint64 PackId = 0;
    float LivestockRadius = 0.f;
};

struct FMythicNpcSpawnResult {
    int32 Requested = 0;
    int32 Queued = 0;
    FString Error;
};

struct FMythicNpcSpawn {
    FMythicIdentityFragment Identity;
    FMythicScheduleFragment Schedule;
    FMythicHabitatFragment Habitat;

    EMythicNpcParts Parts() const;

    void Initialize(FMassEntityManager& Manager, FMassEntityHandle Entity) const;
    FMythicResidentRecord MakeResident() const;
};

namespace MythicNpcSpawner {
    bool CreateGeneratedIdentity(UMythicPersistentNPCRegistry& Registry, EMythicEntityIdentityProvenance Provenance,
        FMythicIdentityFragment& Row, bool bCivilianDemographics, TOptional<uint32> SeedOverride = {});
    FMythicIdentityFragment LinkPlayer(const FMythicEntityId& Id, FGameplayTag Kind);
    FMythicIdentityFragment ProjectNpc(const FMythicPersistentEntityIdentityRecord& Record, FMythicCellCoord Cell,
        FGameplayTag Kind, FGameplayTag Role, FMythicFactionId Faction, FMythicFactionId TrueFaction = {});
    FMythicIdentityFragment ProjectResident(const FMythicPersistentEntityIdentityRecord& Record,
        const FMythicResidentRecord& Resident, FMythicCellCoord Cell, FGameplayTag Kind);
    /** Carries a new home or allegiance of a resident over to the body that is already in the world. */
    void FollowResident(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicResidentRecord& Resident);
    const FMythicNpcOrigin* ResolveOrigin(UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity);

    FMythicNpcSpawnResult QueueAmbientNpcs(UWorld &World, const FMythicNpcSpawnRequest &Request);

    TArray<FMassEntityHandle> CreateNpcs(FMassEntityManager& Manager, TConstArrayView<FMythicNpcSpawn> Rows,
        EMythicNpcParts Extra = EMythicNpcParts::None);

    bool RestoreHabitat(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
        const FMythicPersistentEntityIdentityRecord& Record, FMythicNpcSpawn& Out);
    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request, FMythicNpcSpawn& Out);

    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicHabitatAdmission& Admission, double Now,
        FMythicNpcSpawn& Out);

    EMythicSettlementEconomy ResolveEconomy(EMythicSettlementEconomy Authored, const FMythicResourceStock &FactionBaseProduction);
    struct FRoleCatalog;

    // A cell shares the role weights and habitat rules. Each member keeps its own seed, pack and anchor.
    struct FSpawnPlan {
        struct FCandidate {
            float End;
            FGameplayTag Role;
        };
        TArray<FCandidate> Candidates;
        FMythicHabitatFragment Habitat;
        FGameplayTag Kind;
        FMythicFactionId Faction;
        FMythicCellCoord Cell;
        EMythicNpcPurpose Purpose = EMythicNpcPurpose::Ambient;
        bool bCivilianPopulation = false;
        const FRoleCatalog* Owner = nullptr;
        FGameplayTag RequestedRole;
        FGameplayTag Assignment;
        bool bPracticeTarget = false;
        FGameplayTag RequestedFaction;
        FMythicFactionId RequestedSourceFaction;
        TOptional<EMythicSettlementEconomy> SettlementEconomy;

        bool Build(const FRoleCatalog& Roles, const FMythicArchetypeContext& Context,
            EMythicSpawnPointPurpose Anchor, FGameplayTag Requested = {});
        FGameplayTag Select(uint32 Seed) const;
    };

    bool Resolve(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request, FSpawnPlan& Out);
    bool PrepareSpawn(UMythicLivingWorldSubsystem& Living, const FMythicNpcSpawnRequest& Request,
        const FSpawnPlan& Batch, FMythicNpcSpawn& Out);
}
