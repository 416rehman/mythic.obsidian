
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/GameDirector/MythicDirectorPacing.h"
#include "MythicPacingDirectorSubsystem.generated.h"

class UAbilitySystemComponent;
class UMythicLifeComponent;
class UMythicClockSubsystem;
struct FGameplayEventData;

UCLASS()
class MYTHIC_API UMythicPacingDirectorSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    /** The current spawn-intensity multiplier. Always within [Config.Min, Config.Max]. Multiply spawn probability / budget by this. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Director")
    float GetSpawnIntensityMultiplier() const { return State.SpawnIntensityMultiplier; }

    /** The current pacing phase (BuildUp / Peak / SustainPeak / Relax / Rest). */
    UFUNCTION(BlueprintPure, Category = "Mythic|Director")
    EMythicDirectorPhase GetPhase() const { return State.Phase; }

    const FMythicDirectorState& GetState() const { return State; }

    const FMythicDirectorInputs& GetLastInputs() const { return LastInputs; }

    const FMythicDirectorConfig &GetConfig() const;

private:
    struct FMember {
        TWeakObjectPtr<APawn> Pawn;
        TWeakObjectPtr<UMythicLifeComponent> Life;
        TWeakObjectPtr<UAbilitySystemComponent> ASC;
        FDelegateHandle Downed;
        FDelegateHandle Kill;
        float PreviousHealth = 0.f;

        void Unbind();
    };

    void SampleAndStep();
    FMythicDirectorInputs GatherInputs(double Now, float DeltaSeconds);
    void ClearParty();
    void HandlePlayerDowned(AActor *DownedActor);
    void HandleKillEvent(const FGameplayEventData *Payload);

    UPROPERTY(Transient)
    TObjectPtr<UMythicClockSubsystem> Clock;

    FMythicDirectorState State;
    FMythicDirectorInputs LastInputs;
    uint64 SampleHandle = 0;
    double LastSample = 0.;
    float DamageAccumNorm = 0.f;
    TOptional<double> LastThreatTime;
    TArray<double> DownTimestamps;
    TArray<double> KillTimestamps;
    TArray<FMember> Party;
};
