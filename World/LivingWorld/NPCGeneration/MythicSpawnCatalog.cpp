#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "System/MythicAssetManager.h"

#include "AI/NPCs/NPCDefinition.h"
#include "AI/NPCs/MythicNPCAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcCatalog.h"
#include "Engine/AssetManager.h"
#include "GameplayTagsManager.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Settings/MythicWorldSimulationSettings.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif
#include "Settings/MythicDirectorSettings.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

const FPrimaryAssetType UNPCDefinition::PrimaryAssetType(TEXT("MythicNamedNpc"));
const FPrimaryAssetType UMythicNpcDialogueDefinition::PrimaryAssetType(TEXT("MythicNpcDialogue"));

namespace MythicPedFactory {
const UNPCDefinition* FRoleCatalog::FindNamed(FGameplayTag Type) const {
    for (const auto* Candidate : FindCandidates(Type)) {
        if (Candidate->NPCType == Type) return Candidate;
    }
    return nullptr;
}

FString FRoleCatalog::Report() const {
    return FString::Printf(TEXT("Role catalog: %d/%d registered roles, %d definitions, %d/%d groups, ")
        TEXT("%d/%d activities, %d/%d encounters, %d/%d lines, %d/%d named NPCs, %d possessions, %d distinct items, %d errors."),
        ByTag.Num(), RoleKeys, Definitions, Groups.Num(), GroupDefinitions,
        Activities.Num(), ActivityKeys, Encounters.Num(), EncounterKeys, Dialogue.Num(), DialogueKeys,
        Named.Num(), NamedKeys, Possessions, ItemAssets.Num(), Errors.Num());
}

namespace {
template<class T>
void SortByDrawOrder(TArray<T>& Rows, const TCHAR* Label, TArray<FString>& Errors) {
    if (Rows.IsEmpty()) Errors.Add(FString::Printf(TEXT("No %s definitions."), Label));
    Rows.Sort([](const T& A, const T& B) { return A.DrawOrder < B.DrawOrder; });
    for (int32 Index = 0; Index < Rows.Num(); ++Index) {
        if (Rows[Index].DrawOrder < 0 || (Index && Rows[Index].DrawOrder == Rows[Index-1].DrawOrder)) {
            Errors.Add(FString::Printf(TEXT("Invalid or duplicate %s order %d."), Label, Rows[Index].DrawOrder));
        }
    }
}

void LoadActivities(FRoleCatalog& Catalog, EAudit Audit) {
    auto Missing = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_NPC_ACTIVITY);
    Catalog.ActivityKeys = Missing.Num();
    for (const auto* Asset : LoadDefinitions<UMythicNpcActivityDefinition>(Audit == EAudit::LoadAssets, Catalog.Errors)) {
        const auto& Row = Asset->Activity;
        if (!Missing.RemoveTag(Row.ActivityTag) || Row.DisplayName.IsEmpty()
            || !FMath::IsFinite(Row.RelativeWeight) || Row.RelativeWeight <= 0.f
            || (Row.TargetKind == EMythicActivityTargetKind::NearbyMerchant && !Row.bRequiresNearbyMerchant)
            || (Row.bRequiresWaterAdjacent && !Row.EligibleBiomes.IsEmpty() && !Row.EligibleBiomes.Contains(EMythicBiome::Wetland))) {
            Catalog.Errors.Add(FString::Printf(TEXT("Unreachable or invalid activity %s."), *Asset->GetPathName()));
            continue;
        }
        for (const auto Role : Row.EligibleRoles) {
            if (!Catalog.Find(Role)) Catalog.Errors.Add(FString::Printf(TEXT("%s requires missing role %s."),
                *Asset->GetPathName(), *Role.ToString()));
        }
        Catalog.Activities.Add(Row);
        Catalog.bNeedsMerchant |= Row.bRequiresNearbyMerchant;
    }
    for (const auto Tag : Missing) Catalog.Errors.Add(FString::Printf(TEXT("No activity defines %s."), *Tag.ToString()));
    SortByDrawOrder(Catalog.Activities, TEXT("activity"), Catalog.Errors);
}

void CompileNamed(FRoleCatalog& Catalog, EAudit Audit, const TSet<FGameplayTag>& Factions,
                  TConstArrayView<UNPCDefinition*> Named) {
    auto& Tags = UGameplayTagsManager::Get();
    const auto All = Tags.RequestGameplayTagChildren(TAG_NPC_TYPE);
    FGameplayTagContainer Missing;
    for (const auto Key : All) {
        if (Tags.RequestGameplayTagChildren(Key).IsEmpty()) Missing.AddTag(Key);
    }
    Catalog.NamedKeys = Missing.Num();
    TSet<FGuid> Ids;
    for (auto* Asset : Named) {
        const auto* Role = Catalog.Find(Asset->Role);
        if (!Missing.RemoveTag(Asset->NPCType) || !Role || !Asset->NPCId.IsValid() || Ids.Contains(Asset->NPCId)
            || (Asset->bPracticeTarget && (Role->CanFight() || Asset->Faction.IsValid()))
            || !Asset->NPCClass || Asset->NPCClass->HasAnyClassFlags(CLASS_Abstract)
            || (Asset->Faction.IsValid() && !Factions.Contains(Asset->Faction))
            || (!Role->Archetype.RequiredFactionTags.IsEmpty() && !Role->Archetype.RequiredFactionTags.HasTagExact(Asset->Faction))
            || Asset->PublicIdentityDefinition.IsNull()) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s needs a unique key, role, compatible faction, body and public identity."),
                *Asset->GetPathName()));
            continue;
        }
        if (Asset->bPracticeTarget && (!Asset->ReadAction || !Asset->ReadAction->ActionTag.IsValid() || Asset->PracticeInstructions.IsEmpty())) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s needs a Read action and practice instructions."), *Asset->GetPathName()));
        }
        if (Audit == EAudit::LoadAssets) {
            const auto* Public = Asset->PublicIdentityDefinition.LoadSynchronous();
            if (!Public || (Asset->bPracticeTarget && !Public->StationaryMesh)
                || UAssetManager::Get().GetPrimaryAssetPath(Public->GetPrimaryAssetId()) != Asset->PublicIdentityDefinition.ToSoftObjectPath()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Missing public identity on %s."), *Asset->GetPathName()));
            }
        }
        Ids.Add(Asset->NPCId);
        Catalog.Named.Emplace(Asset);
        for (auto Key = Asset->NPCType; Key.MatchesTag(TAG_NPC_TYPE); Key = Key.RequestDirectParent()) {
            Catalog.Candidates.FindOrAdd(Key).Add(Asset);
        }
    }
    for (const auto Key : Missing) Catalog.Errors.Add(FString::Printf(TEXT("No named NPC defines %s."), *Key.ToString()));

    const auto& Director = UMythicDirectorSettings::Get();
    for (const auto Key : {Director.BountyHunters.HunterNPCType, Director.Avengers.AvengerNPCType,
            Director.CampEvents.AmbushNPCType, Director.FarmRaids.RaidNPCType, Director.CampEvents.MerchantNPCType}) {
        const auto Candidates = Catalog.FindCandidates(Key);
        if (Candidates.IsEmpty()) Catalog.Errors.Add(FString::Printf(TEXT("No named NPC satisfies %s."), *Key.ToString()));
        for (const auto* Npc : Candidates) {
            const auto* Role = Catalog.Find(Npc->Role);
            const bool bMerchant = Key == Director.CampEvents.MerchantNPCType;
            const bool bSuited = Role && (bMerchant ? !Role->IsHostile() && Role->TradeStock.IsValid() : Role->CanFight());
            if (!Npc->Faction.IsValid() || !bSuited) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s needs a faction and a role suited to %s."), *Npc->GetPathName(), *Key.ToString()));
            }
        }
    }
    if (Audit == EAudit::LoadAssets && !Director.EncounterClearObjective.IsNull()) {
        const auto* Objective = Director.EncounterClearObjective.LoadSynchronous();
        if (!Objective || !Objective->TriggerEventTag.IsValid() || Objective->RequiredCount < 1 || !Objective->Rewards.LootReward) {
            Catalog.Errors.Add(TEXT("The encounter clear objective requires an event, a positive count and a loot reward."));
        }
    }
}

