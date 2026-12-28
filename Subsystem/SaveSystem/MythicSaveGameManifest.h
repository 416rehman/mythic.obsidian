#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "MythicSaveGameManifest.generated.h"

USTRUCT(BlueprintType)
struct FMythicCharacterMetadata {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    FString CharacterID; // The Slot Name (e.g. GUID)

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    FString DisplayName; // User-defined name

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    FString ClassName; // e.g. "Warrior"

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    int32 Level = 1;

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    bool bIsHardcore = false;

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    bool bIsDead = false;

    UPROPERTY(BlueprintReadOnly, Category = "Save System")
    FDateTime LastPlayed;

    /** Profile that created this local character. Server-assigned records use the profile's own slot. */
    UPROPERTY()
    FString LocalProfile;

    FMythicCharacterMetadata()
        : LastPlayed(FDateTime::MinValue()) {}
};

/**
 * Harvest ledger lineages of characters a slot no longer plays, because they were replaced or deleted. A world saved
 * before then still fences one; that fence is dropped on restore, and a save carrying one is replaced instead of loaded.
 * Never pruned: a world slot not loaded since keeps its fence however many characters the slot has had in between.
 */
USTRUCT()
struct FMythicRetiredHarvestLineages {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FGuid> LedgerEpochs;
};

UCLASS()
class MYTHIC_API UMythicSaveGameManifest : public USaveGame {
    GENERATED_BODY()

public:
    UPROPERTY()
    TMap<FString, FMythicCharacterMetadata> CharacterSlots;

    /** Chosen local character per account or offline profile. Only server-owned records can be joined remotely. */
    UPROPERTY()
    TMap<FString, FString> SelectedCharacters;

    /** Keyed by slot, and kept when the slot's character is deleted, so the next character made in it is not fenced. */
    UPROPERTY()
    TMap<FString, FMythicRetiredHarvestLineages> RetiredHarvestLineages;
};
