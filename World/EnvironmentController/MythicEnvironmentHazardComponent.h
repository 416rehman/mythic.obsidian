
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MassAbilities/Timeline.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicEnvironmentHazardComponent.generated.h"

class UGameplayEffect;
class UAbilitySystemComponent;
class UMythicAbilitySystemComponent;
class UMythicWeatherViewSubsystem;

USTRUCT(BlueprintType)
struct FEnvironmentHazardCondition {
    GENERATED_BODY()

    /** Weather that triggers the hazard. Any listed tag or its children will do. Leave empty to ignore the weather. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard", meta = (Categories = "Environment.Weather"))
    TArray<FGameplayTag> WeatherTags;

    /** Seasons in which the hazard can act. Leave empty for the whole year. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard")
    TArray<TEnumAsByte<ESeason>> Seasons;

    /** Times of day in which the hazard can act. Leave empty for day and night. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard")
    TArray<TEnumAsByte<EDayTime>> DayTimes;

    /** Effect the player keeps while every condition above holds, such as slower stamina recovery in snow. Its own duration is ignored. Validate Assets names any setting a player cannot hold. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard")
    TSubclassOf<UGameplayEffect> HazardEffect;

    /** Level at which the effect's curves are read, above zero. Raise it to make the same effect harsher under this rule. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard", meta = (UIMin = "1"))
    float EffectLevel = 1.0f;

    /** Tags that protect the player, such as Status.Warm from a campfire. While the player has any of them or a child, the hazard stops. Leave empty when nothing protects against it. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard", meta = (Categories = "Status"))
    TArray<FGameplayTag> SuppressionTags;

    /** Name shown when the hazard begins and ends, such as Freezing or Toxic Fog. Leave empty to apply the effect without a message. A name with no effect only shows the message. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hazard")
    FText DisplayName;
};

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicEnvironmentHazardComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicEnvironmentHazardComponent();

    /** Hazards that can act on this player. Each is checked on its own when the weather, season, time of day or a protecting tag changes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Environment Hazard")
    TArray<FEnvironmentHazardCondition> Conditions;

    void GetActiveHazards(TArray<int32> &OutRuleIndices, TArray<FString> &OutLabels) const {
        OutRuleIndices.Reset();
        OutLabels.Reset();
        for (const auto &Pair : ActiveHazards) {
            OutRuleIndices.Add(Pair.Key);
            const bool bNamed = Conditions.IsValidIndex(Pair.Key) && !Conditions[Pair.Key].DisplayName.IsEmpty();
            OutLabels.Add(bNamed ? Conditions[Pair.Key].DisplayName.ToString() : FString::Printf(TEXT("Hazard[%d]"), Pair.Key));
        }
    }

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;
#endif

    void HandleDaytimeChanged(EDayTime Previous, EDayTime Current);
    void HandleSeasonChanged(ESeason Previous, ESeason Current);

    void OnSuppressionTagChanged(const FGameplayTag CallbackTag, int32 NewCount);

public:
    static bool IsHazardSuppressed(const FGameplayTagContainer &PlayerOwnedTags, const TArray<FGameplayTag> &SuppressionTags);

private:
    void ReevaluateAll();
    void ReevaluateAllOnce();
    static bool EvaluateCondition(const FEnvironmentHazardCondition &Condition, const FGameplayTagContainer &PlayerOwnedTags,
                                  FGameplayTag LiveWeather, EDayTime LiveDayTime, ESeason LiveSeason);
    UMythicAbilitySystemComponent *ResolvePlayerASC() const;
    void DropHazards();

    bool bReevaluating = false;
    bool bReevaluatePending = false;

    void RebindSuppressionTags(UAbilitySystemComponent *ASC);
    void UnbindSuppressionTags();

    void NotifyHazard(const FEnvironmentHazardCondition &Condition, bool bOnset) const;

    /** By rule. The handle is empty when the rule holds but its effect cannot. */
    TMap<int32, UE::MassAbilities::FEffectHandle> ActiveHazards;

    TSet<int32> NotifiedConditions;

    TWeakObjectPtr<UAbilitySystemComponent> SuppressionBoundASC;

    TArray<FGameplayTag> BoundSuppressionTags;

    TWeakObjectPtr<UMythicWeatherViewSubsystem> LivingWorld;
};
