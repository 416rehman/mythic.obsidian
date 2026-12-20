#pragma once

#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicNPCData.generated.h"

struct FMythicIdentityFragment;
struct FMythicNpcAssignment;

USTRUCT(BlueprintType)
struct FMythicNPCData {
    GENERATED_BODY()

    FMythicEntityId EntityId;

    UPROPERTY(BlueprintReadOnly, Category = "NPC Data")
    FGameplayTag Role;

    UPROPERTY(BlueprintReadOnly, Category = "NPC Data")
    FGameplayTag Assignment;

    UPROPERTY(BlueprintReadOnly, Category = "NPC Data")
    FGameplayTag Faction;

    UPROPERTY(BlueprintReadOnly, Category = "NPC Data")
    int32 CombatLevel = 1;

    static FMythicNPCData ForCombat(const FMythicIdentityFragment& Identity, int32 Level);
    const FMythicNpcAssignment* FindAssignment() const;
};
