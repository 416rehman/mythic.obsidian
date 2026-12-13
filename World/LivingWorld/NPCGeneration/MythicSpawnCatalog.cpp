#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicPopulationSettings.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/DataTable.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

namespace MythicPedFactory {
FString FSpawnCatalog::Report() const {
    int32 Reachable = Domestic.Num();
    for (const auto& Pair : Wild) Reachable += Pair.Value.Num();
    return FString::Printf(TEXT("Spawn catalog: %d/%d reachable kinds, %d embodied, %d/%d presentations, %d Mass providers, %d references, %d errors."),
        Reachable, SpeciesRows, Embodied, Presentation.Num(), PresentationRows, Providers, References, Errors.Num());
}

FSpawnCatalog CompileSpawnCatalog(const UDataTable* SpeciesTable, const UDataTable* PresentationTable, EAudit Audit) {
    FSpawnCatalog Catalog;
    if (!SpeciesTable || SpeciesTable->GetRowStruct() != FMythicCreatureSpeciesRow::StaticStruct()) {
        Catalog.Errors.Add(TEXT("CreatureSpeciesTable must resolve to a species data table."));
    }
    if (!PresentationTable || PresentationTable->GetRowStruct() != FMythicCreaturePresentationRow::StaticStruct()) {
        Catalog.Errors.Add(TEXT("CreaturePresentationTable must resolve to a presentation data table."));
    }
    if (!Catalog.Errors.IsEmpty()) return Catalog;

    Catalog.SpeciesRows = SpeciesTable->GetRowMap().Num();
    Catalog.PresentationRows = PresentationTable->GetRowMap().Num();
    if (!Catalog.SpeciesRows) Catalog.Errors.Add(TEXT("CreatureSpeciesTable has no spawn definitions."));
    Catalog.Species.Reserve(Catalog.SpeciesRows);
    Catalog.SpeciesIds.Reserve(Catalog.SpeciesRows);
    Catalog.Presentation.Reserve(Catalog.PresentationRows);
    FGameplayTagContainer Kinds;
    SpeciesTable->ForeachRow<FMythicCreatureSpeciesRow>(TEXT("Spawn definitions"),
        [&](FName Name, const FMythicCreatureSpeciesRow& Row) {
            if (!Row.SpeciesId || !Row.SpeciesTag.IsValid() || Catalog.Species.Contains(Row.SpeciesId)
                || Catalog.SpeciesIds.Contains(Row.SpeciesTag)) {
                Catalog.Errors.Add(FString::Printf(TEXT("Species row %s has invalid or duplicate key %d (%s)."),
                    *Name.ToString(), Row.SpeciesId, *Row.SpeciesTag.ToString()));
                return;
            }
            Catalog.Species.Add(Row.SpeciesId, &Row);
            Catalog.SpeciesIds.Add(Row.SpeciesTag, Row.SpeciesId);
            Kinds.AddTag(Row.SpeciesTag);
            if (Row.Habitat == EMythicCreatureHabitat::Domestic && Row.DomesticAnimalsPerAnchor > 0) {
                Catalog.Domestic.Add(&Row);
            } else if (Row.Habitat == EMythicCreatureHabitat::Wild && Row.Biome < EMythicBiome::COUNT
                && FMath::IsFinite(Row.SpawnWeight) && Row.SpawnWeight > 0.f) {
                Catalog.Wild.FindOrAdd(Row.Biome).Add(&Row);
            } else {
                Catalog.Errors.Add(FString::Printf(TEXT("No ecology or livestock spawn can select %s."), *Row.SpeciesTag.ToString()));
            }
            if (!FMath::IsFinite(Row.BaseAggression) || Row.BaseAggression < 0.f || Row.BaseAggression > 1.f
                || (Row.bIsPackAnimal && (!Row.MinPackSize || Row.MaxPackSize < Row.MinPackSize))) {
                Catalog.Errors.Add(FString::Printf(TEXT("Invalid spawn tuning for %s."), *Row.SpeciesTag.ToString()));
            }
        });

    PresentationTable->ForeachRow<FMythicCreaturePresentationRow>(TEXT("Spawn presentations"),
        [&](FName Name, const FMythicCreaturePresentationRow& Row) {
            ++Catalog.References;
            const auto* Kind = Catalog.Species.FindRef(Row.SpeciesId);
            if (!Kind || Kind->EmbodimentClass.IsNull() || Catalog.Presentation.Contains(Row.SpeciesId)) {
                Catalog.Errors.Add(FString::Printf(TEXT("Presentation row %s targets missing, unembodied or duplicate species %d."),
                    *Name.ToString(), Row.SpeciesId));
                return;
            }
            Catalog.Presentation.Add(Row.SpeciesId, &Row);
        });

    const auto& Providers = UMythicPopulationSettings::Get().SpeciesProviders;
    Catalog.Providers = Providers.Num();
    for (const auto& [Id, Provider] : Providers) {
        ++Catalog.References;
        if (!Catalog.Presentation.Contains(Id) || Provider.IsNull()) {
            Catalog.Errors.Add(FString::Printf(TEXT("Mass provider for species %d needs both a presentation row and an asset."), Id));
        }
    }
    for (const auto& [Id, Kind] : Catalog.Species) {
        if (!Kind->PublicIdentityDefinition.IsNull()) {
            ++Catalog.References;
            if (Audit == EAudit::LoadAssets) {
                const auto* Public = Kind->PublicIdentityDefinition.LoadSynchronous();
                if (!Public || !Public->GetPrimaryAssetId().IsValid()
                    || UAssetManager::Get().GetPrimaryAssetPath(Public->GetPrimaryAssetId()) != Kind->PublicIdentityDefinition.ToSoftObjectPath()) {
                    Catalog.Errors.Add(FString::Printf(TEXT("%s references an unresolved public identity %s."),
                        *Kind->SpeciesTag.ToString(), *Kind->PublicIdentityDefinition.ToString()));
                }
            }
        }
        // Ecology can select kinds that have no visible body yet.
        if (Kind->EmbodimentClass.IsNull()) continue;
        ++Catalog.Embodied;
        ++Catalog.References;
        if (!Catalog.Presentation.Contains(Id)) {
            Catalog.Errors.Add(FString::Printf(TEXT("No presentation for embodied species %s (%d)."), *Kind->SpeciesTag.ToString(), Id));
        }
        if (Audit != EAudit::LoadAssets) continue;
        const auto* Class = Kind->EmbodimentClass.LoadSynchronous();
        if (!AMythicCreatureCharacter::CanUseEmbodimentClass(Class)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid body %s for %s."), *Kind->EmbodimentClass.ToString(), *Kind->SpeciesTag.ToString()));
            continue;
        }
        if (const auto* Reference = Providers.Find(Id)) {
            const auto* Provider = Reference->LoadSynchronous();
            const auto* Body = Class->GetDefaultObject<AMythicCreatureCharacter>();
            if (!Provider || Provider->GetSkinnedAsset() != Body->GetMesh()->GetSkinnedAsset()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Mass provider %s does not resolve to the body mesh for %s."),
                    *Reference->ToString(), *Kind->SpeciesTag.ToString()));
            }
        }
    }

    auto CheckSelector = [&](const FGameplayTagContainer& Selector) {
        for (const auto& Tag : Selector) {
            ++Catalog.References;
            // A parent selector can match several regional kinds in the same rule.
            if (!Kinds.HasTag(Tag)) {
                Catalog.Errors.Add(FString::Printf(TEXT("No authored species matches interaction selector %s."), *Tag.ToString()));
            }
        }
    };
    for (const auto& Rule : GetDefault<UMythicDeveloperSettings>()->CreatureInteractionRules) {
        CheckSelector(Rule.Observers);
        CheckSelector(Rule.Targets);
    }
    const auto ById = [](const FMythicCreatureSpeciesRow& A, const FMythicCreatureSpeciesRow& B) {
        return A.SpeciesId < B.SpeciesId;
    };
    Catalog.Domestic.Sort(ById);
    for (auto& Pair : Catalog.Wild) Pair.Value.Sort(ById);
    return Catalog;
}
}
