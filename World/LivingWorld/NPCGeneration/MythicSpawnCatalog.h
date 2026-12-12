#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

namespace MythicPedFactory {
// Only validation loads optional visual assets. A server must not stream the client mesh
// providers to index the same gameplay rows.
enum class EAudit : uint8 { References, LoadAssets };

struct FSpawnCatalog {
    TMap<uint8, const FMythicCreatureSpeciesRow*> Species;
    TMap<FGameplayTag, uint8> SpeciesIds;
    TMap<uint8, const FMythicCreaturePresentationRow*> Presentation;
    TMap<EMythicBiome, TArray<const FMythicCreatureSpeciesRow*>> Wild;
    TArray<const FMythicCreatureSpeciesRow*> Domestic;
    TArray<FString> Errors;
    int32 SpeciesRows = 0;
    int32 PresentationRows = 0;
    int32 Embodied = 0;
    int32 Providers = 0;
    int32 References = 0;
    FString Report() const;
};

// Returned views borrow the supplied data tables. LivingWorld retains them for the session.
FSpawnCatalog CompileSpawnCatalog(const UDataTable* SpeciesTable, const UDataTable* PresentationTable, EAudit Audit);
}
