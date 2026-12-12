

#include "MythicEnvironmentController.h"

#include "Mythic.h"
#include "MythicEnvironmentSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#if !UE_SERVER
#include "DynamicWindSubsystem.h"
#endif
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "System/MythicAssetManager.h"
#include "Engine/GameInstance.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/MythicTags_World.h"

namespace {
    const FName WindSpeedName(TEXT("WindSpeed"));
    const FName WindTargetName(TEXT("WindTargetPosition"));

    float SunPitch(FTimespan Calendar) {
        const double Day = (Calendar.GetTicks() % ETimespan::TicksPerDay) / static_cast<double>(ETimespan::TicksPerDay);
        return static_cast<float>(90.0 + 360.0 * Day);
    }

    FGameplayTag SeasonToEventTag(ESeason Season) {
        switch (Season) {
        case Spring:
            return WORLD_EVENT_SEASON_SPRING;
        case Summer:
            return WORLD_EVENT_SEASON_SUMMER;
        case Autumn:
            return WORLD_EVENT_SEASON_AUTUMN;
        case Winter:
            return WORLD_EVENT_SEASON_WINTER;
        default:
            return FGameplayTag();
        }
    }
}

AMythicEnvironmentController::AMythicEnvironmentController() : FogComponent(nullptr), SkyAtmosphereComponent(nullptr),
                                                               NightLightIntensity(0),
                                                               DaytimeDirectionalLight(nullptr),
                                                               NighttimeDirectionalLight(nullptr), WeatherMPC(nullptr),
                                                               ExponentialHeightFog(nullptr),
                                                               SkyAtmosphere(nullptr),
                                                               GuaranteedTargetWeather(nullptr), WeatherTransition(),
                                                               CurrentWeather(),
                                                               CachedFogHeightFalloff(0), CachedFogDensity(0) {
    PrimaryActorTick.bCanEverTick = false;

    bReplicates = true;
    bAlwaysRelevant = true;
}

void AMythicEnvironmentController::OnConstruction(const FTransform &Transform) {
    Super::OnConstruction(Transform);

    if (GetWorld() && !GetWorld()->IsGameWorld() && bUpdateDirectionalLights && DaytimeDirectionalLight) {
        DaytimeDirectionalLight->SetActorRotation(FRotator(GetSunPositionForCurrentTime(), 0, 0));
    }
}

void AMythicEnvironmentController::SerializeCustomData(TArray<uint8> &OutCustomData) {
    FMemoryWriter MemWriter(OutCustomData);
    FObjectAndNameAsStringProxyArchive Ar(MemWriter, true);
    FWeatherCycleInfo::StaticStruct()->SerializeItem(Ar, &WeatherTransition, nullptr);
}

void AMythicEnvironmentController::DeserializeCustomData(const TArray<uint8> &InCustomData) {
    if (InCustomData.Num() > 0) {
        FMemoryReader MemReader(InCustomData);
        FObjectAndNameAsStringProxyArchive Ar(MemReader, true);

        FWeatherCycleInfo::StaticStruct()->SerializeItem(Ar, &WeatherTransition, nullptr);
        TransitionStartedAt = WeatherTransition.StartTime;
    }

    PublishWeather();
    OnRep_WindTarget();
    if (CurrentWeather) {
        ApplyWeatherVisuals(CurrentWeather);
    }
}

