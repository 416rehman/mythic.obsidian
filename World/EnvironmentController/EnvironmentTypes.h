#pragma once

#include "GameplayTagContainer.h"
#include "Mythic.h"
#include "Materials/MaterialParameterCollection.h"
#include "EnvironmentTypes.generated.h"

UENUM(BlueprintType)
enum EDayTime {
    Morning,
    Afternoon,
    Evening,
    Night
};

UENUM(BlueprintType)
enum ESeason {
    Spring,
    Summer,
    Autumn,
    Winter,
};

USTRUCT(BlueprintType)
struct FScalarWeatherAttribute {
    GENERATED_BODY()

    // The name of the attribute in the Material Parameter Collection
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FName Name;

    // The minimum value of the attribute
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float MinValue = 0.0f;

    // The maximum value of the attribute
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float MaxValue = 1.0f;

    FCollectionScalarParameter ComputeScalarParameter() const {
        auto Value = FCollectionScalarParameter();
        Value.DefaultValue = FMath::Lerp(MinValue, MaxValue, FMath::FRand());
        Value.ParameterName = Name;

        return Value;
    }
};

USTRUCT(BlueprintType)
struct FComputedVectorParam {
    GENERATED_BODY()

    // The name of the attribute in the Material Parameter Collection
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FName Name;

    // The value of the attribute
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FVector Value = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FVectorWeatherAttribute {
    GENERATED_BODY()

    // The name of the attribute in the Material Parameter Collection
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FName Name;

    // The minimum value of the attribute
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FLinearColor MinValue = FLinearColor::Black;

    // The maximum value of the attribute
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FLinearColor MaxValue = FLinearColor::White;

    FCollectionVectorParameter ComputeVectorParameter() const {
        auto Value = FCollectionVectorParameter();
        Value.DefaultValue = FLinearColor(FMath::Lerp(MinValue.R, MaxValue.R, FMath::FRand()),
                                          FMath::Lerp(MinValue.G, MaxValue.G, FMath::FRand()),
                                          FMath::Lerp(MinValue.B, MaxValue.B, FMath::FRand()),
                                          FMath::Lerp(MinValue.A, MaxValue.A, FMath::FRand())
            );
        Value.ParameterName = Name;

        return Value;
    }
};

UCLASS(BlueprintType, Blueprintable, EditInlineNew)
class MYTHIC_API UWeatherType : public UDataAsset {
    GENERATED_BODY()

public:
    // Tag of this weather type
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="Environment.Weather"))
    FGameplayTag Tag;

    // Optional pre-weather type required before this weather
    // Can only transition to this weather, if the current weather is the pre-weather
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Transition")
    FGameplayTag OnlyAllowTransitionFromWeather;

    // Optional post-weather type required after this weather
    // Can only transition out of this weather to the post-weather
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Transition")
    FGameplayTag OnlyAllowTransitionToWeather;

    // The month range this weather type can occur in
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Time", meta=(UIMin="1", UIMax="12"))
    FInt32Interval MonthRange = FInt32Interval(1, 12);

    // The minimum time this weather type can last
    // No effect if used as a pre-weather, since the duration of this weather type will fit within the transition time to the target weather.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Time")
    float MinDurationInMinutes = 25.0f;

    // The maximum time this weather type can last
    // No effect if used as a pre-weather, since the duration of this weather type will fit within the transition time to the target weather.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Time")
    float MaxDurationInMinutes = 60.0f;

    // The scalar attributes that can be modified by this weather
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    TArray<FScalarWeatherAttribute> ScalarAttributes;

    // The vector attributes that can be modified by this weather
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    TArray<FVectorWeatherAttribute> VectorAttributes;

    // Fog Density - The type is a vec2
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FVector2D FogDensity = FVector2D(0.02, 0.02);

    // Fog Height Falloff - vec2
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FVector2D FogHeightFalloff = FVector2D(0.2, 0.2);

    // If true, a (server-authoritative) transition TO this weather posts a player-facing World Chronicle beat via the
    // living-world event queue. Default off so only designer-chosen significant weather (storms, blizzards, …) makes
    // news — not every drizzle. This is the data-driven answer to "is this weather newsworthy" (no fabricated taxonomy).
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "World News")
    bool bGeneratesWorldNews = false;

    // Significance stamped on that chronicle event. Must be >= the World Chronicle's MinSignificance (default 0.5) for
    // the beat to actually surface; higher ranks it above other macro news. Only used when bGeneratesWorldNews is set.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "World News", meta = (UIMin = "0.0"))
    float WorldNewsSignificance = 0.5f;

    // If true, while this weather is active NPC crime-witness perception (hearing range) is reduced by the living-world
    // WeatherPerceptionMultiplier — storms/fog/blizzards let crimes go less noticed (stacks with the night penalty).
    // Default false = no effect (clear/fair weather). Designer-authored per weather; the magnitude is the shared setting.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perception")
    bool bImpairsPerception = false;

    bool CanTransitionTo(const UWeatherType &TargetWeather) const {
        if (OnlyAllowTransitionToWeather.IsValid()) {
            return TargetWeather.Tag == OnlyAllowTransitionToWeather;
        }

        if (TargetWeather.OnlyAllowTransitionFromWeather.IsValid()) {
            return Tag == TargetWeather.OnlyAllowTransitionFromWeather;
        }

        return true;
    }
};