void LoadDialogue(FRoleCatalog& Catalog, EAudit Audit, const TSet<FGameplayTag>& Factions) {
    auto Missing = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_NPC_DIALOGUE);
    Catalog.DialogueKeys = Missing.Num();
    bool bHasGreeting = false;
    for (const auto* Asset : LoadDefinitions<UMythicNpcDialogueDefinition>(Audit == EAudit::LoadAssets, Catalog.Errors)) {
        const auto& Line = Asset->Dialogue;
        if (!Missing.RemoveTag(Line.TemplateTag) || Line.DialogueText.IsEmpty()
            || (Line.RequiredRole.IsValid() && !Catalog.Find(Line.RequiredRole))
            || (Line.RequiredFaction.IsValid() && !Factions.Contains(Line.RequiredFaction))
            || Line.MinSeverity > Line.MaxSeverity || Line.Priority < 0 || Line.Priority > 100
            || !(Line.CommentaryMoralThreshold >= 0.f && Line.CommentaryMoralThreshold <= 1.f)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid dialogue or missing role or faction in %s."), *Asset->GetPathName()));
            continue;
        }
        Catalog.Dialogue.Add(Line);
        bHasGreeting |= !Line.bIsCompanionCommentary && !Line.RequiredRole.IsValid() && !Line.RequiredFaction.IsValid()
            && Line.SituationTags.IsEmpty() && Line.MinSeverity == 0 && Line.MaxSeverity == MAX_uint8;
    }
    if (!bHasGreeting) Catalog.Errors.Add(TEXT("No greeting is available to NPCs without a role or faction."));
    for (const auto Tag : Missing) Catalog.Errors.Add(FString::Printf(TEXT("No dialogue defines %s."), *Tag.ToString()));
}

