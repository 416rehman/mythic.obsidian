#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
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
