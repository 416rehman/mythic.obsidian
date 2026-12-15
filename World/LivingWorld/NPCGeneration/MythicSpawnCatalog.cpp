#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicPopulationSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"

#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Components/SkeletalMeshComponent.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/AssetManager.h"
#include "GameplayTagsManager.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Engine/DataTable.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

namespace MythicPedFactory {
void FRoleCatalog::Assign(FMythicIdentityFragment& Identity, FGameplayTag Role) const {
    Identity.KindTag = Kind;
    Identity.RoleTag = Role;
}

FString FRoleCatalog::Report() const {
    return FString::Printf(TEXT("Role catalog: %d/%d registered roles, %d definitions, %d/%d groups, %d possessions, %d distinct items, %d errors."),
        ByTag.Num(), RoleKeys, Definitions, Groups.Num(), GroupDefinitions, Possessions, ItemAssets.Num(), Errors.Num());
}

FRoleCatalog LoadRoles(const UMythicFactionDatabaseSettings* Factions, EAudit Audit) {
    FRoleCatalog Catalog;
    Catalog.Kind = UMythicIdentitySettings::Get().RoleKind;
    auto* Manager = UAssetManager::GetIfInitialized();
    if (!Manager || !Factions || Factions->InitialFactions.IsEmpty()) {
        Catalog.Errors.Add(TEXT("Role selection requires the Asset Manager and authored factions."));
        return Catalog;
    }
    TSet<FGameplayTag> FactionTags;
    for (const auto& Faction : Factions->InitialFactions) {
        if (!Faction.FactionTag.IsValid() || FactionTags.Contains(Faction.FactionTag)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid or duplicate role faction %s."), *Faction.FactionTag.ToString()));
        }
        FactionTags.Add(Faction.FactionTag);
    }

    TArray<FPrimaryAssetId> Keys;
    Manager->GetPrimaryAssetIdList(UMythicNpcRoleDefinition::PrimaryAssetType, Keys);
    // Registry enumeration order differs between the editor and cooked builds. The draw must only depend on the seed.
    Keys.Sort([](const FPrimaryAssetId& A, const FPrimaryAssetId& B) { return A.LexicalLess(B); });
    Catalog.Definitions = Keys.Num();
    Catalog.Rows.Reserve(Keys.Num());
    Catalog.ByTag.Reserve(Keys.Num());
    bool bCivilian = false;
    bool bGuard = false;
    for (const auto& Key : Keys) {
        const FSoftObjectPath Path = Manager->GetPrimaryAssetPath(Key);
        const auto* Asset = Cast<UMythicNpcRoleDefinition>(Path.TryLoad());
        if (!Asset || Asset->GetPrimaryAssetId() != Key || FSoftObjectPath(Asset) != Path) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s has no matching definition at %s."), *Key.ToString(), *Path.ToString()));
            continue;
        }
        const int32 Before = Catalog.Errors.Num();
        Asset->Validate(Catalog.Errors, Audit == EAudit::LoadAssets);
        const auto& Row = Asset->Archetype;
        for (FGameplayTag Faction : Row.RequiredFactionTags) {
            if (!FactionTags.Contains(Faction)) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s requires missing faction %s."), *Key.ToString(), *Faction.ToString()));
            }
        }
        if (Catalog.Errors.Num() != Before) continue;
        if (Row.BaseWeight == 0.f || (Row.DayWeight == 0.f && Row.NightWeight == 0.f)
            || (Row.BiomeWeights.Num() == MythicBiomeCount && !Row.BiomeWeights.ContainsByPredicate([](float W) { return W > 0.f; }))
            || (Row.EconomyWeights.Num() == static_cast<int32>(EMythicSettlementEconomy::COUNT)
                && !Row.EconomyWeights.ContainsByPredicate([](float W) { return W > 0.f; }))) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s cannot be selected by any spawn request."), *Key.ToString()));
            continue;
        }
        if (Asset->AnchorPurpose == EMythicSpawnPointPurpose::Enemy) {
            const FGameplayTag Host = Row.RequiredFactionTags.First();
            if (Catalog.EnemyFaction.IsValid() && Catalog.EnemyFaction != Host) {
                Catalog.Errors.Add(FString::Printf(TEXT("Ambiguous hostile camp faction on %s."), *Key.ToString()));
                continue;
            }
            Catalog.EnemyFaction = Host;
        } else if (!Row.bRequiresSettlement && Row.bAllowedAlone && Row.RequiredFactionTags.IsEmpty()) {
            bCivilian |= Asset->AnchorPurpose == EMythicSpawnPointPurpose::Civilian;
            bGuard |= Asset->AnchorPurpose == EMythicSpawnPointPurpose::Guard;
        }
        Catalog.ByTag.Add(Row.RoleTag, Catalog.Rows.Num());
        FRole& Role = Catalog.Rows.AddDefaulted_GetRef();
        Role.Archetype = Row;
        Role.Anchor = Asset->AnchorPurpose;
        Role.Possessions = Asset->Possessions;
        Catalog.Possessions += Role.Possessions.Num();
        for (const auto& Rule : Role.Possessions) Catalog.ItemAssets.AddUnique(Rule.Item.ToSoftObjectPath());
    }

    if (!bCivilian || !bGuard || !Catalog.EnemyFaction.IsValid()) {
        Catalog.Errors.Add(TEXT("Missing ambient, guard or hostile camp role."));
    }
    const auto& Population = UMythicPopulationSettings::Get();
    for (const FGameplayTag Key : {Population.Patrol.SoldierRoleTag, Population.Patrol.TravelerRoleTag,
            Population.Traveler.CaravanRoleTag, Population.Traveler.PatrolRoleTag}) {
        const auto* Role = Catalog.Find(Key);
        if (!Role || Role->Anchor == EMythicSpawnPointPurpose::Enemy) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid patrol or traveler role %s in Mythic Population."), *Key.ToString()));
        }
    }
    LoadGroups(Catalog, Audit);
    const auto Registered = UGameplayTagsManager::Get().RequestGameplayTagChildrenInDictionary(TAG_NPC_ROLE);
    Catalog.RoleKeys = Registered.Num();
    for (FGameplayTag Role : Registered) {
        if (!Catalog.ByTag.Contains(Role)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Role key %s has no usable definition."), *Role.ToString()));
        }
    }
    if (Audit == EAudit::LoadAssets) {
        // Asset Manager exposes one path per key. Search by class too so duplicate and out-of-scan assets cannot hide.
        TArray<FAssetData> Authored;
        auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Registry.GetAssetsByClass(UMythicNpcRoleDefinition::StaticClass()->GetClassPathName(), Authored, true);
        for (const FAssetData& Data : Authored) {
            const auto Path = Data.GetSoftObjectPath();
            const auto Key = Manager->GetPrimaryAssetIdForPath(Path);
            if (Key.PrimaryAssetType != UMythicNpcRoleDefinition::PrimaryAssetType || Manager->GetPrimaryAssetPath(Key) != Path) {
                Catalog.Errors.Add(FString::Printf(TEXT("Unreachable or duplicate role asset %s."), *Path.ToString()));
            }
        }
        if (Authored.Num() != Keys.Num()) Catalog.Errors.Add(TEXT("Registered and authored role counts differ."));
        Catalog.Definitions = Authored.Num();
    }
    return Catalog;
}

