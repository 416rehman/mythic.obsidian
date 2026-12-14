
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Acquaintance/MythicMourningRules.h"
#include "MythicAvengerSubsystem.generated.h"

class UMythicLivingWorldSubsystem;
class UObjectiveDefinition;
class AMythicNPCCharacter;
class AMythicPlayerController;

UCLASS()
class MYTHIC_API UMythicAvengerSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;
    virtual void Deinitialize() override;

    void NotifyNpcKilledByPlayer(const FGuid &Incident, uint32 VictimNameHash, const FText &VictimName, FGameplayTag VictimRole,
                                 float Significance, FMythicFactionId VictimFaction, AMythicPlayerController *KillerPC);

    int32 GetPendingAvengerCount() const { return PendingDispatches.Num(); }
    int32 GetTrackedAvengerCount() const;

protected:
    virtual bool ShouldCreateAuthoritySubsystem(const UWorld &World) const override;

private:
    struct FPendingAvengerDispatch {
        double DueTime = 0.0;
        FText VictimName;
        int32 PlacementSeed = 0;
        FMythicFactionId Faction;
    };

    void HandleAvengerCheck();
    void ProcessDueDispatches(double Now);
    void RefreshAvengerPursuit();

    bool SpawnAvenger(const FString &PlayerKey, APawn *TargetPawn, int32 PlacementSeed);

    int32 CountLiveAvengers(const FString &PlayerKey);

    UObjectiveDefinition *BuildAvengerObjective(const FText &VictimName);

    void SubmitAvengerChronicle(FMythicFactionId Faction, APawn *NearPawn, bool bDispatched);

    bool IsAuthority() const;

    TMap<FString, FPendingAvengerDispatch> PendingDispatches;
    TMap<FString, double> LastDispatchTime;
    TMap<FString, TArray<TWeakObjectPtr<AMythicNPCCharacter>>> AvengersByPlayer;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorld = nullptr;

    UPROPERTY()
    TArray<TObjectPtr<UObjectiveDefinition>> ActiveAvengerObjectives;


    uint64 CheckCadenceHandle = 0;

    int32 MaxRootedObjectives = 64;
    bool bWarnedMissingContent = false;
};
