#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcLevelBand.h"
#include "World/Clock/MythicTimeWindow.h"
#include "MythicNpcRoleDefinition.generated.h"

class UItemDefinition;
class UMythicLootTable;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicResidentPossessionRule {
    GENERATED_BODY()

    /** Itemization definition rolled at first creation and transferred with the inventory on death. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Possessions")
    TSoftObjectPtr<UItemDefinition> Item;

    /** Independent probability from above zero to one. Raising it puts this item in more initial inventories. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Possessions", meta = (ClampMin = "0", ClampMax = "1"))
    float Chance = 1.f;

    /** Minimum units on a successful roll, from one to the maximum. Raising it increases the guaranteed quantity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Possessions", meta = (ClampMin = "1"))
    int32 MinQuantity = 1;

    /** Maximum units on a successful roll, at least the minimum. Raising it increases possible inventory and loot. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Possessions", meta = (ClampMin = "1"))
    int32 MaxQuantity = 1;
};

/** Identity owns the role key, selection weights, outdoor placement and initial possessions together. */
UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcRoleDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** The unique role tag and relative selection weights. Higher weights make the role more likely in eligible groups. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
    FMythicArchetypeRow Archetype;

    /** Selects civilian, guard or enemy outdoor anchors for this role. A general anchor may serve any of these. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
    EMythicSpawnPointPurpose AnchorPurpose = EMythicSpawnPointPurpose::Any;

    /** Shift at a fixed post, in game hours. Disable to follow the usual staggered resident schedule. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Work")
    FMythicTimeWindow DutyHours;

    /** Merchandise a resident in this role can stock at a stall. Leave empty for roles that cannot operate a stall. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Work")
    TObjectPtr<UMythicLootTable> TradeStock;

    /** Settlement defenders intervene for members of this role on their own faction's land. Clear for visitors. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
    bool bProtectedResident = false;

    /** Whom an NPC in this role knows from the start, in place of the settlement's rules. Turn it on for people who live differently, such as soldiers without a family in their barracks. */
    UPROPERTY(EditDefaultsOnly, Category = "Relations")
    TOptional<FMythicTieRules> Ties;

    /** Bounds on this role's starting combat level. The kind supplies the outer limits for every role. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
    FMythicNpcLevelBand Levels;

    /** Signed changes to Decision's response weights, from -1 to 1. Positive values favor that reaction before individual variation. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Personality")
    TMap<EMythicVentChannel, float> Responses;

    /** One independent roll per item on first creation. Extra entries add possible possessions to the permanent record. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
    TArray<FMythicResidentPossessionRule> Possessions;

    static const FPrimaryAssetType PrimaryAssetType;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;

    void Validate(TArray<FString>& Errors, bool bLoadItems) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