void AMythicEnvironmentController::BeginPlay() {
    Super::BeginPlay();
    PublishWeather();
    BindWindCollection();

    if (GetNetMode() != NM_DedicatedServer && ExponentialHeightFog) {
        FogComponent = Cast<UExponentialHeightFogComponent>(ExponentialHeightFog->GetComponent());
    }

    if (UMythicClockSubsystem *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.AddUObject(this, &ThisClass::HandleCalendarChanged);
        if (!WeatherTypes.IsEmpty() && (HasAuthority() || WeatherMPC)) {
            WeatherHandle = Clock->RegisterCadence(GetDefault<UMythicClockSettings>()->WeatherCadenceId, 0,
                FSimpleDelegate::CreateUObject(this, &ThisClass::WeatherTick));
        }
    }

    if (GetNetMode() != NM_DedicatedServer) {
        if (SkyAtmosphere) {
            SkyAtmosphereComponent = Cast<USkyAtmosphereComponent>(SkyAtmosphere->GetComponent());
        }
        if (NighttimeDirectionalLight) {
            NightLightIntensity = NighttimeDirectionalLight->GetLightComponent()->Intensity;
        }
        UpdateLighting(GetTimespan(), true);
    }

    if (CurrentWeather) {
        ApplyWeatherVisuals(CurrentWeather);
    }

    if (HasAuthority() && !WeatherTypes.IsEmpty() && !CurrentWeather && WeatherTransition.TransitionToWeather.IsNull()) {
        CycleWeather();
    }

    if (auto EnvironmentSubsystem = GetGameInstance()->GetSubsystem<UMythicEnvironmentSubsystem>()) {
        EnvironmentSubsystem->SetEnvironmentController(this);
    }
    else {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentSubsystem is not set"));
    }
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

bool AMythicEnvironmentController::isCurrentWeatherExpired() const {
    if (!this->CurrentWeather) {
        UE_LOG(Myth_Environment, Warning, TEXT("No current weather"));
        return true;
    }

    const auto CurrentWeatherLifetime = this->WeatherTransition.TransitionLength;
    const auto TimeSinceWeatherChange = GetTimespan() - WeatherChangedAt;

    return TimeSinceWeatherChange.GetTotalMinutes() >= CurrentWeatherLifetime;
}

UWeatherType *AMythicEnvironmentController::GetWeatherTypeByTag(FGameplayTag Tag) const {
    for (auto WeatherType : WeatherTypes) {
        if (WeatherType && WeatherType->Tag == Tag) {
            return WeatherType;
        }
    }

    return nullptr;
}

UWeatherType *AMythicEnvironmentController::GetNextWeatherTypeToReachTargetWeather(UWeatherType *FromWeather, UWeatherType *TargetWeather) {
    if (!FromWeather || !TargetWeather) {
        return nullptr;
    }

    if (FromWeather->CanTransitionTo(*TargetWeather)) {
        return TargetWeather;
    }

    TSet<FGameplayTag> Visited;
    Visited.Add(FromWeather->Tag);

    TQueue<UWeatherType *> Queue;
    Queue.Enqueue(FromWeather);

    TMap<UWeatherType *, UWeatherType *> PredecessorMap;

    while (!Queue.IsEmpty()) {
        UWeatherType *current_weather;
        Queue.Dequeue(current_weather);

        for (auto Weather : WeatherTypes) {
            if (!Weather || Visited.Contains(Weather->Tag)) {
                continue;
            }

            if (current_weather->CanTransitionTo(*Weather)) {
                if (Weather->Tag == TargetWeather->Tag) {
                    PredecessorMap.Add(Weather, current_weather);
                    UWeatherType *NextWeather = Weather;

                    while (PredecessorMap.Contains(NextWeather) && PredecessorMap[NextWeather] != FromWeather) {
                        NextWeather = PredecessorMap[NextWeather];
                    }

                    return NextWeather;
                }

                Queue.Enqueue(Weather);
                Visited.Add(Weather->Tag);
                PredecessorMap.Add(Weather, current_weather);
            }
        }
    }

    return nullptr;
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
    if (!WeatherMPC) {
        return;
    }
    UMaterialParameterCollectionInstance *Instance = GetWorld()->GetParameterCollectionInstance(WeatherMPC);
    if (!Instance) {
        return;
    }
    WindCollection = Instance;
    Instance->OnVectorParameterUpdated().AddWeakLambda(this, [this](UMaterialParameterCollectionInstance::VectorParameterUpdate Update) {
        if (Update.Key != WindTargetName) {
            return;
        }
        if (HasAuthority()) {
            WindTarget.Position = Update.Value;
            WindTarget.bIsSet = true;
        } else if (WindTarget.bIsSet && WindTarget.Position != Update.Value) {
            OnRep_WindTarget();
            return;
        }
        UpdateFoliageWind();
    });
    if (GetNetMode() != NM_DedicatedServer) {
        Instance->OnScalarParameterUpdated().AddWeakLambda(this, [this](UMaterialParameterCollectionInstance::ScalarParameterUpdate Update) {
            if (Update.Key == WindSpeedName) {
                UpdateFoliageWind();
            }
        });
    }
    if (WindTarget.bIsSet) {
        OnRep_WindTarget();
    } else if (HasAuthority()) {
        WindTarget.bIsSet = Instance->GetVectorParameterValue(WindTargetName, WindTarget.Position);
    }
    UpdateFoliageWind();
}

void AMythicEnvironmentController::UpdateFoliageWind() const {
#if !UE_SERVER
    if (GetNetMode() == NM_DedicatedServer || !WindCollection.IsValid()) {
        return;
    }
    UDynamicWindSubsystem *Wind = GetWorld()->GetSubsystem<UDynamicWindSubsystem>();
    float Speed;
    FLinearColor Target;
    if (Wind && WindCollection->GetScalarParameterValue(WindSpeedName, Speed)
        && WindCollection->GetVectorParameterValue(WindTargetName, Target)) {
        FDynamicWindParameters Params;
        // The pine material uses WorldPosition - WindTargetPosition. The GPU's global field needs one representative direction.
        const FVector Offset = GetActorLocation() - FVector(Target.R, Target.G, Target.B);
        Params.WindDirection = Offset.GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
        Params.WindSpeed = FMath::Max(0.0f, Speed * FullWindSpeedMetersPerSecond);
        Wind->UpdateWindParameters(Params);
    }
#endif
}

void AMythicEnvironmentController::OnRep_WindTarget() {
    if (WindTarget.bIsSet && WindCollection.IsValid()) {
        WindCollection->SetVectorParameterValue(WindTargetName, WindTarget.Position);
    }
}

void AMythicEnvironmentController::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UMythicClockSubsystem *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.RemoveAll(this);
        if (WeatherHandle) {
            Clock->Cancel(WeatherHandle);
            WeatherHandle = 0;
        }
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
    Super::EndPlay(EndPlayReason);
}

