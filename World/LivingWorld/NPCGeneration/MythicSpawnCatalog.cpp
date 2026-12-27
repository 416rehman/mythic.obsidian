#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "System/MythicAssetManager.h"

#include "AI/MythicTags_AI.h"
#include "GAS/MythicCombatComponent.h"
#include "Knowledge/MythicBestiaryEntry.h"
#include "Knowledge/MythicCodexRegistry.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Knowledge/MythicTags_Knowledge.h"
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
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"

const FPrimaryAssetType UMythicNpcDialogueDefinition::PrimaryAssetType(TEXT("MythicNpcDialogue"));

namespace MythicNpcSpawner {
const FMythicNpcAssignment* FRoleCatalog::FindAssignment(FGameplayTag Key) const {
    if (!Key.IsValid()) return nullptr;
    const auto Matching = FindCandidates(Key);
    if (Matching.Num() != 1) return nullptr;
    const auto& Row = Assignments[Matching[0]];
    return Row.Assignment == Key ? &Row : nullptr;
}

FString FRoleCatalog::Report() const {
    return FString::Printf(TEXT("Role catalog: %d/%d registered roles, %d definitions, %d/%d groups, ")
        TEXT("%d/%d activities, %d/%d encounters, %d/%d lines, %d/%d assignments, %d possessions, %d distinct items, %d errors."),
        ByTag.Num(), RoleKeys, Definitions, Groups.Num(), GroupDefinitions,
        Activities.Num(), ActivityKeys, Encounters.Num(), EncounterKeys, Dialogue.Num(), DialogueKeys,
        Assignments.Num(), AssignmentKeys, Possessions, ItemAssets.Num(), Errors.Num());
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

void CompileAssignments(FRoleCatalog& Catalog, const UMythicNpcKindDefinition& Kind,
    EAudit Audit, const TSet<FGameplayTag>& Factions) {
    Catalog.Assignments = Kind.Assignments;
    Catalog.Assignments.Sort([](const FMythicNpcAssignment& A, const FMythicNpcAssignment& B) {
        return A.Assignment.GetTagName().LexicalLess(B.Assignment.GetTagName());
    });
    const auto& Body = Kind.Body;
    Catalog.GuardSearchRadius = Body.Sight;
    Catalog.FarthestSight = Body.Sight;
    Catalog.BestHearing = Body.Senses.Hearing;
    auto& Tags = UGameplayTagsManager::Get();
    FGameplayTagContainer Missing;
    for (const auto Key : Tags.RequestGameplayTagChildren(TAG_NPC_ASSIGNMENT)) {
        if (Tags.RequestGameplayTagChildren(Key).IsEmpty()) Missing.AddTag(Key);
    }
    Catalog.AssignmentKeys = Missing.Num();
    for (int32 Index = 0; Index < Catalog.Assignments.Num(); ++Index) {
        auto& Row = Catalog.Assignments[Index];
        if (!Row.Tier.IsValid()) Row.Tier = Body.Tier;
        if (!Row.bPracticeTarget && !Row.Bestiary.IsValid()) Row.Bestiary = Body.Bestiary;
        if (Row.SightRadius == 0.f && Row.LoseSightRadius == 0.f) {
            Row.SightRadius = Body.Sight;
            Row.LoseSightRadius = Body.LoseSight;
        }
        Row.Senses.FillFrom(Body.Senses);
        Row.Senses.Hearing *= Body.Senses.Hearing;
        if (!Row.Senses.IsValid()) {
            Catalog.Errors.Add(FString::Printf(TEXT("The senses of %s need curves between 0 and 1 and a Hearing of zero or more."), *Row.Assignment.ToString()));
        }
        Catalog.FarthestSight = FMath::Max(Catalog.FarthestSight, Row.SightRadius);
        Catalog.BestHearing = FMath::Max(Catalog.BestHearing, Row.Senses.Hearing);
        const auto* Role = Catalog.Find(Row.Role);
        if (!Missing.RemoveTag(Row.Assignment) || !Role || Row.Name.IsEmpty()
            || (Row.bPracticeTarget && (Role->CanFight() || Row.Faction.IsValid()))
            || (!Row.bPracticeTarget && !Factions.Contains(Row.Faction))
            || (!Role->Archetype.RequiredFactionTags.IsEmpty() && !Role->Archetype.RequiredFactionTags.HasTagExact(Row.Faction))
            || Row.PublicIdentityDefinition.IsNull()) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s needs a unique assignment, name, role, compatible faction and public identity."),
                *Row.Assignment.ToString()));
            continue;
        }
        const bool bValidPage = Row.bPracticeTarget ? !Row.Bestiary.IsValid()
            : Row.Bestiary != CODEX_BESTIARY_ROOT && Row.Bestiary.MatchesTag(CODEX_BESTIARY_ROOT);
        if (GetAITierInt(Row.Tier) < 0 || !bValidPage) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid combat tier or bestiary page on %s."), *Row.Assignment.ToString()));
        }
        for (const auto Trait : Row.Traits) {
            if (!FMythicNpcAssignment::IsAdditionalTrait(Trait)
                || (Row.bPracticeTarget && (Trait.MatchesTag(TAG_NPC_WITNESS) || Trait.MatchesTag(TAG_NPC_HUNTABLE)))) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s cannot add trait %s."), *Row.Assignment.ToString(), *Trait.ToString()));
            }
        }
        for (const auto& [Stat, Xp] : Row.Proficiencies) {
            if (!UProficiencyDefinition::FindByProgressAttribute(Stat) || !FMath::IsFinite(Xp) || Xp < 0.f) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s on %s must be a proficiency's progress stat with XP of zero or more."),
                    *Stat.ToString(), *Row.Assignment.ToString()));
            }
        }
        for (const auto& Tie : Row.Ties) {
            const auto* Other = Catalog.Assignments.FindByPredicate([&Tie](const auto& Job) { return Job.Assignment == Tie.Person; });
            if (!Other || Other == &Row || Row.bPracticeTarget || Other->bPracticeTarget) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s has a tie to %s. Choose the assignment of another living person."),
                    *Row.Assignment.ToString(), Tie.Person.IsValid() ? *Tie.Person.ToString() : TEXT("nobody")));
            }
            if (!(Tie.Strength > 0.f && Tie.Strength <= 1.f)) {
                Catalog.Errors.Add(FString::Printf(TEXT("The tie from %s to %s needs a strength above 0 and up to 1."),
                    *Row.Assignment.ToString(), *Tie.Person.ToString()));
            }
        }
        if (!(Row.SightRadius >= 0.f && Row.LoseSightRadius >= Row.SightRadius) || !FMath::IsFinite(Row.LoseSightRadius)
            || !FMath::IsWithinInclusive(Row.PeripheralVisionAngleDegrees, 0.f, 180.f)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid sight distances or angle on %s."), *Row.Assignment.ToString()));
        }
        const auto CheckBias = [&](const TMap<FGameplayTag, float>& Values, bool bFraction) {
            for (const auto& [Faction, Value] : Values) {
                if (!Factions.Contains(Faction) || !FMath::IsFinite(Value) || (bFraction && !FMath::IsWithinInclusive(Value, 0.f, 1.f))) {
                    Catalog.Errors.Add(FString::Printf(TEXT("Invalid preference for %s on %s."),
                        *Faction.ToString(), *Row.Assignment.ToString()));
                }
            }
        };
        CheckBias(Row.AffiliationOverrides, false);
        CheckBias(Row.FlightOrFightOverrides, true);
        if (Row.bPracticeTarget && (!Row.ReadAction || !Row.ReadAction->ActionTag.IsValid() || Row.PracticeInstructions.IsEmpty())) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s needs a Read action and practice instructions."), *Row.Assignment.ToString()));
        }
        if (Audit == EAudit::LoadAssets) {
            const auto* Public = Row.PublicIdentityDefinition.LoadSynchronous();
            if (!Public || (Row.bPracticeTarget && !Public->StationaryMesh)
                || UAssetManager::Get().GetPrimaryAssetPath(Public->GetPrimaryAssetId()) != Row.PublicIdentityDefinition.ToSoftObjectPath()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Missing public identity on %s."), *Row.Assignment.ToString()));
            }
        }
        if (Role->IsMilitary()) Catalog.GuardSearchRadius = FMath::Max(Catalog.GuardSearchRadius, Row.SightRadius);
        if (!Row.bPracticeTarget) Row.Traits.AppendTags(Kind.Traits);
        Row.Traits.AddTag(Row.Assignment);
        for (auto Key = Row.Assignment; Key.MatchesTag(TAG_NPC_ASSIGNMENT); Key = Key.RequestDirectParent()) {
            Catalog.Candidates.FindOrAdd(Key).Add(Index);
        }
    }
    for (const auto Key : Missing) Catalog.Errors.Add(FString::Printf(TEXT("No assignment defines %s."), *Key.ToString()));
}

