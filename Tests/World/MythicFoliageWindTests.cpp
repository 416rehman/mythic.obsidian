// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/Survival/MythicSurvivalComponent.h"

struct FMythicWeatherFixture {
    static void StopAutomaticTicks(UMythicLivingWorldSubsystem &Living) {
        Living.SimThread->StopThread();
    }

    static void Step(UMythicLivingWorldSubsystem &Living, double Time) {
        Async(EAsyncExecution::ThreadPool, [Sim = Living.SimThread.Get(), Time] { Sim->SimTick(Time); }).Get();
        Living.AdoptWeather();
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFoliageWindTest, "Mythic.World.FoliageWind",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicFoliageWindTest::RunTest(const FString &Parameters) {
    UGameInstance *Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    UWorld *World = Instance->GetWorld();
    if (!TestTrue(TEXT("the game world starts on authority"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Env = World->GetSubsystem<UMythicEnvironmentSubsystem>();
    auto *LivingWorld = Instance->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    if (!TestTrue(TEXT("simulation and Clock ready"), Env && Clock && LivingWorld && LivingWorld->IsSystemActive())) {
        return false;
    }
    FMythicWeatherFixture::StopAutomaticTicks(*LivingWorld);
    const auto Step = [&] { FMythicWeatherFixture::Step(*LivingWorld, Clock->GetWorldTime()); };
    UWeatherType *Rain = Env->GetWeatherTypeByTag(Environment_Weather_Rain);
    UWeatherType *Clear = Env->GetWeatherTypeByTag(Environment_Weather_Clear);
    if (!TestNotNull(TEXT("authored rain"), Rain) || !TestNotNull(TEXT("authored clear"), Clear)) {
        return false;
    }

    const FVector MarkerPosition = FVector::ForwardVector;
    const FLinearColor Marker(MarkerPosition);
    Env->SetWeatherInstantly(Rain->Tag);
    Env->SetWindTargetPosition(MarkerPosition);
    Step();
    const auto &Projection = LivingWorld->GetWeatherView().GetProjection();
    TestTrue(TEXT("a wind marker needs no presenter or material"), Projection.Wind.bIsSet && Projection.Wind.Position == Marker);
    TestEqual(TEXT("the world owns the completed weather"), LivingWorld->GetWeatherView().GetWeather().Tag, Rain->Tag);
    const auto Air = FMythicAir::Read(*World);
    TestTrue(TEXT("rain hinders eyes and ears"), Rain->Haze > 0.f && Rain->Drowns > 0.f && Air.Haze == Rain->Haze && Air.Quiet == 1.f - Rain->Drowns);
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

    auto *Fog = World->SpawnActor<AExponentialHeightFog>();
    if (!TestNotNull(TEXT("scene fog"), Fog)) {
        return false;
    }
    const auto SpawnPresenter = [&]() {
        auto *Presenter = World->SpawnActor<AMythicEnvironmentController>();
        if (Presenter) {
            Presenter->ExponentialHeightFog = Fog;
            Presenter->DispatchBeginPlay();
        }
        return Presenter;
    };
    auto *Controller = SpawnPresenter();
    if (!TestTrue(TEXT("presenter binds the shipped collection"), Controller && Controller->WindCollection.IsValid())) {
        return false;
    }
    TestFalse(TEXT("the presentation actor needs no replication"), Controller->GetIsReplicated());
    TestTrue(TEXT("a settled front takes no Clock budget"), Controller->WeatherHandle == 0);
    auto *Collection = Controller->WindCollection.Get();
    const FName TargetName = Settings->WindTargetName;
    const FName SpeedName = Settings->WindSpeedName;
    FLinearColor Applied;
    TestTrue(TEXT("joining restores the marker"), Collection->GetVectorParameterValue(TargetName, Applied) && Applied == Marker);
    Collection->SetVectorParameterValue(TargetName, FLinearColor::Black);
    Step();
    TestTrue(TEXT("a local material write cannot override the authoritative wind"),
        Projection.Wind.Position == Marker && Collection->GetVectorParameterValue(TargetName, Applied) && Applied == Marker);
    Env->SetWindTargetPosition(FVector::ZeroVector);
    Step();
    TestTrue(TEXT("the world origin remains a valid explicit target"),
        Collection->GetVectorParameterValue(TargetName, Applied) && Applied == FLinearColor::Black && Projection.Wind.bIsSet);

    float StartSpeed = 0.f;
    TestTrue(TEXT("the wind parameter exists"), Collection->GetScalarParameterValue(SpeedName, StartSpeed));
    const float StartFog = Fog->GetComponent()->FogDensity;
    const float StartFalloff = Fog->GetComponent()->FogHeightFalloff;
    Env->SetTargetWeather(Clear->Tag);
    Step();
    if (!TestTrue(TEXT("the queued command starts an authored transition"),
                  Controller->GetGuaranteedTargetWeather() == Clear && Controller->WeatherHandle != 0
                  && LivingWorld->GetWeatherView().GetCatalog().GetAsset(Projection.Next) == Clear)) {
        return false;
    }

    const double Duration = Settings->TransitionDurationInMins * GetDefault<UMythicClockSettings>()->DayLengthSeconds
                            / FTimespan::FromDays(1).GetTotalMinutes();
    Clock->Restore(Projection.BlendStartedAt + Duration * 0.5);
    Env->PauseWeather();
    Step();
    TestTrue(TEXT("pausing cancels the blend cadence"), Env->IsWeatherPaused() && Controller->WeatherHandle == 0);
    float HalfSpeed = 0.f;
    Collection->GetScalarParameterValue(SpeedName, HalfSpeed);
    const float HalfFog = Fog->GetComponent()->FogDensity;
    const float HalfFalloff = Fog->GetComponent()->FogHeightFalloff;

    // A late join has neither the old material values nor the old fog component's state.
    World->DestroyActor(Controller);
    Collection->SetScalarParameterValue(SpeedName, 0.f);
    Collection->SetVectorParameterValue(TargetName, Marker);
    Fog->GetComponent()->SetFogDensity(0.f);
    Fog->GetComponent()->SetFogHeightFalloff(0.f);
    Clock->Restore(Clock->GetWorldTime() + Duration);
    auto *Joining = SpawnPresenter();
    if (!TestTrue(TEXT("a late presenter sees the paused front"), Joining && Joining->GetCurrentWeather() == Rain
                  && Joining->WeatherHandle == 0)) {
        return false;
    }
    float ReplayedSpeed = 0.f;
    TestTrue(TEXT("the same seeds restore the wind without sampling local values"),
        Collection->GetScalarParameterValue(SpeedName, ReplayedSpeed) && FMath::IsNearlyEqual(ReplayedSpeed, HalfSpeed));
    TestTrue(TEXT("replay restores the authoritative target"),
        Collection->GetVectorParameterValue(TargetName, Applied) && Applied == FLinearColor::Black);
    TestEqual(TEXT("replay restores fog density"), Fog->GetComponent()->FogDensity, HalfFog);
    TestEqual(TEXT("replay restores fog falloff"), Fog->GetComponent()->FogHeightFalloff, HalfFalloff);

    Env->ResumeWeather();
    Step();
    TestTrue(TEXT("only the resumed blend registers a cadence"), !Joining->IsWeatherPaused() && Joining->WeatherHandle != 0);
    Clock->Restore(Projection.BlendStartedAt + Duration);
    Step();
    TestTrue(TEXT("the settled sky releases its Clock job"), Joining->GetCurrentWeather() == Clear && Joining->WeatherHandle == 0);
    float EndSpeed = 0.f;
    Collection->GetScalarParameterValue(SpeedName, EndSpeed);
    TestTrue(TEXT("wind speed was halfway between the authored endpoints"),
        FMath::IsNearlyEqual(HalfSpeed, FMath::Lerp(StartSpeed, EndSpeed, 0.5f)));
    TestTrue(TEXT("fog density was halfway between the authored endpoints"),
        FMath::IsNearlyEqual(HalfFog, FMath::Lerp(StartFog, Fog->GetComponent()->FogDensity, 0.5f)));
    TestTrue(TEXT("fog falloff was halfway between the authored endpoints"),
        FMath::IsNearlyEqual(HalfFalloff, FMath::Lerp(StartFalloff, Fog->GetComponent()->FogHeightFalloff, 0.5f)));
    return true;
}

#endif