void AMythicEnvironmentController::HandleCalendarChanged(FTimespan Previous, FTimespan Current) {
    const bool bNewDay = Previous.GetDays() != Current.GetDays();
    if (GetNetMode() != NM_DedicatedServer) {
        UpdateLighting(Current, bNewDay);
    }
    if (!bNewDay && Previous.GetHours() == Current.GetHours()) {
        return;
    }

    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    if (Previous.GetHours() != Current.GetHours()) {
        HourChangeDelegate.Broadcast(Previous.GetHours(), Current.GetHours());
        const EDayTime PrevPhase = Settings->GetDayPhase(Previous.GetHours());
        const EDayTime NewPhase = Settings->GetDayPhase(Current.GetHours());
        if (PrevPhase != NewPhase) {
            DayTimeChangeDelegate.Broadcast(PrevPhase, NewPhase);
        }
    }
    if (!bNewDay) {
        return;
    }

    const FDateTime PrevDate = Settings->GetDateTime(Previous);
    const FDateTime NewDate = Settings->GetDateTime(Current);
    DayChangeDelegate.Broadcast(PrevDate.GetDay(), NewDate.GetDay());
    if (PrevDate.GetMonth() != NewDate.GetMonth()) {
        const ESeason PrevSeason = Settings->GetSeason(Previous);
        const ESeason NewSeason = Settings->GetSeason(Current);
        MonthChangeDelegate.Broadcast(PrevDate.GetMonth(), NewDate.GetMonth(), PrevSeason, NewSeason);

        if (HasAuthority() && SeasonNewsSignificance > 0.0f && GetGameInstance()) {
            if (UMythicLivingWorldSubsystem *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                FMythicWorldEvent SeasonEvent;
                SeasonEvent.EventTag = SeasonToEventTag(NewSeason);
                SeasonEvent.CategoryFlags = EMythicEventCategory::Environment;
                SeasonEvent.Significance = SeasonNewsSignificance;
                LivingWorld->SubmitWorldEvent(SeasonEvent);
            }
        }
    }
    if (PrevDate.GetYear() != NewDate.GetYear()) {
        YearChangeDelegate.Broadcast(PrevDate.GetYear(), NewDate.GetYear());
    }
}