FString FSpawnCatalog::Report() const {
    int32 Reachable = Domestic.Num();
    for (const auto& Pair : Wild) Reachable += Pair.Value.Num();
    return FString::Printf(TEXT("Spawn catalog: %d/%d reachable kinds, %d embodied, %d/%d presentations, %d Mass providers, %d references, %d/%d kind pairs, %d/%d rules, %d errors."),
        Reachable, SpeciesRows, Embodied, Presentation.Num(), PresentationRows, Providers, References,
        KindRelations.ResolvedPairs(), KindRelations.NumPairs(), KindRelations.UsedRules(), RelationRules, Errors.Num());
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
                if (!Public || !Kind->SpeciesTag.MatchesTag(Public->PublicArchetypeTag) || !Public->GetPrimaryAssetId().IsValid()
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

    const auto& Rules = UMythicRelationsAndLawSettings::Get().KindRules;
    Catalog.RelationRules = Rules.Num();
    Catalog.References += Rules.Num() * 2;
    Catalog.KindRelations.Compile(Catalog.SpeciesIds, UMythicIdentitySettings::Get().RoleKind, Rules, Catalog.Errors);
    const auto ById = [](const FMythicCreatureSpeciesRow& A, const FMythicCreatureSpeciesRow& B) {
        return A.SpeciesId < B.SpeciesId;
    };
    Catalog.Domestic.Sort(ById);
    for (auto& Pair : Catalog.Wild) Pair.Value.Sort(ById);
    return Catalog;
}
}