void LoadEncounters(FRoleCatalog& Catalog, EAudit Audit) {
    auto Missing = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_LIVINGWORLD_ENCOUNTER);
    Catalog.EncounterKeys = Missing.Num();
    for (const auto* Asset : LoadDefinitions<UMythicNpcEncounterDefinition>(Audit == EAudit::LoadAssets, Catalog.Errors)) {
        const auto& Row = Asset->Encounter;
        const auto* Role = Catalog.Find(Row.Role);
        const bool bAmbush = Row.Source == EMythicEncounterSource::Ambush;
        const bool bEcology = Row.Source == EMythicEncounterSource::Ecology;
        const bool bValidRole = Row.Role.IsValid() ? Role && !bEcology && Role->IsHostile() == bAmbush
            : bEcology || bAmbush;
        if (!Missing.RemoveTag(Row.EncounterTag) || Row.DisplayName.IsEmpty() || !bValidRole
            || !(Row.BaseProbability > 0.f && Row.BaseProbability <= 1.f) || Row.MaxConcurrentInstances < 1
            || Row.EntityCount < 1 || !FMath::IsFinite(Row.CooldownSeconds) || Row.CooldownSeconds < 0.f
            || !FMath::IsFinite(Row.MaxDurationSeconds) || Row.MaxDurationSeconds <= 0.f) {
            Catalog.Errors.Add(FString::Printf(TEXT("Unreachable or invalid encounter %s for role %s."),
                *Asset->GetPathName(), *Row.Role.ToString()));
            continue;
        }
        Catalog.Encounters.Add(Row);
    }
    for (const auto Tag : Missing) Catalog.Errors.Add(FString::Printf(TEXT("No encounter defines %s."), *Tag.ToString()));
    SortByDrawOrder(Catalog.Encounters, TEXT("encounter"), Catalog.Errors);
}
}

const FRoleCatalog& GetRoles() {
    return UMythicAssetManager::Get().GetNpcRoles();
}

FRoleCatalog LoadRoles(const UMythicFactionDatabaseSettings* Factions, EAudit Audit) {
    TArray<FString> Errors;
    const auto Definitions = LoadDefinitions<UMythicNpcRoleDefinition>(Audit == EAudit::LoadAssets, Errors);
    const auto Named = LoadDefinitions<UNPCDefinition>(Audit == EAudit::LoadAssets, Errors);
    auto Catalog = CompileRoleCatalog(Factions, Definitions, Named, Audit);
    Catalog.Errors.Append(MoveTemp(Errors));
    return Catalog;
}

