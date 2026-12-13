#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "Mythic.h"

#include "Engine/World.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"

bool UMythicWeatherViewSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const auto *World = Cast<UWorld>(Outer);
    return World && Super::ShouldCreateSubsystem(Outer) && UMythicAuthorityWorldSubsystem::IsPlayMap(*World);
}

void UMythicWeatherViewSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    if (!Catalog.Initialize()) {
        UE_LOG(Myth_Environment, Error, TEXT("Failed to load the authored weather catalogue for %s."), *GetNameSafe(GetWorld()));
    }
}

void UMythicWeatherViewSubsystem::SetEnvironmentController(AMythicEnvironmentController *Controller) {
    EnvironmentController = Controller;
    if (Controller) {
        OnEnvironmentControllerRegisterDelegate.Broadcast(Controller);
    }
}

AMythicEnvironmentController *UMythicWeatherViewSubsystem::GetEnvironmentController() const {
    return EnvironmentController.Get();
}

void UMythicWeatherViewSubsystem::ApplyWeather(const FMythicWeatherProjection &State) {
    check(IsInGameThread());
    if (!Catalog.GetAsset(State.Current)) {
        return;
    }
    Projection = State;
    const auto &Front = Catalog.GetEntry(State.Current);
    Weather = {Front.Tag, Front.bImpairsPerception};
    OnWeatherChanged.Broadcast();
}
