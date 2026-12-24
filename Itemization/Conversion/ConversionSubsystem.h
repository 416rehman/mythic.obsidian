#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ConversionSubsystem.generated.h"

class UConversionRecipe;

UCLASS()
class MYTHIC_API UConversionSubsystem : public UGameInstanceSubsystem {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FPrimaryAssetId> AllRecipeIds;

    UPROPERTY()
    TArray<TObjectPtr<UConversionRecipe>> CachedRecipes;

    TMap<FGameplayTag, TObjectPtr<UConversionRecipe>> RecipesById;

    bool bIndicesBuilt = false;

protected:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    void OnAllRecipesLoaded();
    void OnRecipeDependenciesLoaded();
    void BuildIndices();

public:
    DECLARE_MULTICAST_DELEGATE(FOnRecipesReady);
    FOnRecipesReady OnRecipesReady;

    bool AreRecipesReady() const { return bIndicesBuilt; }

    // Resolve a recipe by its stable id. Returns null if unknown or not yet loaded (callers MUST null-check).
    UFUNCTION(BlueprintCallable, Category="Conversion")
    UConversionRecipe *GetRecipeById(FGameplayTag RecipeId) const;

    // Every recipe whose station gate is satisfied by StationTags, including the ones the player has not learned.
    UFUNCTION(BlueprintCallable, Category="Conversion")
    void GetRecipesForStation(const FGameplayTagContainer &StationTags, TArray<UConversionRecipe *> &OutRecipes) const;

    const TArray<TObjectPtr<UConversionRecipe>> &GetAllRecipes() const { return CachedRecipes; }
};
