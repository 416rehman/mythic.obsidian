
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "EncounterDirector.generated.h"

class UMythicCausalFabric;
class UMythicFactionDatabase;
class UMythicTerritoryGrid;
class UMythicLivingWorldSubsystem;
class UObjectiveDefinition;

struct FMythicEncounterRequest {
    FGameplayTag Type;
    FVector Center = FVector::ZeroVector;
    float MinDistance = 0.f;
    float MaxDistance = 0.f;
    APawn* Target = nullptr;
    int32 Count = 1;
    TOptional<int32> Seed = {};
    TOptional<float> Scatter = {};
};

struct FMythicEncounterResult {
    uint32 EncounterId = 0;
    int32 Count = 0;
    FMassEntityHandle Lead;
    FVector Location = FVector::ZeroVector;
};

UCLASS()
class MYTHIC_API UMythicEncounterDirector : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;
    virtual void Deinitialize() override;


    const TArray<FMythicActiveEncounter> &GetActiveEncounters() const { return ActiveEncounters; }

    int32 GetActiveEncounterCount() const { return ActiveEncounters.Num(); }

    FMythicEncounterResult RequestEncounter(const FMythicEncounterRequest& Request);
    int32 CountPursuers(FGameplayTag Type, const APawn* Target = nullptr) const;
    bool HasEncounterInCell(const FMythicCellCoord &Cell) const;


    bool ForceCompleteEncounter(uint32 EncounterId);

    /** Whether the weather, the hour and the world flags are what the encounter waits for. */
    bool IsWorldReady(const FMythicEncounterTemplate &Template) const;

    /** Clears runtime encounter handles and cooldowns after the LivingWorld restore barrier destroys old Mass state. */
    void ResetForLivingWorldRestore();

private:
    friend class FMythicEncounterAudienceTest;

    void EvaluationTick();

    bool EvaluateTemplate(const FMythicEncounterTemplate &Template, FMythicCellCoord &OutCell, FMythicFactionId &OutFaction,
                          float &OutSpawnProbability) const;

    /** Whether the faction knows a player in the way that the encounter asks for. */
    bool KnowsSomebody(const FMythicEncounterTemplate &Template, FMythicFactionId Faction) const;

    bool SpawnEncounter(const FMythicEncounterTemplate &Template, const FMythicCellCoord &Cell, FMythicFactionId Faction, float KindDraw);

    void UpdateActiveEncounters();
    void FinishEncounter(int32 Index, bool bDefeated);
    bool RetireMembers(FMythicActiveEncounter& Encounter);

    void MaybeOfferClearObjectives();

    void EmitEncounterCompletedEvent(const FMythicActiveEncounter &Encounter, bool bDefeated) const;


    TMap<FGameplayTag, double> TemplateCooldowns;

    bool IsOnCooldown(const FGameplayTag &TemplateTag, double WorldTime, float CooldownSeconds) const;

    int32 CountActiveInstances(const FGameplayTag &TemplateTag) const;


    TArray<FMythicActiveEncounter> ActiveEncounters;

    float EvaluationInterval = 5.0f;

    uint32 NextEncounterId = 1;

    uint64 EvaluationCadenceHandle = 0;


    UPROPERTY()
    TObjectPtr<UMythicCausalFabric> CausalFabric;

    UPROPERTY()
    TObjectPtr<UMythicFactionDatabase> FactionDB;

    UPROPERTY()
    TObjectPtr<UMythicTerritoryGrid> TerritoryGrid;

    UPROPERTY()
    TObjectPtr<UObjectiveDefinition> ClearObjective;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorld;
};
