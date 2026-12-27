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

    float Sample(const FRandomStream &Stream) const {
        return Stream.FRandRange(MinValue, MaxValue);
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

    FLinearColor Sample(const FRandomStream &Stream) const {
        // Constructor arguments may evaluate in a different order on another platform.
        FLinearColor Value;
        Value.R = Stream.FRandRange(MinValue.R, MaxValue.R);
        Value.G = Stream.FRandRange(MinValue.G, MaxValue.G);
        Value.B = Stream.FRandRange(MinValue.B, MaxValue.B);
        Value.A = Stream.FRandRange(MinValue.A, MaxValue.A);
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

    /** Minimum lifetime in calendar minutes after the sky settles. Raise it to keep this front longer before the next weather change. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Time")
    float MinDurationInMinutes = 25.0f;

    /** Maximum lifetime in calendar minutes, at least the minimum. Lower it to make the next change more predictable. */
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

    /** How much rain, snow or mist hides what is far away, from 0 for clear air to 1. Each kind of NPC has a curve for what it still sees in it. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Senses", meta = (ClampMin = "0", ClampMax = "1"))
    float Haze = 0.f;

    /** Share of every noise that this weather covers, from 0 for silence to 1. Raise it for storms, so that nobody hears steps or a fight from afar. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Senses", meta = (ClampMin = "0", ClampMax = "1"))
    float Drowns = 0.f;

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

    UPROPERTY()
    FLinearColor Position = FLinearColor::Transparent;

    UPROPERTY()
    bool bIsSet = false;

    static bool IsFinite(const FLinearColor &Value) {
        return FMath::IsFinite(Value.R) && FMath::IsFinite(Value.G) && FMath::IsFinite(Value.B) && FMath::IsFinite(Value.A);
    }
};

template <typename T>
struct TMythicWeatherParameter {
    FName Name;
    T DefaultValue;
    T From;
    T To;

    bool operator==(FName Key) const { return Name == Key; }
};

USTRUCT(BlueprintType)
struct FWeatherCycleInfo {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    TSoftObjectPtr<UWeatherType> TransitionToWeather;

    // Only parameters authored by weather participate. A missing endpoint uses the collection default.
    TArray<TMythicWeatherParameter<float>> Scalars;
    TArray<TMythicWeatherParameter<FLinearColor>> Vectors;
    FVector2f FogDensity = FVector2f::ZeroVector;
    FVector2f FogHeightFalloff = FVector2f::ZeroVector;

    void Bind(const UMaterialParameterCollection &Collection, const TArray<TObjectPtr<UWeatherType>> &Assets);
    void Sample(const UWeatherType &Weather, int32 Seed, bool bDestination);
};
