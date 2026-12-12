#include "MythicEnvironmentController.h"

#include "Mythic.h"
#include "MythicEnvironmentSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "System/MythicAssetManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#if !UE_SERVER
#include "DynamicWindSubsystem.h"
#endif
#include "Engine/GameInstance.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
    const TArray<TObjectPtr<UWeatherType>> NoWeatherAssets;

    double ElapsedBlendMinutes(const FMythicWeatherProjection &Projection, const UMythicClockSubsystem &Clock) {
        const auto *Settings = GetDefault<UMythicClockSettings>();
        const double Time = Projection.PausedAt >= 0.0 ? Projection.PausedAt : Clock.GetWorldTime();
        return (Settings->GetTimespan(Time - Projection.BlendStartedAt) - Settings->CalendarStart).GetTotalMinutes();
    }

    float SunPitch(FTimespan Calendar) {
        const double Day = (Calendar.GetTicks() % ETimespan::TicksPerDay) / static_cast<double>(ETimespan::TicksPerDay);
        return static_cast<float>(90.0 + 360.0 * Day);
    }

    // Build a stable parameter order once, independent of the order and omissions in any one weather asset.
    template <typename T, typename P, typename A>
    void BindParameters(TArray<TMythicWeatherParameter<T>> &Out, const TArray<P> &Parameters,
                        const TArray<TObjectPtr<UWeatherType>> &Assets, TArray<A> UWeatherType::*Attributes) {
        Out.Reset();
        for (const P &Parameter : Parameters) {
            if (Assets.ContainsByPredicate([&](const UWeatherType *Weather) {
                return Weather && (Weather->*Attributes).ContainsByPredicate([&](const A &Attribute) {
                    return Attribute.Name == Parameter.ParameterName;
                });
            })) {
                Out.Add({Parameter.ParameterName, Parameter.DefaultValue, Parameter.DefaultValue, Parameter.DefaultValue});
            }
        }
    }

    template <typename T, typename A>
    void SampleParameters(TArray<TMythicWeatherParameter<T>> &Out, const TArray<A> &Attributes, const FRandomStream &Stream,
                          bool bDestination) {
        for (auto &Value : Out) {
            (bDestination ? Value.To : Value.From) = Value.DefaultValue;
        }
        for (const A &Attribute : Attributes) {
            // Consume every draw even on a fog-only map, or a missing material changes the fog.
            const T Sample = Attribute.Sample(Stream);
            if (auto *Value = Out.FindByKey(Attribute.Name)) {
                (bDestination ? Value->To : Value->From) = Sample;
            }
        }
    }
}

void FWeatherCycleInfo::Bind(const UMaterialParameterCollection &Collection, const TArray<TObjectPtr<UWeatherType>> &Assets) {
    BindParameters(Scalars, Collection.ScalarParameters, Assets, &UWeatherType::ScalarAttributes);
    BindParameters(Vectors, Collection.VectorParameters, Assets, &UWeatherType::VectorAttributes);
}

void FWeatherCycleInfo::Sample(const UWeatherType &Weather, int32 Seed, bool bDestination) {
    FRandomStream Stream(Seed);
    // World Simulation uses the first draw for the lifetime of this weather.
    (void)Stream.FRand();
    SampleParameters(Scalars, Weather.ScalarAttributes, Stream, bDestination);
    SampleParameters(Vectors, Weather.VectorAttributes, Stream, bDestination);
    const int32 Endpoint = bDestination ? 1 : 0;
    FogHeightFalloff[Endpoint] = static_cast<float>(Stream.FRandRange(Weather.FogHeightFalloff.X, Weather.FogHeightFalloff.Y));
    FogDensity[Endpoint] = static_cast<float>(Stream.FRandRange(Weather.FogDensity.X, Weather.FogDensity.Y));
}

AMythicEnvironmentController::AMythicEnvironmentController() {
    // Wind direction needs the same level origin in editor and cooked worlds. AInfo's sprite is editor-only.
    USceneComponent *Origin = CreateDefaultSubobject<USceneComponent>(TEXT("WindOrigin"));
#if WITH_EDITORONLY_DATA
    if (RootComponent) {
        RootComponent->SetupAttachment(Origin);
    }
#endif
    SetRootComponent(Origin);
    SetHidden(false);
}

void AMythicEnvironmentController::OnConstruction(const FTransform &Transform) {
    Super::OnConstruction(Transform);

    if (GetWorld() && !GetWorld()->IsGameWorld() && bUpdateDirectionalLights && DaytimeDirectionalLight) {
        DaytimeDirectionalLight->SetActorRotation(FRotator(GetSunPositionForCurrentTime(), 0, 0));
    }
}

UMythicLivingWorldSubsystem *AMythicEnvironmentController::GetSimulation() const {
    return UGameInstance::GetSubsystem<UMythicLivingWorldSubsystem>(GetGameInstance());
}

