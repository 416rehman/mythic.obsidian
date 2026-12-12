// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Survival/MythicSurvivalComponent.h"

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
    FWeatherCycleInfo Cycle(Rain, Controller->GetTimespan());
    const FWeatherCycleInfo Replay(Rain, Cycle.StartTime);
    TestEqual(TEXT("the same weather start produces the same duration"), Replay.TransitionLength, Cycle.TransitionLength);
    TestEqual(TEXT("the same weather start produces the same fog"), Replay.FogDensity, Cycle.FogDensity);
    for (int32 Index = 0; Index < Cycle.TransitionToScalarValues.Num(); ++Index) {
        TestEqual(TEXT("the weather replay restores scalar parameters"),
            Replay.TransitionToScalarValues[Index].DefaultValue, Cycle.TransitionToScalarValues[Index].DefaultValue);
    }
    for (int32 Index = 0; Index < Cycle.TransitionToVectorValues.Num(); ++Index) {
        TestEqual(TEXT("the weather replay restores vector parameters"),
            Replay.TransitionToVectorValues[Index].DefaultValue, Cycle.TransitionToVectorValues[Index].DefaultValue);
    }
    for (auto &Scalar : Cycle.TransitionToScalarValues) {
        if (Scalar.ParameterName == SpeedName) {
            Scalar.DefaultValue = 0.8f;
        }
    }
    Controller->SetWeatherTransition(Cycle);
    TestEqual(TEXT("the server keeps the starting speed of the transition for joining clients"),
        Controller->WeatherTransition.WindSpeedAtStart, 0.2f);
    Controller->WeatherTransition.StartTime -= FTimespan::FromMinutes(Controller->TransitionDurationInMins * 0.5);
    Collection->SetScalarParameterValue(SpeedName, 0.0f);
    Controller->ApplyWeatherVisuals(Rain);
    float AppliedSpeed = 0.0f;
    TestTrue(TEXT("applying a halfway snapshot recovers the in-progress wind on a fresh collection"),
        Collection->GetScalarParameterValue(SpeedName, AppliedSpeed) && FMath::IsNearlyEqual(AppliedSpeed, 0.5f));

    UMythicEnvironmentSubsystem *Env = Instance->GetSubsystem<UMythicEnvironmentSubsystem>();
    UMythicLivingWorldSubsystem *LivingWorld = Instance->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestNotNull(TEXT("environment"), Env) || !TestNotNull(TEXT("living world"), LivingWorld)) {
        return false;
    }
    Env->SetEnvironmentController(Controller);
    Controller->WeatherTransition.bSetInstantly = true;
    Controller->HandleWeatherTransition();
    TestEqual(TEXT("the world owns the completed weather"), LivingWorld->Weather.Tag, Rain->Tag);
    TestEqual(TEXT("witness visibility follows the same weather"), LivingWorld->Weather.bImpairsPerception, Rain->bImpairsPerception);
    Env->SetEnvironmentController(nullptr);
    TestTrue(TEXT("rain persists without a presenter"), Env->MatchesWeather(Environment_Weather_Rain));
    TestTrue(TEXT("weather matches its parent tag"), Env->MatchesWeather(Environment_Weather));
    TestFalse(TEXT("rain is not snow"), Env->MatchesWeather(Environment_Weather_Snow));
    TestFalse(TEXT("an unset requirement never matches"), Env->MatchesWeather(FGameplayTag()));
    bool bCold = false, bWet = false;
    UMythicSurvivalComponent::ClassifyWeather(Env->GetWeather(), bCold, bWet);
    TestTrue(TEXT("survival reads rain as wet without snow chill"), bWet && !bCold);
    FGameplayTagContainer WorldTags;
    Env->AppendWorldTags(WorldTags);
    TestTrue(TEXT("encounters and perks receive all three tags without a presenter"),
        WorldTags.HasTag(Environment_Weather_Rain) && WorldTags.HasTag(Environment_Time) && WorldTags.HasTag(Environment_Season));
    return true;
}

#endif