void AMythicEnvironmentController::PublishWeather() const {
    if (!HasAuthority() || !CurrentWeather || !GetGameInstance()) {
        return;
    }
    if (UMythicLivingWorldSubsystem *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld->Weather = {CurrentWeather->Tag, CurrentWeather->bImpairsPerception};
    }
}

void AMythicEnvironmentController::WeatherTick() {
    if (bWeatherPaused) {
        return;
    }
    if (!this->WeatherTransition.TransitionToWeather.IsNull()) {
        UWeatherType *TargetWeather = this->WeatherTransition.TransitionToWeather.Get();
        if (TargetWeather) {
            UE_LOG(Myth_Environment, Verbose, TEXT("Weather transition in progress to %s"), *TargetWeather->GetName());
            HandleWeatherTransition();
        }
    }
    else if (GetLocalRole() == ROLE_Authority && isCurrentWeatherExpired()) {
        UE_LOG(Myth_Environment, Log, TEXT("Weather expired; cycling to the next one"));
        CycleWeather();
    }
}

void AMythicEnvironmentController::HandleWeatherTransition() {
    const FTimespan Calendar = GetTimespan();
    const float TransitionProgress = ComputeWeatherTransitionProgress(
        this->WeatherTransition.bSetInstantly,
        (Calendar - TransitionStartedAt).GetTotalMinutes(),
        TransitionDurationInMins);

    for (int i = 0; i < TransitionFromScalarValues.Num(); i++) {
        auto MPC_Value = TransitionFromScalarValues[i];
        auto TargetValue = this->WeatherTransition.TransitionToScalarValues[i];
        auto LerpValue = FMath::Lerp(MPC_Value.DefaultValue, TargetValue.DefaultValue, TransitionProgress);

        UKismetMaterialLibrary::SetScalarParameterValue(this, WeatherMPC, TransitionFromScalarValues[i].ParameterName, LerpValue);
    }

    for (int i = 0; i < TransitionFromVectorValues.Num(); i++) {
        auto MPC_Value = TransitionFromVectorValues[i];
        auto TargetValue = this->WeatherTransition.TransitionToVectorValues[i];
        auto LerpValue = FMath::Lerp(MPC_Value.DefaultValue, TargetValue.DefaultValue, TransitionProgress);

        UKismetMaterialLibrary::SetVectorParameterValue(this, WeatherMPC, TransitionFromVectorValues[i].ParameterName, LerpValue);
    }

    if (FogComponent) {
        auto LerpFogDensity = FMath::Lerp(this->CachedFogDensity, this->WeatherTransition.FogDensity, TransitionProgress);
        FogComponent->SetFogDensity(LerpFogDensity);

        auto LerpFogHeightFalloff = FMath::Lerp(this->CachedFogHeightFalloff, this->WeatherTransition.FogHeightFalloff, TransitionProgress);
        FogComponent->SetFogHeightFalloff(LerpFogHeightFalloff);
    }

    UWeatherType *TargetWeather = this->WeatherTransition.TransitionToWeather.Get();
    if (GetLocalRole() == ROLE_Authority && (TransitionProgress >= 1.0f || TargetWeather == this->CurrentWeather || Calendar < TransitionStartedAt)) {
        auto NewWeatherTag = TargetWeather ? TargetWeather->Tag : FGameplayTag();
        auto OldWeatherTag = this->CurrentWeather ? this->CurrentWeather->Tag : FGameplayTag();

        this->CurrentWeather = TargetWeather;
        PublishWeather();
        this->WeatherTransition.TransitionToWeather = nullptr;
        WeatherChangedAt = Calendar;
        if (this->CurrentWeather == this->GuaranteedTargetWeather) {
            this->GuaranteedTargetWeather = nullptr;
            this->TargetWeatherReachedDelegate.Broadcast(this->CurrentWeather->Tag);
        }

        this->WeatherChangeDelegate.Broadcast(OldWeatherTag, NewWeatherTag);
        UE_LOG(Myth_Environment, Warning, TEXT("EnvironmentController: Transition complete. New weather: %s"), *this->CurrentWeather->GetName());

        if (this->CurrentWeather && this->CurrentWeather->bGeneratesWorldNews && NewWeatherTag.IsValid()) {
            if (const UGameInstance *GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr) {
                if (UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                    FMythicWorldEvent WeatherEvent;
                    WeatherEvent.EventTag = NewWeatherTag;
                    WeatherEvent.CategoryFlags = EMythicEventCategory::Environment;
                    WeatherEvent.Significance = this->CurrentWeather->WorldNewsSignificance;
                    LWS->SubmitWorldEvent(WeatherEvent);
                }
            }
        }
    }
}

