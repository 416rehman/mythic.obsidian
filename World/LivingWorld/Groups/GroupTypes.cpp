#include "World/LivingWorld/Groups/GroupTypes.h"

#include "World/LivingWorld/NPCGeneration/MythicNpcCatalog.h"
#include "Engine/AssetManager.h"
#include "GameplayTagsManager.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"


const FPrimaryAssetType UMythicNpcGroupDefinition::PrimaryAssetType(TEXT("MythicNpcGroup"));

FPrimaryAssetId UMythicNpcGroupDefinition::GetPrimaryAssetId() const {
    return Group.GroupTag.IsValid() ? FPrimaryAssetId(PrimaryAssetType, Group.GroupTag.GetTagName()) : FPrimaryAssetId();
}

void FMythicGroupTemplate::Validate(const MythicNpcSpawner::FRoleCatalog& Catalog, TArray<FString>& Errors) const {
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
    if (Minimum < 2) Reject(TEXT("A group needs at least two members."));
    if (Maximum > MAX_int32) Reject(TEXT("The combined member counts exceed the Mass batch index range."));
}

void MythicNpcSpawner::LoadGroups(FRoleCatalog& Catalog, EAudit Audit) {
    const auto Groups = LoadDefinitions<UMythicNpcGroupDefinition>(Audit == EAudit::LoadAssets, Catalog.Errors);
    Catalog.GroupDefinitions = Groups.Num();
    Catalog.Groups.Reset(Groups.Num());
    auto Missing = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_NPC_GROUP);
    for (const auto* Asset : Groups) {
        const auto Key = Asset->GetPrimaryAssetId();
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

}