void AMythicEnvironmentController::BeginPlay() {
    Super::BeginPlay();
    if (GetNetMode() == NM_DedicatedServer) {
        return;
    }
    auto *Environment = UGameInstance::GetSubsystem<UMythicEnvironmentSubsystem>(GetGameInstance());
    if (!Environment) {
        return;
    }
    if (const auto *Active = Environment->GetEnvironmentController(); Active && Active->GetWorld() == GetWorld()) {
        UE_LOG(Myth_Environment, Error, TEXT("A sky already presents this world. Check level lighting references."));
        return;
    }
    if (UMythicClockSubsystem *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.AddUObject(this, &ThisClass::HandleCalendarChanged);
    }
    BindWindCollection();
    if (ExponentialHeightFog) {
        FogComponent = ExponentialHeightFog->GetComponent();
    }
    if (SkyAtmosphere) {
        SkyAtmosphereComponent = SkyAtmosphere->GetComponent();
    }
    if (NighttimeDirectionalLight) {
        NightLightIntensity = NighttimeDirectionalLight->GetLightComponent()->Intensity;
    }
    UpdateLighting(GetTimespan(), true);
    if (auto *Simulation = GetSimulation()) {
        Simulation->OnWeatherChanged.AddUObject(this, &ThisClass::HandleWeatherChanged);
        HandleWeatherChanged();
    }
    Environment->SetEnvironmentController(this);
}

FTimespan AMythicEnvironmentController::GetTimespan() const {
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    return Clock ? Clock->GetTimespan() : GetDefault<UMythicClockSettings>()->CalendarStart;
}

FDateTime AMythicEnvironmentController::GetDateTime() const {
    return GetDefault<UMythicClockSettings>()->GetDateTime(GetTimespan());
}

float AMythicEnvironmentController::GetSunPositionForCurrentTime() const {
    return SunPitch(GetTimespan());
}

UWeatherType *AMythicEnvironmentController::GetCurrentWeather() const {
    const auto *Simulation = GetSimulation();
    return Simulation ? Simulation->WeatherCatalog.GetAsset(Simulation->WeatherProjection.Current) : nullptr;
}

UWeatherType *AMythicEnvironmentController::GetGuaranteedTargetWeather() const {
    const auto *Simulation = GetSimulation();
    return Simulation ? Simulation->WeatherCatalog.GetAsset(Simulation->WeatherProjection.Goal) : nullptr;
}

const TArray<TObjectPtr<UWeatherType>> &AMythicEnvironmentController::GetWeatherTypes() const {
    const auto *Simulation = GetSimulation();
    return Simulation ? Simulation->WeatherCatalog.GetAssets() : NoWeatherAssets;
}

UWeatherType *AMythicEnvironmentController::GetWeatherTypeByTag(FGameplayTag Tag) const {
    const auto *Simulation = GetSimulation();
    return Simulation ? Simulation->WeatherCatalog.GetAsset(Simulation->WeatherCatalog.FindTag(Tag)) : nullptr;
}

UWeatherType *AMythicEnvironmentController::GetNextWeatherTypeToReachTargetWeather(UWeatherType *FromWeather, UWeatherType *TargetWeather) {
    const auto *Simulation = GetSimulation();
    if (!Simulation) {
        return nullptr;
    }
    const auto &Catalog = Simulation->WeatherCatalog;
    return Catalog.GetAsset(Catalog.NextToward(Catalog.FindAsset(FromWeather), Catalog.FindAsset(TargetWeather)));
}

void AMythicEnvironmentController::UpdateLighting(FTimespan Calendar, bool bNewDay) const {
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    if (bNewDay && SkyAtmosphereComponent) {
        // The day seed also gives late joiners the host's tint without a replicated color.
        FRandomStream Stream(Calendar.GetDays());
        const float Red = Stream.FRand();
        const float Green = Stream.FRand();
        SkyAtmosphereComponent->SetOtherAbsorption(FLinearColor(Red, Green, Stream.FRand()));
        SkyAtmosphereComponent->SetOtherAbsorptionScale(static_cast<float>(Stream.FRandRange(
            Settings->SkyAbsorptionRange.X, Settings->SkyAbsorptionRange.Y)));
    }
    if (!bUpdateDirectionalLights) {
        return;
    }

    const float Pitch = SunPitch(Calendar);
    if (DaytimeDirectionalLight) {
        DaytimeDirectionalLight->SetActorRotation(FRotator(Pitch, 0, 0));
    }
    if (NighttimeDirectionalLight) {
        NighttimeDirectionalLight->SetActorRotation(FRotator(Settings->MoonPitch, Pitch, 0));
        const float Hour = static_cast<float>((Calendar.GetTicks() % ETimespan::TicksPerDay) / static_cast<double>(ETimespan::TicksPerHour));
        const float NightWeight = 1.0f - FMath::SmoothStep<float>(Settings->DawnHour, Settings->DayHour, Hour)
            + FMath::SmoothStep<float>(Settings->DuskHour, Settings->NightHour, Hour);
        const float Illuminated = 0.5f * (1.0f - FMath::Cos(UE_TWO_PI * Settings->GetMoonPhase(Calendar)));
        NighttimeDirectionalLight->GetLightComponent()->SetIntensity(NightLightIntensity * NightWeight * Illuminated);
    }
}

