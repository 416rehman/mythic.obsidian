
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "CreatureAggressionTypes.generated.h"

struct FMythicCreatureSpeciesRow;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCreatureAggressionRow : public FTableRowBase {
    GENERATED_BODY()

    /** The aggressor species (FMythicCreatureSpeciesRow.SpeciesId). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    uint8 AttackerSpeciesId = 0;

    /** The target species this row scores aggression toward. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    uint8 TargetSpeciesId = 0;

    /** Aggression of attacker toward target [0,1]. 0 = ignores, 1 = always hostile. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Aggression = 0.0f;
};

USTRUCT(BlueprintType)
struct FMythicCreatureInteraction {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Predation = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Threat = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ecology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Competition = 0.0f;
};

USTRUCT(BlueprintType)
struct FMythicCreatureInteractionRule {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Ecology", meta = (Categories = "Creature.Species"))
    FGameplayTagContainer Observers;

    UPROPERTY(EditAnywhere, Category = "Ecology", meta = (Categories = "Creature.Species"))
    FGameplayTagContainer Targets;

    UPROPERTY(EditAnywhere, Category = "Ecology")
    bool bHumanoidTarget = false;

    UPROPERTY(EditAnywhere, Category = "Ecology")
    FMythicCreatureInteraction Interaction;
};

struct FMythicCreatureEcologyState {
    float Hunger = .55f;
    float Pressure = 0.0f;
    float Aggression = 0.0f;
    bool bNearHome = false;
};

struct MYTHIC_API FMythicCreatureAggressionMatrix {
    static constexpr uint8 HumanoidTarget = 0;

    void Build(const UDataTable *AggressionTable, TConstArrayView<const FMythicCreatureSpeciesRow *> Species,
               TConstArrayView<FMythicCreatureInteractionRule> Rules);
    FMythicCreatureInteraction Get(uint8 Observer, uint8 Target) const { return Entries.FindRef(PackKey(Observer, Target)); }
    bool IsEmpty() const { return Entries.IsEmpty(); }
    bool Hunts(uint8 Species) const { return Hunters.Contains(Species); }

private:
    static uint16 PackKey(uint8 Attacker, uint8 Target) {
        return static_cast<uint16>((static_cast<uint16>(Attacker) << 8) | static_cast<uint16>(Target));
    }

    TMap<uint16, FMythicCreatureInteraction> Entries;
    TSet<uint8> Hunters;
};
