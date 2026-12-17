
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicCrimeConsequenceSubsystem.generated.h"

class UMythicActionEventSubsystem;
class UMythicPlayerRegistrySubsystem;
struct FMythicEntityId;
enum class EMythicCrimeKind : uint8;

UCLASS()
class MYTHIC_API UMythicCrimeConsequenceSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;

    static float ComputeCrimePenalty(EMythicCrimeKind Kind, EMythicMoralSeverity Severity);
    static bool ShouldDispatchGuards(float Standing, float HostileThreshold, bool bAlreadyDispatched);
    static int32 DispatchGuardResponse(UWorld& World, const FVector& Origin, const FMythicEntityId& Perpetrator,
        FMythicFactionId OffendedFaction);

private:
    void DrainCrimeQueue();

    static FString MakeDispatchKey(const FString &PlayerKey, FMythicFactionId Faction);
    TMap<FString, double> LastGuardDispatchTime;

    TWeakObjectPtr<UMythicActionEventSubsystem> CachedActionSubsystem;
    TWeakObjectPtr<UMythicPlayerRegistrySubsystem> CachedPlayerRegistry;

    uint64 DrainCadenceHandle = 0;
};
