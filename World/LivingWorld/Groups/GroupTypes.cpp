#include "World/LivingWorld/Groups/GroupTypes.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/AssetManager.h"
#include "GameplayTagsManager.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#endif

const FPrimaryAssetType UMythicNpcGroupDefinition::PrimaryAssetType(TEXT("MythicNpcGroup"));

FPrimaryAssetId UMythicNpcGroupDefinition::GetPrimaryAssetId() const {
    return Group.GroupTag.IsValid() ? FPrimaryAssetId(PrimaryAssetType, Group.GroupTag.GetTagName()) : FPrimaryAssetId();
}

void FMythicGroupTemplate::Validate(const MythicPedFactory::FRoleCatalog& Catalog, TArray<FString>& Errors) const {
    auto Reject = [&](const FString& Reason) {
        Errors.Add(FString::Printf(TEXT("%s: %s"), *GroupTag.ToString(), *Reason));
    };
    if (!GroupTag.MatchesTag(TAG_NPC_GROUP) || GroupTag == TAG_NPC_GROUP || DisplayName.IsEmptyOrWhitespace()) {
        Reject(TEXT("Choose a registered NPC.Group child tag and a display name."));
    }
    if (DrawOrder < 0 || !FMath::IsFinite(RelativeWeight) || RelativeWeight <= 0.f) {
        Reject(TEXT("The draw order must be nonnegative and the selection weight finite and positive."));
    }
    if (IntraRelation >= EMythicSocialRelation::COUNT || !FMath::IsWithinInclusive(IntraEdgeStrength, 0.f, 1.f)) {
        Reject(TEXT("Choose a social relation and a strength from zero to one."));
    }
    if (!FMath::IsWithinInclusive(MinFactionMilitaryStrength, 0.f, 1.f) || MinFactionPopulation < 0
        || !FMath::IsFinite(MinReserveWealth) || MinReserveWealth < 0.f) {
        Reject(TEXT("Military strength must be between zero and one. Population and wealth cannot be negative."));
    }
    TSet<EMythicSettlementEconomy> Economies;
    for (const auto Economy : AllowedEconomies) {
        if (Economy >= EMythicSettlementEconomy::COUNT || Economies.Contains(Economy)) {
            Reject(TEXT("Choose each allowed settlement economy at most once."));
            break;
        }
        Economies.Add(Economy);
    }

    int32 Leaders = 0;
    int64 Minimum = 0;
    int64 Maximum = 0;
    for (const auto& Member : Members) {
        const auto* Role = Catalog.Find(Member.RoleTag);
        if (!Role || Role->Anchor == EMythicSpawnPointPurpose::Enemy) {
            Reject(FString::Printf(TEXT("Missing or hostile member role %s."), *Member.RoleTag.ToString()));
        }
        if (Member.MinCount < 1 || Member.MaxCount < Member.MinCount) {
            Reject(FString::Printf(TEXT("%s needs a positive minimum and a maximum at least that large."), *Member.RoleTag.ToString()));
        }
        Leaders += Member.bIsLeader;
        Minimum += Member.MinCount;
        Maximum += Member.MaxCount;
    }
    if (Leaders != 1) Reject(TEXT("Mark exactly one member slot as the leader."));
    if (Minimum < 2 || Maximum > MaxGroupMembers) {
        Reject(FString::Printf(TEXT("A group must have between two and %d members."), MaxGroupMembers));
    }
}

void MythicPedFactory::LoadGroups(FRoleCatalog& Catalog, EAudit Audit) {
    auto& Manager = UAssetManager::Get();
    const auto& Type = UMythicNpcGroupDefinition::PrimaryAssetType;
    TArray<FPrimaryAssetId> Keys;
    Manager.GetPrimaryAssetIdList(Type, Keys);
    Catalog.GroupDefinitions = Keys.Num();
    Catalog.Groups.Reset(Keys.Num());
    auto Missing = UGameplayTagsManager::Get().RequestGameplayTagChildrenInDictionary(TAG_NPC_GROUP);
    for (const auto& Key : Keys) {
        const auto Path = Manager.GetPrimaryAssetPath(Key);
        const auto* Asset = Cast<UMythicNpcGroupDefinition>(Path.TryLoad());
        if (!Asset || Asset->GetPrimaryAssetId() != Key || FSoftObjectPath(Asset) != Path) {
            Catalog.Errors.Add(FString::Printf(TEXT("%s has no matching group at %s."), *Key.ToString(), *Path.ToString()));
            continue;
        }
        const int32 Before = Catalog.Errors.Num();
        Asset->Group.Validate(Catalog, Catalog.Errors);
        if (Catalog.Errors.Num() != Before) continue;
        if (!Missing.RemoveTag(Asset->Group.GroupTag)) {
            Catalog.Errors.Add(FString::Printf(TEXT("Duplicate or unregistered group %s."), *Key.ToString()));
            continue;
        }
        auto& Group = Catalog.Groups.Add_GetRef(Asset->Group);
        Group.Members.StableSort([](const auto& A, const auto& B) { return A.bIsLeader && !B.bIsLeader; });
    }
    for (const auto& Tag : Missing) {
        Catalog.Errors.Add(FString::Printf(TEXT("Group key %s has no usable definition."), *Tag.ToString()));
    }
    if (Catalog.Groups.IsEmpty()) Catalog.Errors.Add(TEXT("No settlement group can spawn."));

    // The draw and member counts both depend on the index. Registry order can differ after cooking.
    Catalog.Groups.Sort([](const auto& A, const auto& B) {
        return A.DrawOrder != B.DrawOrder ? A.DrawOrder < B.DrawOrder : A.GroupTag.GetTagName().LexicalLess(B.GroupTag.GetTagName());
    });
    if (Audit == EAudit::LoadAssets) {
        TArray<FAssetData> Authored;
        auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Registry.GetAssetsByClass(UMythicNpcGroupDefinition::StaticClass()->GetClassPathName(), Authored, true);
        for (const auto& Data : Authored) {
            const auto Path = Data.GetSoftObjectPath();
            const auto Key = Manager.GetPrimaryAssetIdForPath(Path);
            if (Key.PrimaryAssetType != Type || Manager.GetPrimaryAssetPath(Key) != Path) {
                Catalog.Errors.Add(FString::Printf(TEXT("Unreachable or duplicate group asset %s."), *Path.ToString()));
            }
        }
        if (Authored.Num() != Keys.Num()) Catalog.Errors.Add(TEXT("Registered and authored group counts differ."));
        Catalog.GroupDefinitions = Authored.Num();
    }
}

#if WITH_EDITOR
EDataValidationResult UMythicNpcGroupDefinition::IsDataValid(FDataValidationContext& Context) const {
    const auto Result = Super::IsDataValid(Context);
    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    const auto Catalog = MythicPedFactory::LoadRoles(Factions, MythicPedFactory::EAudit::References);
    TArray<FString> Errors;
    Group.Validate(Catalog, Errors);
    const auto* Manager = UAssetManager::GetIfInitialized();
    if (!Manager || Manager->GetPrimaryAssetPath(GetPrimaryAssetId()) != FSoftObjectPath(this)) {
        Errors.Add(TEXT("This group must be the unique primary asset registered for its tag."));
    }
    for (const auto& Error : Errors) Context.AddError(FText::FromString(Error));
    return Errors.IsEmpty() && Result != EDataValidationResult::Invalid
        ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
#endif