FRoleCatalog CompileRoleCatalog(const UMythicFactionDatabaseSettings* Factions,
    TConstArrayView<UMythicNpcRoleDefinition*> Definitions, TConstArrayView<UNPCDefinition*> Named, EAudit Audit) {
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

    Catalog.Definitions = Definitions.Num();
    Catalog.Rows.Reserve(Definitions.Num());
    Catalog.ByTag.Reserve(Definitions.Num());
    const auto* RoleKind = GetKinds().RoleKind;
    if (!RoleKind) Catalog.Errors.Add(TEXT("No kind supports scheduled roles."));
    bool bCivilian = false;
    bool bGuard = false;
    for (const auto* Asset : Definitions) {
        const auto Key = Asset->GetPrimaryAssetId();
        const int32 Before = Catalog.Errors.Num();
        Asset->Validate(Catalog.Errors, Audit == EAudit::LoadAssets);
        if (RoleKind && (Asset->Levels.Minimum < RoleKind->Levels.Minimum || Asset->Levels.Maximum > RoleKind->Levels.Maximum)) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s has combat levels outside its kind's range."), *Key.ToString()));
        }
        const auto& Row = Asset->Archetype;
        for (FGameplayTag Faction : Row.RequiredFactionTags) {
            if (!FactionTags.Contains(Faction)) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s requires missing faction %s."), *Key.ToString(), *Faction.ToString()));
            }
        }
        if (Catalog.Errors.Num() != Before) continue;
        if (Catalog.ByTag.Contains(Row.RoleTag)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Multiple definitions for role %s."), *Key.ToString()));
            continue;
        }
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
        Role.Levels = Asset->Levels;
        Role.Responses.Reserve(Asset->Responses.Num());
        for (const auto& Response : Asset->Responses) Role.Responses.Add(Response);
        Role.Anchor = Asset->AnchorPurpose;
        Role.bProtectedResident = Asset->bProtectedResident;
        Role.DutyHours = Asset->DutyHours;
        Role.TradeStock.Reset(Asset->TradeStock.Get());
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
        if (!Role || Role->IsHostile()) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid patrol or traveler role %s in Mythic Population."), *Key.ToString()));
        }
    }
    LoadGroups(Catalog, Audit);
    LoadActivities(Catalog, Audit);
    LoadEncounters(Catalog, Audit);
    LoadDialogue(Catalog, Audit, FactionTags);
    CompileNamed(Catalog, Audit, FactionTags, Named);
    const auto Registered = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_NPC_ROLE);
    Catalog.RoleKeys = Registered.Num();
    for (FGameplayTag Role : Registered) {
        if (!Catalog.ByTag.Contains(Role)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Role key %s has no usable definition."), *Role.ToString()));
        }
    }
    return Catalog;
}

FString FSpawnCatalog::Report() const {
    int32 Reachable = Domestic.Num() + (RoleKind ? 1 : 0);
    for (const auto& Pair : Wild) Reachable += Pair.Value.Num();
    return FString::Printf(TEXT("Spawn catalog: %d/%d reachable kinds, %d presentations, %d Mass providers, %d references, %d/%d kind pairs, %d/%d rules, %d errors."),
        Reachable, SpeciesRows, Presentation.Num(), Providers, References,
        KindRelations.ResolvedPairs(), KindRelations.NumPairs(), KindRelations.UsedRules(), RelationRules, Errors.Num());
}

const FSpawnCatalog& GetKinds() {
    return UMythicAssetManager::Get().GetNpcKinds();
}

UClass* FSpawnCatalog::LoadRoleBody() const {
    UClass* Type = RoleKind ? RoleKind->Profile.EmbodimentClass.LoadSynchronous() : nullptr;
    if (!Type || !Type->IsChildOf<AMythicNPCCharacter>() || Type->HasAnyClassFlags(CLASS_Abstract)) return nullptr;
    const auto* Body = Type->GetDefaultObject<AMythicNPCCharacter>();
    return Body->GetAttackAbility() && Body->AIControllerClass && Body->AIControllerClass->IsChildOf(AMythicNPCAIController::StaticClass()) ? Type : nullptr;
}

FSpawnCatalog LoadKinds(EAudit Audit) {
    TArray<FString> Errors;
    const auto Assets = LoadDefinitions<UMythicNpcKindDefinition>(Audit == EAudit::LoadAssets, Errors);
    auto Catalog = CompileSpawnCatalog(Assets, Audit);
    Catalog.Errors.Append(MoveTemp(Errors));
    return Catalog;
}

