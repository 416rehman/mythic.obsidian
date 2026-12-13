#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherCatalog.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"
#include "MythicWeatherViewSubsystem.generated.h"

class AMythicEnvironmentController;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEnvironmentControllerRegistered, AMythicEnvironmentController *, EnvironmentController);

/** A presenter can bind before the sky or the first network update exists. */
UCLASS()
class MYTHIC_API UMythicWeatherViewSubsystem final : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;

    const FMythicWeatherCatalog &GetCatalog() const { return Catalog; }
    const FMythicWeatherProjection &GetProjection() const { return Projection; }
    const FMythicWeatherState &GetWeather() const { return Weather; }
    FSimpleMulticastDelegate OnWeatherChanged;

    UFUNCTION(BlueprintPure, Category="Environment")
    AMythicEnvironmentController *GetEnvironmentController() const;

    UPROPERTY(BlueprintAssignable, Category="Environment")
    FOnEnvironmentControllerRegistered OnEnvironmentControllerRegisterDelegate;

private:
    friend class UMythicLivingWorldSubsystem;
    friend class AMythicLivingWorldReplicator;
    friend class AMythicEnvironmentController;

    void ApplyWeather(const FMythicWeatherProjection &State);
    void SetEnvironmentController(AMythicEnvironmentController *Controller);

    UPROPERTY(Transient)
    FMythicWeatherCatalog Catalog;

    FMythicWeatherProjection Projection;
    FMythicWeatherState Weather;
    TWeakObjectPtr<AMythicEnvironmentController> EnvironmentController;
};