void ValidateDispatches(FRoleCatalog& Catalog, EAudit Audit) {
    const auto& Director = UMythicDirectorSettings::Get();
    const auto Check = [&](FGameplayTag Key, bool bMerchant) {
        const auto Candidates = Catalog.FindCandidates(Key);
        if (Candidates.IsEmpty()) Catalog.Errors.Add(FString::Printf(TEXT("No assignment satisfies %s."), *Key.ToString()));
        for (const auto Index : Candidates) {
            const auto& Row = Catalog.Assignments[Index];
            const auto* Role = Catalog.Find(Row.Role);
            if (!Row.Faction.IsValid() || (bMerchant ? Role->IsHostile() || !Role->TradeStock.IsValid() : !Role->CanFight())) {
                Catalog.Errors.Add(FString::Printf(TEXT("%s needs a faction and a role suited to %s."),
                    *Row.Assignment.ToString(), *Key.ToString()));
            }
        }
    };
    for (const auto Key : {Director.BountyHunters.HunterAssignment, Director.Avengers.AvengerAssignment,
         Director.CampEvents.AmbushAssignment, Director.FarmRaids.RaidAssignment}) {
        Check(Key, false);
    }
    Check(Director.CampEvents.MerchantAssignment, true);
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
            && Line.Remembers.IsEmpty() && !Line.bAboutListener && Line.MinSeverity == 0 && Line.MaxSeverity == MAX_uint8;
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
            || Row.FromBounty < 0 || Row.EntityCount > MAX_int32 - static_cast<int32>(EMythicDangerTier::Extreme)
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

FRoleCatalog LoadRoles(const UMythicFactionDatabaseSettings* Factions, const UMythicNpcKindDefinition* RoleKind, EAudit Audit) {
    TArray<FString> Errors;
    const auto Definitions = LoadDefinitions<UMythicNpcRoleDefinition>(Audit == EAudit::LoadAssets, Errors);
    auto Catalog = CompileRoleCatalog(Factions, Definitions, RoleKind, Audit);
    Catalog.Errors.Append(MoveTemp(Errors));
    return Catalog;
}

FRoleCatalog CompileRoleCatalog(const UMythicFactionDatabaseSettings* Factions,
    TConstArrayView<UMythicNpcRoleDefinition*> Definitions, const UMythicNpcKindDefinition* RoleKind, EAudit Audit) {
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
    if (!RoleKind || RoleKind->Profile.KindTag != Catalog.Kind) {
        Catalog.Errors.Add(TEXT("No matching kind supports scheduled roles."));
        return Catalog;
    }
    bool bCivilian = false;
    bool bGuard = false;
    for (const auto* Asset : Definitions) {
        const auto Key = Asset->GetPrimaryAssetId();
        const int32 Before = Catalog.Errors.Num();
        Asset->Validate(Catalog.Errors, Audit == EAudit::LoadAssets);
        if (Asset->Levels.Minimum < RoleKind->Levels.Minimum || Asset->Levels.Maximum > RoleKind->Levels.Maximum) {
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
        Role.Ties = Asset->Ties;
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
    CompileAssignments(Catalog, *RoleKind, Audit, FactionTags);
    ValidateDispatches(Catalog, Audit);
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
        Reachable, AuthoredKinds, Definitions.Num() - int32(RoleKind != nullptr), Providers, References,
        KindRelations.ResolvedPairs(), KindRelations.NumPairs(), KindRelations.UsedRules(), RelationRules, Errors.Num());
}

const FSpawnCatalog& GetKinds() {
    return UMythicAssetManager::Get().GetNpcKinds();
}

static void ValidateBestiary(FSpawnCatalog& Catalog) {
    const auto* Library = GetDefault<UMythicKnowledgeSettings>()->DefaultCodexLibrary.LoadSynchronous();
    if (!Library) {
        Catalog.Errors.Add(TEXT("Select a codex library in Mythic Knowledge."));
        return;
    }

    TSet<FGameplayTag> Required;
    for (const auto& Definition : Catalog.Definitions) {
        Required.Add(Definition->Body.Bestiary);
        for (const auto& Assignment : Definition->Assignments) {
            if (Assignment.Bestiary.IsValid()) Required.Add(Assignment.Bestiary);
        }
    }
    Catalog.References += Required.Num();
    for (const UMythicBestiaryEntry* Page : Library->BestiaryEntries) {
        if (!Page || !Required.Remove(Page->CodexKey) || Page->DisplayName.IsEmpty()
            || Page->KillThresholdBasic < 1 || Page->KillThresholdFull < Page->KillThresholdBasic || !Page->MasteryTag().IsValid()) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s needs a unique, reachable page, display name, ordered thresholds and mastery tag."),
                *GetNameSafe(Page)));
        }
    }
    for (const auto Key : Required) Catalog.Errors.Add(FString::Printf(TEXT("Missing bestiary page for %s."), *Key.ToString()));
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
    Catalog.AuthoredKinds = Definitions.Num();
    TMap<FGameplayTag, UMythicNpcKindDefinition*> ByTag;
    ByTag.Reserve(Definitions.Num());
    for (auto* Asset : Definitions) {
        if (!Asset) {
            Catalog.Errors.Add(TEXT("A kind definition is missing."));
            continue;
        }
        const int32 Before = Catalog.Errors.Num();
        Asset->Validate(RoleKind, Catalog.Errors);
        const auto& Row = Asset->Profile;
        if (Catalog.Errors.Num() != Before) continue;
        if (ByTag.Contains(Row.KindTag)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Duplicate kind %s."), *Row.KindTag.ToString()));
            continue;
        }
        ByTag.Add(Row.KindTag, Asset);
    }
    const auto& Law = UMythicRelationsAndLawSettings::Get();
    const auto& Rules = Law.KindRules;
    Catalog.RelationRules = Rules.Num();
    Catalog.References += Rules.Num() * 2;
    TArray<FGameplayTag> Tags;
    ByTag.GenerateKeyArray(Tags);
    Catalog.KindRelations.Compile(Tags, Rules, Catalog.Errors);
    Catalog.Definitions.Reserve(ByTag.Num());
    for (const auto Tag : Catalog.KindRelations.GetTags()) {
        auto* Asset = ByTag.FindChecked(Tag);
        Catalog.Definitions.Emplace(Asset);
        const auto& Row = Asset->Profile;
        if (Row.KindTag == RoleKind) {
            Catalog.RoleKind = Asset;
            continue;
        }
        if (Row.Habitat == EMythicNpcHabitat::Domestic && Row.StockPerAnchor > 0) {
            Catalog.Domestic.Add(&Row);
        } else if (Row.Habitat == EMythicNpcHabitat::Wild && Row.Biome < EMythicBiome::COUNT
            && FMath::IsFinite(Row.SpawnWeight) && Row.SpawnWeight > 0.f) {
            Catalog.Wild.FindOrAdd(Row.Biome).Add(&Row);
        } else {
            Catalog.Errors.Add(FString::Printf(TEXT("No ecology or livestock spawn can select %s."), *Row.KindTag.ToString()));
        }
        if (!FMath::IsFinite(Row.BaseAggression) || Row.BaseAggression < 0.f || Row.BaseAggression > 1.f
            || (Row.bFormsPacks && (!Row.MinPackSize || Row.MaxPackSize < Row.MinPackSize))) {
            Catalog.Errors.Add(FString::Printf(TEXT("Invalid spawn tuning for %s."), *Row.KindTag.ToString()));
        }
        if (!Asset->Presentation.Provider.IsNull()) ++Catalog.Providers;
    }
    if (!Catalog.RoleKind) Catalog.Errors.Add(TEXT("Mythic Identity's role kind has no definition."));
    Catalog.References += Catalog.Providers;
    if (Audit == EAudit::LoadAssets) ValidateBestiary(Catalog);
    for (const auto& Definition : Catalog.Definitions) {
        if (Definition.Get() == Catalog.RoleKind) continue;
        const auto* Kind = &Definition->Profile;
        if (!Kind->PublicIdentityDefinition.IsNull()) {
            ++Catalog.References;
            if (Audit == EAudit::LoadAssets) {
                const auto* Public = Kind->PublicIdentityDefinition.LoadSynchronous();
                if (!Public || !Kind->KindTag.MatchesTag(Public->PublicArchetypeTag) || !Public->GetPrimaryAssetId().IsValid()
                    || UAssetManager::Get().GetPrimaryAssetPath(Public->GetPrimaryAssetId()) != Kind->PublicIdentityDefinition.ToSoftObjectPath()) {
                    Catalog.Errors.Add(FString::Printf(TEXT("%s references an unresolved public identity %s."),
                        *Kind->KindTag.ToString(), *Kind->PublicIdentityDefinition.ToString()));
                }
            }
        }
        if (Audit != EAudit::LoadAssets) continue;
        const auto& Look = Definition->Presentation;
        const auto& Reference = Look.Provider;
        const auto* Provider = Reference.LoadSynchronous();
        const auto& Body = Definition->Body;
        if (!Provider || Provider->GetSkinnedAsset() != Body.Rig.Get()) {
            Catalog.Errors.Add(FString::Printf(TEXT("Mass provider %s does not match the rig for %s."),
                *Reference.ToString(), *Kind->KindTag.ToString()));
            continue;
        }
        for (const auto& Coat : Look.Variation.Coats) {
            const auto* Variant = Coat.Shape.IsNull() ? Provider : Coat.Shape.LoadSynchronous();
            const auto* Rig = Variant ? Cast<USkeletalMesh>(Variant->GetSkinnedAsset()) : nullptr;
            if (!Rig || !Body.Rig || Rig->GetSkeleton() != Body.Rig->GetSkeleton() || Rig->GetMaterials().Num() != Coat.Materials.Num()
                || Coat.Materials.Contains(nullptr) || Variant->GetSequences().Num() != Provider->GetSequences().Num()) {
                Catalog.Errors.Add(FString::Printf(TEXT("Coat needs a compatible rig, motion and material slots for %s."), *Kind->KindTag.ToString()));
            }
        }
        const auto& Events = UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::SingleMesh);
        const auto& Sequences = Provider->GetSequences();
        if (!Sequences.IsValidIndex(Events.Death.SequenceIndex) || Sequences[Events.Death.SequenceIndex].Sequence.Get() != Body.Death.Get()
            || (Body.Strike && (!Sequences.IsValidIndex(Events.Swing.SequenceIndex) || Sequences[Events.Swing.SequenceIndex].Sequence.Get() != Body.Strike.Get()))) {
            Catalog.Errors.Add(FString::Printf(TEXT("Death or contact clip mismatch for %s."), *Kind->KindTag.ToString()));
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
            || !FMath::IsWithinInclusive(Rule.HuntWhenFed, 0.f, 1.f)
            || !FMath::IsWithinInclusive(Rule.Standing, 0.f, 1.f) || !FMath::IsWithinInclusive(Rule.FireRisk, 0.f, 1.f)
            || (Rule.FireRisk > 0.f && Decisions.FireSignals.IsEmpty())) {
            Catalog.Errors.Add(FString::Printf(TEXT("Check Decision encounter influence %s in %s, including duplicates and fire signals."),
                *Rule.Observer.ToString(), *Rule.Condition.ToString()));
        }
    }
    for (uint8 i = 0; i < static_cast<uint8>(EMythicSocialRelation::COUNT); ++i) {
        const auto Relation = static_cast<EMythicSocialRelation>(i);
        const auto* Weight = Law.SocialRegard.Find(Relation);
        if (!Weight || !FMath::IsWithinInclusive(*Weight, -1.f, 1.f)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Choose Social Regard from -1 to 1 for %s."), *UEnum::GetValueAsString(Relation)));
        }
    }
    for (const auto& Hunt : UMythicDirectorSettings::Get().ApexHunts.Targets) {
        if (!Hunt.Kind.IsValid()) continue;
        const auto* Target = Catalog.Find(Hunt.Kind);
        if (!Target || Target->Profile.Habitat != EMythicNpcHabitat::Wild || Target->Presentation.Provider.IsNull()) {
            Catalog.Errors.Add(FString::Printf(TEXT("Apex kind %s needs a wild population and a body."), *Hunt.Kind.ToString()));
        }
    }
    return Catalog;
}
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
    using namespace MythicNpcSpawner;
    // Saving one definition can orphan another, and the runtime cache may predate this edit.
    auto Kinds = LoadKinds(EAudit::LoadAssets);
    auto& Errors = Kinds.Errors;
    if (!Asset.IsA<UMythicNpcKindDefinition>() || Kinds.RoleKind == &Asset) {
        const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
        Errors.Append(LoadRoles(Factions, Kinds.RoleKind, EAudit::LoadAssets).Errors);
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