FSpawnCatalog CompileSpawnCatalog(TConstArrayView<UMythicNpcKindDefinition*> Definitions, EAudit Audit) {
    FSpawnCatalog Catalog;
    const FGameplayTag RoleKind = UMythicIdentitySettings::Get().RoleKind;
    Catalog.SpeciesRows = Definitions.Num();
    Catalog.Definitions.Reserve(Definitions.Num());
    Catalog.ByTag.Reserve(Definitions.Num());
    for (auto* Asset : Definitions) {
        if (!Asset) {
            Catalog.Errors.Add(TEXT("A kind definition is missing."));
            continue;
        }
        const int32 Before = Catalog.Errors.Num();
        Asset->Validate(RoleKind, Catalog.Errors);
        const auto& Row = Asset->Profile;
        if (Catalog.ByTag.Contains(Row.SpeciesTag) || Catalog.Species.Contains(Row.SpeciesId)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Duplicate kind %s or index %d."), *Row.SpeciesTag.ToString(), Row.SpeciesId));
        }
        if (Catalog.Errors.Num() != Before) continue;
        Catalog.Definitions.Emplace(Asset);
        Catalog.ByTag.Add(Row.SpeciesTag, Asset);
        if (Row.SpeciesTag == RoleKind) {
            Catalog.RoleKind = Asset;
            ++Catalog.References;
            if (Audit == EAudit::LoadAssets && !Catalog.LoadRoleBody()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Role body %s cannot fight."), *Row.EmbodimentClass.ToString()));
            }
            continue;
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
        Catalog.Presentation.Add(Row.SpeciesId, &Asset->Presentation);
        if (!Asset->Presentation.Provider.IsNull()) ++Catalog.Providers;
    }
    if (!Catalog.RoleKind) Catalog.Errors.Add(TEXT("Mythic Identity's role kind has no definition."));
    Catalog.References += Catalog.Providers;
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
        if (Audit != EAudit::LoadAssets) continue;
        const auto& Look = *Catalog.Presentation.FindChecked(Id);
        const auto& Reference = Look.Provider;
        const auto* Provider = Reference.LoadSynchronous();
        const auto& Body = Catalog.ByTag.FindChecked(Kind->SpeciesTag)->Body;
        if (!Provider || Provider->GetSkinnedAsset() != Body.Rig.Get()) {
            Catalog.Errors.Add(FString::Printf(TEXT("Mass provider %s does not match the rig for %s."),
                *Reference.ToString(), *Kind->SpeciesTag.ToString()));
            continue;
        }
        for (const auto& Coat : Look.Variation.Coats) {
            const auto* Variant = Coat.Shape.IsNull() ? Provider : Coat.Shape.LoadSynchronous();
            const auto* Rig = Variant ? Cast<USkeletalMesh>(Variant->GetSkinnedAsset()) : nullptr;
            if (!Rig || !Body.Rig || Rig->GetSkeleton() != Body.Rig->GetSkeleton() || Rig->GetMaterials().Num() != Coat.Materials.Num()
                || Coat.Materials.Contains(nullptr) || Variant->GetSequences().Num() != Provider->GetSequences().Num()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Coat needs a compatible rig, motion and material slots for %s."), *Kind->SpeciesTag.ToString()));
            }
        }
        const auto& Events = UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::SingleMesh);
        const auto& Sequences = Provider->GetSequences();
        if (!Sequences.IsValidIndex(Events.Death.SequenceIndex) || Sequences[Events.Death.SequenceIndex].Sequence.Get() != Body.Death.Get()
            || (Body.Strike && (!Sequences.IsValidIndex(Events.Swing.SequenceIndex) || Sequences[Events.Swing.SequenceIndex].Sequence.Get() != Body.Strike.Get()))) {
            Catalog.Errors.Add(FString::Printf(TEXT("Death or contact clip mismatch for %s."), *Kind->SpeciesTag.ToString()));
        }
    }

    const auto& Decisions = UMythicDecisionSettings::Get();
    TSet<TPair<FGameplayTag, FGameplayTag>> Influences;
    for (const auto& Rule : Decisions.EncounterInfluences) {
        bool bDuplicate = false;
        Influences.Add({Rule.Observer, Rule.Condition}, &bDuplicate);
        const bool bSubject = Rule.Observer.MatchesTag(TAG_NPC_KIND) || Rule.Observer.MatchesTag(TAG_NPC_TRAIT)
            || Rule.Observer.MatchesTag(TAG_NPC_ROLE);
        const bool bCondition = !Rule.Condition.IsValid() || Rule.Condition.MatchesTag(Environment_Time)
            || Rule.Condition.MatchesTag(Environment_Season) || Rule.Condition.MatchesTag(Environment_Weather);
        if (bDuplicate || !bSubject || !bCondition || !FMath::IsFinite(Rule.Appetite) || Rule.Appetite < 0.f
            || !FMath::IsFinite(Rule.Caution) || Rule.Caution < 0.f || !FMath::IsWithinInclusive(Rule.Care, 0.f, 1.f)
            || !FMath::IsWithinInclusive(Rule.Standing, 0.f, 1.f) || !FMath::IsWithinInclusive(Rule.FireRisk, 0.f, 1.f)
            || (Rule.FireRisk > 0.f && Decisions.FireSignals.IsEmpty())) {
            Catalog.Errors.Add(FString::Printf(TEXT("Check Decision encounter influence %s in %s, including duplicates and fire signals."),
                *Rule.Observer.ToString(), *Rule.Condition.ToString()));
        }
    }
    const auto& Law = UMythicRelationsAndLawSettings::Get();
    for (uint8 i = 0; i < static_cast<uint8>(EMythicSocialRelation::COUNT); ++i) {
        const auto Relation = static_cast<EMythicSocialRelation>(i);
        const auto* Weight = Law.SocialRegard.Find(Relation);
        if (!Weight || !FMath::IsWithinInclusive(*Weight, -1.f, 1.f)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Choose Social Regard from -1 to 1 for %s."), *UEnum::GetValueAsString(Relation)));
        }
    }
    const auto& Rules = Law.KindRules;
    Catalog.RelationRules = Rules.Num();
    Catalog.References += Rules.Num() * 2;
    for (const auto& Hunt : UMythicDirectorSettings::Get().ApexHunts.Species) {
        if (!Hunt.Kind.IsValid()) continue;
        const auto* Id = Catalog.SpeciesIds.Find(Hunt.Kind);
        const auto* Target = Id ? Catalog.Species.FindRef(*Id) : nullptr;
        if (!Target || Target->Habitat != EMythicCreatureHabitat::Wild || !Catalog.Presentation.Contains(*Id)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Apex kind %s needs a wild population and a body."), *Hunt.Kind.ToString()));
        }
    }
    Catalog.KindRelations.Compile(Catalog.SpeciesIds, RoleKind, Rules, Catalog.Errors);
    const auto ById = [](const FMythicCreatureSpeciesRow& A, const FMythicCreatureSpeciesRow& B) {
        return A.SpeciesId < B.SpeciesId;
    };
    Catalog.Domestic.Sort(ById);
    for (auto& Pair : Catalog.Wild) Pair.Value.Sort(ById);
    return Catalog;
}
}

