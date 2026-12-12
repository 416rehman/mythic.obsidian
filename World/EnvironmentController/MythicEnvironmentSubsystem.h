
#pragma once

#include "CoreMinimal.h"
#include "EnvironmentTypes.h"
#include "GameplayTagContainer.h"
#include "MythicEnvironmentController.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"
#include "MythicEnvironmentSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEnvironmentControllerRegistered, AMythicEnvironmentController *, EnvironmentController);

UCLASS()
class MYTHIC_API UMythicEnvironmentSubsystem : public UGameInstanceSubsystem {
    GENERATED_BODY()

private:
    UPROPERTY()
    TWeakObjectPtr<AMythicEnvironmentController> EnvironmentController;

public:

    void SetEnvironmentController(AMythicEnvironmentController *Controller);

    UFUNCTION(BlueprintCallable, Category="Environment")
    AMythicEnvironmentController *GetEnvironmentController() const;

    // Returns the current time of the game world
    UFUNCTION(BlueprintCallable, Category="Environment")
    FDateTime GetCurrentTime() const;

    // Returns the current weather of the game world
    UFUNCTION(BlueprintCallable, Category="Environment")
    FGameplayTag GetWeather() const;

    UFUNCTION(BlueprintPure, Category="Environment")
    bool MatchesWeather(FGameplayTag Required) const {
        return FMythicWeatherState::MatchesWeather(GetWeather(), Required);
    }

    void AppendWorldTags(FGameplayTagContainer &Tags) const;

    // Returns the current season of the game world. Spring, Summer, Autumn, Winter
    UFUNCTION(BlueprintCallable, Category="Environment")
    ESeason GetSeason() const;

    // Returns the current DayTime of the game world. Morning, Afternoon, Evening, Night
    UFUNCTION(BlueprintCallable, Category="Environment")
    EDayTime GetDayTime() const;

    UFUNCTION(BlueprintCallable, Category="Environment")
    FGameplayTag GetDayTimeTag() const;

    UFUNCTION(BlueprintCallable, Category="Environment")
    FGameplayTag GetSeasonTag() const;

    // Get Weather Type by Tag
    UFUNCTION(BlueprintCallable, Category="Environment")
    UWeatherType *GetWeatherTypeByTag(FGameplayTag Tag);

    // Is the weather paused
    UFUNCTION(BlueprintCallable, Category="Environment")
    bool IsWeatherPaused();


    /** Request a path through the authored transitions. The presenter signals arrival at the requested weather. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Environment")
    void SetTargetWeather(FGameplayTag TargetWeather);

    // Sets weather instantly
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Environment")
    void SetWeatherInstantly(FGameplayTag Weather);

    /** Submit the wind marker's world position in centimetres. The origin is a valid target. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Environment")
    void SetWindTargetPosition(FVector WorldPosition);

    // Pause weather so it will stay at the current weather type
    // SERVER ONLY
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Environment")
    void PauseWeather();

    // Resume weather so it will continue transitioning
    // SERVER ONLY
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Environment")
    void ResumeWeather();

    // Delegate that is called when the Environment controller is registered
    UPROPERTY(BlueprintAssignable, Category="Environment")
    FOnEnvironmentControllerRegistered OnEnvironmentControllerRegisterDelegate;
};