void AMythicEnvironmentController::BindWindCollection() {
    if (GetNetMode() == NM_DedicatedServer) {
        return;
    }
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    WeatherMPC = Settings->WeatherMPC.Get();
    if (!WeatherMPC && !Settings->WeatherMPC.IsNull()) {
        WeatherMPC = UMythicAssetManager::GetStreamableManager().LoadSynchronous(Settings->WeatherMPC);
    }
    if (!WeatherMPC) {
        return;
    }
    UMaterialParameterCollectionInstance *Instance = GetWorld()->GetParameterCollectionInstance(WeatherMPC);
    if (!Instance) {
        return;
    }
    WindCollection = Instance;
    Visuals.Bind(*WeatherMPC, GetWeatherTypes());
    Instance->OnVectorParameterUpdated().AddWeakLambda(this, [this, WindTargetName = Settings->WindTargetName](const auto &Update) {
        if (bApplyingWeather || Update.Key != WindTargetName) {
            return;
        }
        if (const auto *Simulation = GetSimulation()) {
            const auto &Wind = Simulation->WeatherProjection.Wind;
            if (Wind.bIsSet && Update.Value != Wind.Position) {
                TGuardValue<bool> Guard(bApplyingWeather, true);
                WindCollection->SetVectorParameterValue(WindTargetName, Wind.Position);
            }
        }
        UpdateFoliageWind();
    });
    Instance->OnScalarParameterUpdated().AddWeakLambda(this, [this, WindSpeedName = Settings->WindSpeedName](const auto &Update) {
        if (!bApplyingWeather && Update.Key == WindSpeedName) {
            UpdateFoliageWind();
        }
    });
}

void AMythicEnvironmentController::UpdateFoliageWind() const {
#if !UE_SERVER
    if (GetNetMode() == NM_DedicatedServer || !WindCollection.IsValid()) {
        return;
    }
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    UDynamicWindSubsystem *Wind = GetWorld()->GetSubsystem<UDynamicWindSubsystem>();
    float Speed;
    FLinearColor Target;
    if (Wind && WindCollection->GetScalarParameterValue(Settings->WindSpeedName, Speed)
        && WindCollection->GetVectorParameterValue(Settings->WindTargetName, Target)) {
        FDynamicWindParameters Params;
        // The pine material uses WorldPosition - WindTargetPosition. The GPU's global field needs one representative direction.
        const FVector Offset = GetActorLocation() - FVector(Target.R, Target.G, Target.B);
        Params.WindDirection = Offset.GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
        Params.WindSpeed = FMath::Max(0.0f, Speed * Settings->FullWindSpeedMetersPerSecond);
        Wind->UpdateWindParameters(Params);
    }
#endif
}

void AMythicEnvironmentController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UMythicClockSubsystem *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.RemoveAll(this);
        if (WeatherHandle) {
            Clock->Cancel(WeatherHandle);
            WeatherHandle = 0;
        }
    }
    if (auto *Simulation = GetSimulation()) {
        Simulation->OnWeatherChanged.RemoveAll(this);
    }
    if (const UGameInstance *GI = GetGameInstance()) {
        UMythicEnvironmentSubsystem *Environment = GI->GetSubsystem<UMythicEnvironmentSubsystem>();
        if (Environment && Environment->GetEnvironmentController() == this) {
            Environment->SetEnvironmentController(nullptr);
        }
    }
    if (UMaterialParameterCollectionInstance *Instance = WindCollection.Get()) {
        Instance->OnVectorParameterUpdated().RemoveAll(this);
        Instance->OnScalarParameterUpdated().RemoveAll(this);
        WindCollection.Reset();
    }
    Events = {};
    Visuals.TransitionToWeather.Reset();
    Super::EndPlay(EndPlayReason);
}

void AMythicEnvironmentController::HandleCalendarChanged(FTimespan Previous, FTimespan Current) {
    const bool bNewDay = Previous.GetDays() != Current.GetDays();
    if (GetNetMode() != NM_DedicatedServer) {
        UpdateLighting(Current, bNewDay);
    }
    Events.BroadcastCalendar(Previous, Current, HourChangeDelegate, DayTimeChangeDelegate, DayChangeDelegate,
                             MonthChangeDelegate, YearChangeDelegate);
}

