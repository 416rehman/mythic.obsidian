
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Itemization/MythicDataAsset.h"
#include "MythicCodexRegistry.generated.h"

class UMythicBestiaryEntry;
class UMythicGlossaryEntry;

UCLASS(BlueprintType)
class MYTHIC_API UMythicCodexLibrary : public UMythicDataAsset {
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knowledge")
    TArray<TObjectPtr<UMythicBestiaryEntry>> BestiaryEntries;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knowledge")
    TArray<TObjectPtr<UMythicGlossaryEntry>> GlossaryEntries;
};

UCLASS()
class MYTHIC_API UMythicCodexRegistry : public UGameInstanceSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;

    UFUNCTION(BlueprintPure, Category = "Knowledge")
    UMythicBestiaryEntry *FindBestiaryEntry(FGameplayTag CodexKey) const;

    UFUNCTION(BlueprintPure, Category = "Knowledge")
    UMythicGlossaryEntry *FindGlossaryEntry(FGameplayTag TermKey) const;

    UFUNCTION(BlueprintPure, Category = "Knowledge")
    TArray<UMythicBestiaryEntry *> GetAllBestiaryEntries() const;

    UFUNCTION(BlueprintPure, Category = "Knowledge")
    TArray<UMythicGlossaryEntry *> GetAllGlossaryEntries() const;

private:
    UPROPERTY(Transient)
    TObjectPtr<UMythicCodexLibrary> Library;

    UPROPERTY(Transient)
    TMap<FGameplayTag, TObjectPtr<UMythicBestiaryEntry>> BestiaryByKey;

    UPROPERTY(Transient)
    TMap<FGameplayTag, TObjectPtr<UMythicGlossaryEntry>> GlossaryByKey;

};