USTRUCT()
struct FMythicWindTarget {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    FLinearColor Position = FLinearColor::Transparent;

    UPROPERTY(SaveGame)
    bool bIsSet = false;
};

USTRUCT(BlueprintType)
struct FWeatherCycleInfo {
    GENERATED_BODY()

    // If set, a transition is in progress. The controller interpolates values until complete.
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Time of Day Controller | Weather")
    TSoftObjectPtr<UWeatherType> TransitionToWeather = nullptr;

    UPROPERTY(SaveGame)
    TArray<FCollectionScalarParameter> TransitionToScalarValues = TArray<FCollectionScalarParameter>();

    UPROPERTY(SaveGame)
    TArray<FCollectionVectorParameter> TransitionToVectorValues = TArray<FCollectionVectorParameter>();

    // Older saves omit this value and interpolate from the local collection.
    UPROPERTY(SaveGame)
    float WindSpeedAtStart = -1.0f;

    UPROPERTY(SaveGame)
    float TransitionLength = 15.0f;

    UPROPERTY(SaveGame)
    float FogDensity = 0.02f;

    UPROPERTY(SaveGame)
    float FogHeightFalloff = 0.2f;

    UPROPERTY(SaveGame)
    bool bSetInstantly = false;

    UPROPERTY(SaveGame)
    FTimespan StartTime;

    FWeatherCycleInfo() {};

    FWeatherCycleInfo(UWeatherType *SelectedWeather, FTimespan InStartTime, bool SetInstantly = false) {
        this->TransitionLength = FMath::RandRange(SelectedWeather->MinDurationInMinutes, SelectedWeather->MaxDurationInMinutes);
        this->TransitionToWeather = SelectedWeather;
        this->StartTime = InStartTime;

        this->TransitionToScalarValues.Empty();
        this->TransitionToVectorValues.Empty();

        for (const auto &ScalarAttribute : SelectedWeather->ScalarAttributes) {
            this->TransitionToScalarValues.Add(ScalarAttribute.ComputeScalarParameter());
        }

        for (const auto &VectorAttribute : SelectedWeather->VectorAttributes) {
            this->TransitionToVectorValues.Add(VectorAttribute.ComputeVectorParameter());
        }

        this->FogHeightFalloff = FMath::RandRange(SelectedWeather->FogHeightFalloff.X, SelectedWeather->FogHeightFalloff.Y);
        this->FogDensity = FMath::RandRange(SelectedWeather->FogDensity.X, SelectedWeather->FogDensity.Y);

        UE_LOG(Myth_Environment, Warning, TEXT("Computed Fog Density: %f"), this->FogDensity);
        UE_LOG(Myth_Environment, Warning, TEXT("Computed Fog Height Falloff: %f"), this->FogHeightFalloff);

        bSetInstantly = SetInstantly;
    }
};