void AMythicEnvironmentController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME(AMythicEnvironmentController, WindTarget);
    DOREPLIFETIME(AMythicEnvironmentController, CurrentWeather);
    DOREPLIFETIME(AMythicEnvironmentController, WeatherTransition);
    DOREPLIFETIME(AMythicEnvironmentController, GuaranteedTargetWeather);
}

void AMythicEnvironmentController::OnRep_CurrentWeather(UWeatherType *PreviousWeather) {
    UE_LOG(Myth_Environment, Log, TEXT("OnRep_CurrentWeather: %s -> %s"),
           PreviousWeather ? *PreviousWeather->GetName() : TEXT("None"),
           CurrentWeather ? *CurrentWeather->GetName() : TEXT("None"));

    if (CurrentWeather) {
        ApplyWeatherVisuals(CurrentWeather);
    }

    FGameplayTag OldTag = PreviousWeather ? PreviousWeather->Tag : FGameplayTag::EmptyTag;
    FGameplayTag NewTag = CurrentWeather ? CurrentWeather->Tag : FGameplayTag::EmptyTag;
    this->WeatherChangeDelegate.Broadcast(OldTag, NewTag);
}

void AMythicEnvironmentController::ApplyWeatherVisuals(const UWeatherType *Weather) {
    if (GetNetMode() == NM_DedicatedServer || !Weather || !WeatherMPC) {
        return;
    }

    const bool bHasAuthoritativeData = WeatherTransition.TransitionToScalarValues.Num() > 0;

    if (WeatherTransition.StartTime.GetTicks() > 0) {
        this->TransitionStartedAt = WeatherTransition.StartTime;
    }


    if (bHasAuthoritativeData) {
        const float Progress = ComputeWeatherTransitionProgress(WeatherTransition.bSetInstantly,
            (GetTimespan() - WeatherTransition.StartTime).GetTotalMinutes(), TransitionDurationInMins);
        for (const auto &Param : WeatherTransition.TransitionToScalarValues) {
            const bool bBlendWind = Param.ParameterName == WindSpeedName && WeatherTransition.WindSpeedAtStart >= 0.0f
                && !WeatherTransition.TransitionToWeather.IsNull();
            const float Value = bBlendWind ? FMath::Lerp(WeatherTransition.WindSpeedAtStart, Param.DefaultValue, Progress) : Param.DefaultValue;
            UKismetMaterialLibrary::SetScalarParameterValue(this, WeatherMPC, Param.ParameterName, Value);
        }

        for (const auto &Param : WeatherTransition.TransitionToVectorValues) {
            UKismetMaterialLibrary::SetVectorParameterValue(this, WeatherMPC, Param.ParameterName, Param.DefaultValue);
        }

        if (FogComponent) {
            FogComponent->SetFogDensity(WeatherTransition.FogDensity);
            FogComponent->SetFogHeightFalloff(WeatherTransition.FogHeightFalloff);
        }
    }
}

