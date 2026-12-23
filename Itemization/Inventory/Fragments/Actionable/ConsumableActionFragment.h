#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"
#include "ConsumableActionFragment.generated.h"

USTRUCT(Blueprintable, BlueprintType)
struct FConsumableActionConfig {
    GENERATED_BODY()

    /** Loose tags added to the user on success. Leave empty to add none. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer TagsToAdd;

    /** Loose tags removed from the user. This does not end a timed effect. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tags")
    FGameplayTagContainer TagsToRemove;

    /** Event the user's runes and talents hear on use. The item is not used up when none of them waits for it. Leave empty to send none. */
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