void AMythicEnvironmentController::GetWeatherTransitionInfo(bool &bActive, FGameplayTag &TargetTag, float &Progress,
                                                           double &ElapsedMinutes, float &LengthMinutes) const {
    const auto *Simulation = GetSimulation();
    const auto *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const auto *Target = Simulation ? Simulation->WeatherCatalog.GetAsset(Simulation->WeatherProjection.Next) : nullptr;
    bActive = Target != nullptr;
    TargetTag = Target ? Target->Tag : FGameplayTag();
    LengthMinutes = GetDefault<UMythicWorldSimulationSettings>()->TransitionDurationInMins;
    ElapsedMinutes = Target && Clock ? ElapsedBlendMinutes(Simulation->WeatherProjection, *Clock) : 0.0;
    Progress = ComputeWeatherTransitionProgress(!bActive, ElapsedMinutes, LengthMinutes);
}

void AMythicEnvironmentController::HandleWeatherChanged() {
    const auto *Simulation = GetSimulation();
    if (!Simulation) {
        return;
    }

    const auto &Projection = Simulation->WeatherProjection;
    const auto Change = Events.ReadWeather(*Simulation);
    Visuals.TransitionToWeather = Change.Next;
    if (GetNetMode() != NM_DedicatedServer && (WindCollection.IsValid() || FogComponent)) {
        if (Change.Current && Change.bCurrentChanged) {
            Visuals.Sample(*Change.Current, Projection.CurrentSeed, false);
        }
        if (Change.Next && Change.bNextChanged) {
            Visuals.Sample(*Change.Next, Projection.NextSeed, true);
        }
        ApplyWeatherVisuals();
    }
    Change.Broadcast(WeatherChangeDelegate, WeatherTransitionDelegate, TargetWeatherReachedDelegate);
}

void AMythicEnvironmentController::ApplyWeatherVisuals() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicEnvironment_ApplyWeatherVisuals);
    const auto *Simulation = GetSimulation();
    if (!Simulation || GetNetMode() == NM_DedicatedServer) {
        return;
    }
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const auto &Projection = Simulation->WeatherProjection;
    const bool bHasSource = Projection.Current != INDEX_NONE;
    const bool bHasTarget = Projection.Next != INDEX_NONE;
    float Progress = 0.f;
    if (bHasTarget) {
        const double Minutes = Clock ? ElapsedBlendMinutes(Projection, *Clock) : 0.0;
        Progress = ComputeWeatherTransitionProgress(!bHasSource, Minutes, GetDefault<UMythicWorldSimulationSettings>()->TransitionDurationInMins);
    }

    if (Clock) {
        const bool bBlending = bHasTarget && Progress < 1.f && Projection.PausedAt < 0.0;
        if (bBlending && !WeatherHandle) {
            WeatherHandle = Clock->RegisterCadence(GetDefault<UMythicClockSettings>()->WeatherCadenceId, Projection.NextSeed,
                FSimpleDelegate::CreateUObject(this, &ThisClass::ApplyWeatherVisuals));
        } else if (!bBlending && WeatherHandle) {
            Clock->Cancel(WeatherHandle);
            WeatherHandle = 0;
        }
    }

    if (auto *Collection = WindCollection.Get()) {
        const FName WindTargetName = GetDefault<UMythicWorldSimulationSettings>()->WindTargetName;
        // Feed Dynamic Wind once after the position and speed agree.
        TGuardValue<bool> Guard(bApplyingWeather, true);
        if (bHasSource || bHasTarget) {
            for (const auto &Parameter : Visuals.Scalars) {
                Collection->SetScalarParameterValue(Parameter.Name, FMath::Lerp(Parameter.From, Parameter.To, Progress));
            }
            for (const auto &Parameter : Visuals.Vectors) {
                if (!Projection.Wind.bIsSet || Parameter.Name != WindTargetName) {
                    Collection->SetVectorParameterValue(Parameter.Name, FMath::Lerp(Parameter.From, Parameter.To, Progress));
                }
            }
        }
        if (Projection.Wind.bIsSet) {
            Collection->SetVectorParameterValue(WindTargetName, Projection.Wind.Position);
        }
        UpdateFoliageWind();
    }
    if (FogComponent && (bHasSource || bHasTarget)) {
        FogComponent->SetFogDensity(FMath::Lerp(Visuals.FogDensity.X, Visuals.FogDensity.Y, Progress));
        FogComponent->SetFogHeightFalloff(FMath::Lerp(Visuals.FogHeightFalloff.X, Visuals.FogHeightFalloff.Y, Progress));
    }
}

bool AMythicEnvironmentController::IsWeatherPaused() const {
    const auto *Simulation = GetSimulation();
    return Simulation && Simulation->WeatherProjection.PausedAt >= 0.0;
}