void AMythicEnvironmentController::OnRep_WeatherTransition() {
    TransitionFromScalarValues.Reset();
    TransitionFromVectorValues.Reset();
    TransitionStartedAt = WeatherTransition.StartTime;
    if (WeatherTransition.TransitionToWeather.IsNull()) {
        ApplyWeatherVisuals(CurrentWeather);
        return;
    }

    UMythicAssetManager::LoadAsync(this, WeatherTransition.TransitionToWeather, [this](UWeatherType *TargetWeather) {
        if (!TargetWeather || TargetWeather != WeatherTransition.TransitionToWeather.Get()) {
            return;
        }
        const FGameplayTag FromTag = CurrentWeather ? CurrentWeather->Tag : FGameplayTag();
        if (GetNetMode() == NM_DedicatedServer || !WeatherMPC) {
            WeatherTransitionDelegate.Broadcast(FromTag, TargetWeather->Tag, WeatherTransition.TransitionLength);
            return;
        }
        TransitionFromScalarValues = WeatherTransition.TransitionToScalarValues;
        for (auto &Value : TransitionFromScalarValues) {
            if (Value.ParameterName == WindSpeedName && WeatherTransition.WindSpeedAtStart >= 0.0f) {
                Value.DefaultValue = WeatherTransition.WindSpeedAtStart;
            } else {
                Value.DefaultValue = UKismetMaterialLibrary::GetScalarParameterValue(this, WeatherMPC, Value.ParameterName);
            }
        }
        TransitionFromVectorValues = WeatherTransition.TransitionToVectorValues;
        for (auto &Value : TransitionFromVectorValues) {
            Value.DefaultValue = UKismetMaterialLibrary::GetVectorParameterValue(this, WeatherMPC, Value.ParameterName);
        }
        if (FogComponent) {
            CachedFogHeightFalloff = FogComponent->FogHeightFalloff;
            CachedFogDensity = FogComponent->FogDensity;
        }
        WeatherTransitionDelegate.Broadcast(FromTag, TargetWeather->Tag, WeatherTransition.TransitionLength);
    });
}

void AMythicEnvironmentController::CycleWeather() {
    checkf(GetLocalRole() == ROLE_Authority, TEXT("Only the server can cycle weather"));

    const FTimespan Calendar = GetTimespan();
    UWeatherType *SelectedWeather = nullptr;
    if (GuaranteedTargetWeather) {
        SelectedWeather = CurrentWeather ? GetNextWeatherTypeToReachTargetWeather(CurrentWeather, GuaranteedTargetWeather) : GuaranteedTargetWeather;
        if (!SelectedWeather) {
            GuaranteedTargetWeather = nullptr;
        }
    } else {
        const int32 Month = GetDefault<UMythicClockSettings>()->GetDateTime(Calendar).GetMonth();
        FRandomStream Stream(GetTypeHash(Calendar.GetTicks()));
        int32 EligibleCount = 0;
        for (UWeatherType *Candidate : WeatherTypes) {
            if (!Candidate || !Candidate->MonthRange.Contains(Month) || (CurrentWeather && !CurrentWeather->CanTransitionTo(*Candidate))) {
                continue;
            }
            // Reservoir sampling keeps every eligible type equally likely, even when most are out of season.
            if (Stream.RandHelper(++EligibleCount) == 0) {
                SelectedWeather = Candidate;
            }
        }
    }

    if (SelectedWeather) {
        SetWeatherTransition(FWeatherCycleInfo(SelectedWeather, Calendar));
    }
}

void AMythicEnvironmentController::SetWeatherTransition(const FWeatherCycleInfo &NewWeatherCycle) {
    WeatherTransition = NewWeatherCycle;
    if (WindCollection.IsValid()) {
        WindCollection->GetScalarParameterValue(WindSpeedName, WeatherTransition.WindSpeedAtStart);
    }
    OnRep_WeatherTransition();
}


void AMythicEnvironmentController::SetGuaranteedTargetWeather(FGameplayTag TargetWeather) {
    checkf(GetLocalRole() == ROLE_Authority, TEXT("Only the server can set the target weather"));

    this->GuaranteedTargetWeather = GetWeatherTypeByTag(TargetWeather);
}

void AMythicEnvironmentController::PauseWeather() {
    if (HasAuthority()) {
        bWeatherPaused = true;
    }
}

void AMythicEnvironmentController::ResumeWeather() {
    if (HasAuthority()) {
        bWeatherPaused = false;
    }
}

bool AMythicEnvironmentController::IsWeatherPaused() const {
    return bWeatherPaused;
}

void AMythicEnvironmentController::SetWindTargetPosition(const FLinearColor &TargetPosition) {
    checkf(GetLocalRole() == ROLE_Authority, TEXT("Only the server can set the wind target position"));

    if (!WeatherMPC) {
        UE_LOG(Myth_Environment, Error, TEXT("Cannot set wind TargetPosition without a WeatherMPC"));
        return;
    }

    WindTarget.Position = TargetPosition;
    WindTarget.bIsSet = true;
    OnRep_WindTarget();
}
