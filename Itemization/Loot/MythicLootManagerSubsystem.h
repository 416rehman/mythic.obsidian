#pragma once

#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "MythicLootCreditContext.h"
#include "MythicLootManagerSubsystem.generated.h"

class APlayerController;
class IInventoryProviderInterface;
class UMythicItemInstance;
class UMythicLootTable;
class UItemDefinition;
struct FLootTierBonus;
enum class EMythicItemDelivery : uint8;

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMythicPreLootRoll, APlayerController *, FLootTierBonus &);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMythicAbilityLootCredit,const FMythicLootCreditContext&,FLootTierBonus&);

UCLASS()
class MYTHIC_API UMythicLootManagerSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

protected:
    /** Server-only resolved cache of the global fallback loot table configured by UMythicLootSettings. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicLootTable> GlobalLootTable;

public:
    UMythicLootTable *GetGlobalLootTable() const { return GlobalLootTable; }

    /**
     * Server. Raised once per crediting controller before a slain enemy's tables roll, after the enemy tier and
     * quantity find are in the bonus; a listener edits the bonus in place. Quest, chest and bounty loot never raise it.
     */
    FOnMythicPreLootRoll OnPreLootRoll;
    FOnMythicAbilityLootCredit OnAbilityLootCredit;

    /** Creates a server-authoritative item instance for the specified recipient and item level. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Loot")
    UMythicItemInstance *Create(UItemDefinition *item_def, int32 quantity_if_stackable, AController *TargetRecipient, int32 level);

    /**
     * Creates an item and drops it on the ground beside location. With a recipient, only that player can see and
     * take it at first. Returns false when nothing was dropped. Definitions that do not stack always
     * drop one item.
     */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Loot")
    bool CreateAndSpawn(UItemDefinition *item_def, const FVector &location, AController *TargetRecipient, int32 level,
                        int32 quantity_if_stackable);

    /** Creates an item and puts it into a pack. What does not fit is dropped beside its owner, for the recipient first. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Loot")
    EMythicItemDelivery CreateAndGive(UItemDefinition* ItemDef, int32 QtyIfStackable,
                                      TScriptInterface<IInventoryProviderInterface> InventoryProvider, AController* TargetRecipient, int32 Lvl = 0);

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
};
