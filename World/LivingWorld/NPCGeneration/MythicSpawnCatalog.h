#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Groups/GroupTypes.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

#include "World/LivingWorld/Roles/MythicNpcRoleDefinition.h"

class UMythicFactionDatabaseSettings;
struct FMythicIdentityFragment;

namespace MythicPedFactory {
// Only validation loads optional visual assets. A server must not stream the client mesh
// providers to index the same gameplay rows.
enum class EAudit : uint8 { References, LoadAssets };

struct FRole {
    FMythicArchetypeRow Archetype;
    EMythicSpawnPointPurpose Anchor = EMythicSpawnPointPurpose::Any;
    TArray<FMythicResidentPossessionRule> Possessions;
};

struct FRoleCatalog {
    FGameplayTag Kind;
    TArray<FRole> Rows;
    TArray<FMythicGroupTemplate> Groups;
    TMap<FGameplayTag, int32> ByTag;
    TArray<FSoftObjectPath> ItemAssets;
    FGameplayTag EnemyFaction;
    TArray<FString> Errors;
    int32 Definitions = 0;
    int32 GroupDefinitions = 0;
    int32 RoleKeys = 0;
    int32 Possessions = 0;

    void Assign(FMythicIdentityFragment& Identity, FGameplayTag Role) const;
    const FRole* Find(FGameplayTag Key) const {
        const int32* Index = ByTag.Find(Key);
        return Index ? &Rows[*Index] : nullptr;
    }
    FString Report() const;
};

FRoleCatalog LoadRoles(const UMythicFactionDatabaseSettings* Factions, EAudit Audit);

struct FSpawnCatalog {
    TMap<uint8, const FMythicCreatureSpeciesRow*> Species;
    TMap<FGameplayTag, uint8> SpeciesIds;
    TMap<uint8, const FMythicCreaturePresentationRow*> Presentation;
    TMap<EMythicBiome, TArray<const FMythicCreatureSpeciesRow*>> Wild;
    TArray<const FMythicCreatureSpeciesRow*> Domestic;
    TArray<FString> Errors;
    FMythicKindRelations KindRelations;
    int32 RelationRules = 0;
    int32 SpeciesRows = 0;
    int32 PresentationRows = 0;
    int32 Embodied = 0;
    int32 Providers = 0;
    int32 References = 0;
    FString Report() const;
};

// Returned views borrow the supplied data tables. LivingWorld retains them for the session.
MYTHIC_API FSpawnCatalog CompileSpawnCatalog(const UDataTable* SpeciesTable, const UDataTable* PresentationTable, EAudit Audit);
}
