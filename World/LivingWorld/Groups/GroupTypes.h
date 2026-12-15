#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Engine/DataAsset.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "GroupTypes.generated.h"

static constexpr int32 MaxGroupMembers = 6;

namespace MythicPedFactory {
    struct FRoleCatalog;
    enum class EAudit : uint8;
    void LoadGroups(FRoleCatalog& Catalog, EAudit Audit);
}

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicGroupMemberSpec {
    GENERATED_BODY()

    /** A civilian or guard role in the Identity catalog. Hostile roles cannot join a settlement group. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (Categories = "NPC.Role"))
    FGameplayTag RoleTag;

    /** Minimum members of this role (inclusive). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (ClampMin = "1"))
    int32 MinCount = 1;

    /** Maximum members of this role (inclusive). The rolled count is clamped to the template's remaining headroom. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (ClampMin = "1"))
    int32 MaxCount = 1;

    /** The first NPC in this slot leads the group. Social ties point to that NPC. Mark exactly one slot. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group")
    bool bIsLeader = false;
};


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicGroupTemplate {
    GENERATED_BODY()

    /** Unique group key for the primary asset and every member's activity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (Categories = "NPC.Group"))
    FGameplayTag GroupTag;

    /** Human-readable label (debug/UI only). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group")
    FText DisplayName;

    /** Member slots in spawn order. The leader slot always comes first when the catalog loads. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group")
    TArray<FMythicGroupMemberSpec> Members;

    /** The social relation written between members at spawn (guard→noble = Subordinate, merchant↔porter = Associate,
     *  friends = Friend). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group")
    EMythicSocialRelation IntraRelation = EMythicSocialRelation::Friend;

    /** Initial strength of each intra-group social edge [0,1]. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float IntraEdgeStrength = 0.0f;

    /** Minimum governing-faction MilitaryStrength [0,1] to field this group (e.g. a retinue needs a strong faction). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group|Requirements", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinFactionMilitaryStrength = 0.0f;

    /** Minimum governing-faction Population to field this group. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group|Requirements", meta = (ClampMin = "0"))
    int32 MinFactionPopulation = 0;

    /** Minimum governing-faction Reserves.Wealth to field this group (a noble retinue needs a wealthy faction). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group|Requirements")
    float MinReserveWealth = 0.0f;

    /** Economies this group may appear in (resolved settlement economy). Empty = any economy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group|Requirements")
    TArray<EMythicSettlementEconomy> AllowedEconomies;

    /** Positive weight among eligible groups. Raising it makes this group more frequent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (ClampMin = "0.0"))
    float RelativeWeight = 0.0f;

    /** Nonnegative position in the seeded draw. Lower values come first. Equal values sort by group tag. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Group", meta = (ClampMin = "0"))
    int32 DrawOrder = 0;

    void Validate(const MythicPedFactory::FRoleCatalog& Catalog, TArray<FString>& Errors) const;
};

UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcGroupDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** Which settlements may form the group, how often they choose it and which NPC roles travel together. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
    FMythicGroupTemplate Group;

    static const FPrimaryAssetType PrimaryAssetType;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
