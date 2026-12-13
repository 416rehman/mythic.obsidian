#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicPersistenceSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Persistence"))
class MYTHIC_API UMythicPersistenceSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    virtual FName GetCategoryName() const override { return FName("Game"); }

    static const UMythicPersistenceSettings &Get() { return *GetDefault<UMythicPersistenceSettings>(); }

    /** Characters in a saved inventory key, at least one. Raise to allow longer container names or lower to bound Persistence metadata. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxStableContainerIdCharacters;

    /** Slots per saved inventory or pending NPC delivery, at least one. Raise for larger layouts or lower to bound restore allocations. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxInventorySlots;

    /** Bytes per item including affixes, gems and wear, at least one. Raise for larger Items records or lower to limit decode memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxItemBytes;

    /** Combined item bytes in an inventory or pending NPC delivery, at least one. Raise to save larger packs or lower to limit restore memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int64 MaxInventoryBytes;

    /** Bytes per NPC inventory snapshot, at least one. Raise to retain larger kits or lower to reduce Identity save memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxResidentInventoryBytes;

    /** Authored kit entries per NPC, at least one. Raise to accept longer role loadouts or lower to bound Identity roster memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxResidentPossessions;
};
