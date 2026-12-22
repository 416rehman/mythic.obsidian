#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"
#include "ConsumableActionFragment.generated.h"

class UMythicGameplayAbility;

USTRUCT(Blueprintable, BlueprintType)
struct FConsumableActionConfig {
    GENERATED_BODY()

    /** Loose tags added to the user on success. Leave empty to add none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer TagsToAdd;

    /** Loose tags removed from the user. This does not end a timed effect. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer TagsToRemove;

    /** Optional ability prepared by this item. The stack stays in the pack while it provides the ability. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Abilities")
    TSubclassOf<UMythicGameplayAbility> GameplayAbility;

    /** Remove the matching ability on use. Leave off to grant it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Abilities")
    bool RemoveAbility = false;

    /** Event sent to the user's abilities on use. An empty tag sends no event. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Gameplay Events")
    FGameplayTag EventTag;
};

UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UConsumableActionFragment : public UActionableItemFragment {
    GENERATED_BODY()

public:
    DECLARE_FRAGMENT(ConsumableAction)

    /** What using this definition does. Empty actions cannot consume a unit. */
    UPROPERTY(EditDefaultsOnly, Category = "Consumable", meta = (ShowOnlyInnerProperties))
    FConsumableActionConfig ConsumableActionConfig;

    bool ExecuteReservedInventoryAction(UMythicItemInstance *ItemInstance, bool &bConsumeOne);
};
