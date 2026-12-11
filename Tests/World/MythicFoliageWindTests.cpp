// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFoliageWindTest, "Mythic.World.FoliageWind",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicFoliageWindTest::RunTest(const FString &Parameters) {
    UGameInstance *Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    UWorld *World = Instance->GetWorld();
    UMaterialParameterCollection *MPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Mythic/World/Weather/MPC_Weather.MPC_Weather"));
    UWeatherType *Rain = LoadObject<UWeatherType>(nullptr, TEXT("/Game/Mythic/World/Weather/WeatherTypes/Weather_Rain.Weather_Rain"));
    if (!TestNotNull(TEXT("game world"), World) || !TestNotNull(TEXT("authored wind collection"), MPC)
        || !TestNotNull(TEXT("authored rain weather"), Rain)) {
        return false;
    }
    AMythicEnvironmentController *Controller = World->SpawnActor<AMythicEnvironmentController>();
    if (!TestNotNull(TEXT("weather controller"), Controller)) {
        return false;
    }
    Controller->WeatherMPC = MPC;
    Controller->BindWindCollection();
    UMaterialParameterCollectionInstance *Collection = World->GetParameterCollectionInstance(MPC);
    const FName TargetName(TEXT("WindTargetPosition"));
    const FName SpeedName(TEXT("WindSpeed"));
    const FLinearColor Marker(4200.0f, -1000.0f, 0.0f);
    Collection->SetVectorParameterValue(TargetName, Marker);
    TestTrue(TEXT("a material write from a placed wind target updates the replicated snapshot"),
        Controller->WindTarget.bIsSet && Controller->WindTarget.Position == Marker);
    Controller->SetWindTargetPosition(FLinearColor::Black);
    FLinearColor Applied;
    TestTrue(TEXT("a target at world origin remains a valid explicit target"),
        Collection->GetVectorParameterValue(TargetName, Applied) && Applied == FLinearColor::Black && Controller->WindTarget.bIsSet);

    Collection->SetScalarParameterValue(SpeedName, 0.2f);
    FWeatherCycleInfo Cycle(Rain, Controller->Time);
    for (auto &Scalar : Cycle.TransitionToScalarValues) {
        if (Scalar.ParameterName == SpeedName) {
            Scalar.DefaultValue = 0.8f;
        }
    }
    Controller->SetWeatherTransition(Cycle);
    TestEqual(TEXT("the server keeps the starting speed of the transition for joining clients"),
        Controller->WeatherTransition.WindSpeedAtStart, 0.2f);
    Controller->Time += FTimespan::FromMinutes(Controller->TransitionDurationInMins * 0.5);
    Collection->SetScalarParameterValue(SpeedName, 0.0f);
    Controller->ApplyWeatherVisuals(Rain);
    float AppliedSpeed = 0.0f;
    TestTrue(TEXT("applying a halfway snapshot recovers the in-progress wind on a fresh collection"),
        Collection->GetScalarParameterValue(SpeedName, AppliedSpeed) && FMath::IsNearlyEqual(AppliedSpeed, 0.5f));
    return true;
}

#endif