FPrimaryAssetId UNPCDefinition::GetPrimaryAssetId() const {
    return NPCType.IsValid() ? FPrimaryAssetId(PrimaryAssetType, NPCType.GetTagName()) : FPrimaryAssetId();
}

FPrimaryAssetId UMythicNpcDialogueDefinition::GetPrimaryAssetId() const {
    return Dialogue.TemplateTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Dialogue.TemplateTag.GetTagName()) : FPrimaryAssetId();
}

#if WITH_EDITOR
namespace {
DEFINE_LOG_CATEGORY_STATIC(LogMythicSpawnValidation, Log, All);

EDataValidationResult ValidateSpawnDefinition(const UPrimaryDataAsset& Asset, FDataValidationContext& Context,
    EDataValidationResult Base) {
    using namespace MythicPedFactory;
    // Saving one definition can orphan another, and the runtime cache may predate this edit.
    TArray<FString> Errors;
    if (Asset.IsA<UMythicNpcKindDefinition>()) {
        Errors = LoadKinds(EAudit::LoadAssets).Errors;
    } else {
        const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
        Errors = LoadRoles(Factions, EAudit::LoadAssets).Errors;
    }
    const auto* Manager = UAssetManager::GetIfInitialized();
    const auto Key = Asset.GetPrimaryAssetId();
    if (!Manager || !Key.IsValid() || Manager->GetPrimaryAssetPath(Key) != FSoftObjectPath(&Asset)) {
        Errors.Add(TEXT("The primary key must resolve to this definition."));
    }
    for (const auto& Error : Errors) Context.AddError(FText::FromString(Error));
    if (!Errors.IsEmpty() || Base == EDataValidationResult::Invalid) return EDataValidationResult::Invalid;
    if (IsRunningCommandlet()) {
        UE_LOG(LogMythicSpawnValidation, Display, TEXT("Validated spawn definition %s"), *Key.ToString());
    }
    return EDataValidationResult::Valid;
}
}

EDataValidationResult UNPCDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcKindDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcRoleDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcGroupDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcDialogueDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcActivityDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}

EDataValidationResult UMythicNpcEncounterDefinition::IsDataValid(FDataValidationContext& Context) const {
    return ValidateSpawnDefinition(*this, Context, Super::IsDataValid(Context));
}
#endif
