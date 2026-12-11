
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicCrimeConsequenceSubsystem.generated.h"

class UMythicActionEventSubsystem;
class UMythicPlayerRegistrySubsystem;
class APawn;
class AMythicNPCCharacter;
enum class EMythicCrimeKind : uint8;

UCLASS()
class MYTHIC_API UMythicCrimeConsequenceSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;


    static float ComputeNotorietyDelta(EMythicMoralSeverity Severity, float BaseDelta);
    static float ComputeCrimePenalty(EMythicCrimeKind Kind, EMythicMoralSeverity Severity, float BaseDelta);

    static bool ShouldDispatchGuards(float Notoriety, float Threshold, bool bAlreadyDispatched);
    static TArray<AMythicNPCCharacter*> FindGuardResponders(UWorld& World, const FVector& Origin, float Radius, int32 Limit,
        TFunctionRef<bool(const AMythicNPCCharacter&)> IsEligible);

private:
    void DrainCrimeQueue();

    int32 DispatchGuardResponse(APawn *PerpPawn, FMythicFactionId OffendedFaction);

    static FString MakeDispatchKey(const FString &PlayerKey, FMythicFactionId Faction);
    TMap<FString, double> LastGuardDispatchTime;

    TWeakObjectPtr<UMythicActionEventSubsystem> CachedActionSubsystem;
    TWeakObjectPtr<UMythicPlayerRegistrySubsystem> CachedPlayerRegistry;

    FTimerHandle DrainTimerHandle;


    float DrainIntervalSeconds = 2.0f;

    int32 MaxCrimesPerDrain = 16;

    float NotorietyBaseDelta = 15.0f;

    float GuardDispatchCooldownSeconds = 30.0f;

    float GuardAlertRadius = 1500.0f;

    int32 GuardAlertMaxResponders = 8;
};
