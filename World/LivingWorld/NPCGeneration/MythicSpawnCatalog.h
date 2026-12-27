#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Groups/GroupTypes.h"
#include "World/LivingWorld/Activities/ActivityTypes.h"
#include "World/LivingWorld/Dialogue/MythicDialogueTypes.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "UObject/StrongObjectPtr.h"

#include "World/LivingWorld/Roles/MythicNpcRoleDefinition.h"

class UMythicFactionDatabaseSettings;

namespace MythicNpcSpawner {
// Only validation loads optional visual assets. A server must not stream the client mesh
// providers to index the same gameplay rows.
enum class EAudit : uint8 { References, LoadAssets };

struct FRole {
    FMythicArchetypeRow Archetype;
    FMythicNpcLevelBand Levels;
    TArray<TPair<EMythicVentChannel, float>> Responses;
    EMythicSpawnPointPurpose Anchor = EMythicSpawnPointPurpose::Any;
    bool bProtectedResident = false;
    FMythicTimeWindow DutyHours;
    TStrongObjectPtr<UMythicLootTable> TradeStock;
    TArray<FMythicResidentPossessionRule> Possessions;
    /** Whom somebody with this role knows from the start. Unset to follow the settlement. */
    TOptional<FMythicTieRules> Ties;

    bool CanFight() const { return IsMilitary() || IsHostile(); }
    bool IsMilitary() const { return Anchor == EMythicSpawnPointPurpose::Guard; }
    bool IsHostile() const { return Anchor == EMythicSpawnPointPurpose::Enemy; }
};

struct FRoleCatalog {
    FGameplayTag Kind;
    TArray<FRole> Rows;
    TArray<FMythicGroupTemplate> Groups;
    TArray<FMythicActivityDef> Activities;
    TArray<FMythicEncounterTemplate> Encounters;
    TArray<FMythicDialogueTemplate> Dialogue;
    TArray<FMythicNpcAssignment> Assignments;
    TMap<FGameplayTag, TArray<int32>> Candidates;
    float GuardSearchRadius = 0.f;
    /** The farthest that anybody sees by day, in centimeters. */
    float FarthestSight = 0.f;
    /** How much farther than ordinary ears the best ones hear. */
    float BestHearing = 0.f;
    int32 AssignmentKeys = 0;
    int32 ActivityKeys = 0;
    int32 DialogueKeys = 0;
    int32 EncounterKeys = 0;
    bool bNeedsMerchant = false;
    TMap<FGameplayTag, int32> ByTag;
    TArray<FSoftObjectPath> ItemAssets;
    FGameplayTag EnemyFaction;
    TArray<FString> Errors;
    int32 Definitions = 0;
    int32 GroupDefinitions = 0;
    int32 RoleKeys = 0;
    int32 Possessions = 0;

    const FMythicNpcAssignment* FindAssignment(FGameplayTag Key) const;

    TConstArrayView<int32> FindCandidates(FGameplayTag Request) const {
        const auto* Matches = Candidates.Find(Request);
        if (Matches) return *Matches;
        return {};
    }

    const FRole* Find(FGameplayTag Key) const {
        const int32* Index = ByTag.Find(Key);
        return Index ? &Rows[*Index] : nullptr;
    }
    FString Report() const;
};

const FRoleCatalog& GetRoles();
FRoleCatalog CompileRoleCatalog(const UMythicFactionDatabaseSettings* Factions,
    TConstArrayView<UMythicNpcRoleDefinition*> Definitions, const UMythicNpcKindDefinition* RoleKind, EAudit Audit);
FRoleCatalog LoadRoles(const UMythicFactionDatabaseSettings* Factions, const UMythicNpcKindDefinition* RoleKind, EAudit Audit);

struct FSpawnCatalog {
    TArray<TStrongObjectPtr<UMythicNpcKindDefinition>> Definitions;
    const UMythicNpcKindDefinition* RoleKind = nullptr;
    TMap<EMythicBiome, TArray<const FMythicNpcProfile*>> Wild;
    TArray<const FMythicNpcProfile*> Domestic;
    TArray<FString> Errors;
    FMythicKindRelations KindRelations;
    const UMythicNpcKindDefinition* Find(FMythicKindId Kind) const {
        return Definitions.IsValidIndex(Kind.GetIndex()) ? Definitions[Kind.GetIndex()].Get() : nullptr;
    }
    const UMythicNpcKindDefinition* Find(FGameplayTag Tag) const { return Find(KindRelations.Find(Tag)); }
    const FMythicNpcPresentation* FindPresentation(FMythicKindId Kind) const {
        const auto* Definition = Find(Kind);
        return Definition ? &Definition->Presentation : nullptr;
    }
    const TSoftObjectPtr<UAnimSequenceTransformProviderData>* FindProvider(FMythicKindId Kind, uint8 Coat = 0) const {
        const auto* Row = FindPresentation(Kind);
        if (!Row) return nullptr;
        const auto* Variant = Row->Variation.FindCoat(Coat);
        if (Variant && !Variant->Shape.IsNull()) return &Variant->Shape;
        return Row->Provider.IsNull() ? nullptr : &Row->Provider;
    }

    int32 RelationRules = 0;
    int32 AuthoredKinds = 0;
    int32 Providers = 0;
    int32 References = 0;
    FString Report() const;
};

const FSpawnCatalog& GetKinds();
MYTHIC_API FSpawnCatalog LoadKinds(EAudit Audit);
FSpawnCatalog CompileSpawnCatalog(TConstArrayView<UMythicNpcKindDefinition*> Definitions, EAudit Audit);
}
