#pragma once

#include "CoreMinimal.h"
#include "MythicHusbandryProfile.generated.h"

class UItemDefinition;
class UProficiencyDefinition;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicHusbandryProfile {
    GENERATED_BODY()

    /** Trade item accepted for one place in a pen. Leave empty for a kind acquired only as a live NPC. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry")
    TSoftObjectPtr<UItemDefinition> StockItem;

    /** Fed world seconds for one unit before inherited yield. Higher values slow production. Zero disables produce. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "0", Units = "s"))
    float ProduceIntervalSeconds = 0.f;

    /** Units held by one animal. Higher limits let the owner spend longer away before production pauses. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "1"))
    int32 MaxStoredUnitsPerAnimal = 1;

    /** One unit of stackable produce. Its Yield Quality fragment takes the grade earned at production time. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry")
    TObjectPtr<UItemDefinition> Produce;

    /** World seconds of production per feed item. Higher values feed an animal longer. Zero disables feeding. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "0", Units = "s"))
    float FeedSecondsPerUnit = 0.f;

    /** Maximum fed world seconds ahead of now. Set at least one serving to allow feeding an empty trough. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "0", Units = "s"))
    float MaxFeedBankSeconds = 0.f;

    /** Farming proficiency awarded on collection. Leave empty for animals that teach no skill. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry")
    TObjectPtr<UProficiencyDefinition> Farming;

    /** Farming XP per unit collected. A larger value speeds progression. Zero disables the award. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "0"))
    float FarmingXPPerUnit = 0.f;

    /** First Farming level that stops earning XP from this kind. Zero allows gains at all levels. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Husbandry", meta = (ClampMin = "0"))
    int32 XpNoGainAtOrAboveLevel = 0;
};
