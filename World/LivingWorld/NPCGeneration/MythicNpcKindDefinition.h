#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "World/Farming/MythicHusbandryProfile.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcLevelBand.h"
#include "MythicNpcKindDefinition.generated.h"

class UMythicContextActionDefinition;

UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicNpcKindDefinition : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** The permanent kind tag, public identity, body and habitat. Population draws from these weights and ranges. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (ShowOnlyInnerProperties))
    FMythicCreatureSpeciesRow Profile;

    /** Goods, feeding times and Farming rewards for this kind at a player pen. Wild spawns use none of these. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ShowOnlyInnerProperties))
    FMythicHusbandryProfile Husbandry;

    /** Conversation action for this kind. Leave empty for NPCs that cannot talk. Combat suspends conversation. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Interaction")
    TObjectPtr<UMythicContextActionDefinition> TalkAction;

    /** Allowed starting combat levels for this kind across all regions and world tiers. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
    FMythicNpcLevelBand Levels;

    /** Movement and visible variation for a single-mesh body. The role kind uses the modular appearance catalog. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
    FMythicCreaturePresentationRow Presentation;

    static const FPrimaryAssetType PrimaryAssetType;
    virtual FPrimaryAssetId GetPrimaryAssetId() const override;
    void Validate(FGameplayTag RoleKind, TArray<FString>& Errors) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
