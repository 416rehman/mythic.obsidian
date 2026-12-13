#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "MythicWorldRecordSettings.generated.h"

USTRUCT()
struct FMythicRecordRule {
    GENERATED_BODY()

    /** Event tag whose deeds use this rule. Choose a specific action to keep unrelated incidents independent. */
    UPROPERTY(EditAnywhere, Category = "Events")
    FGameplayTag Tag;

    /** Signed response per moral axis, from -1 to 1. Larger magnitudes make the deed influence witnesses and faction drift more strongly. */
    UPROPERTY(EditAnywhere, Category = "Events")
    TMap<EMythicMoralAxis, float> Axes;

    /** Strength of the deed from zero to one. Raise to reach more news and quest thresholds or lower to keep minor incidents local. */
    UPROPERTY(EditAnywhere, Category = "Events", meta = (ClampMin = "0", ClampMax = "1"))
    float Significance = 0.0f;

    /** Visual identification range in centimetres, zero or greater. Raise for more distant witnesses or lower to restrict reports to bystanders. */
    UPROPERTY(EditAnywhere, Category = "Events", meta = (ClampMin = "0", Units = "cm"))
    float WitnessRadius = 0.0f;

    /** Keep no history, recent events only, or recent events and saved totals. Longer retention preserves more evidence for Chronicle readers. */
    UPROPERTY(EditAnywhere, Category = "Events")
    EMythicRecordRetention Retention = EMythicRecordRetention::Summary;

    /** Enable when law must judge the act before it carries a moral weight. Disable to apply the weight to every matching deed. */
    UPROPERTY(EditAnywhere, Category = "Events")
    bool bRequiresRuling = false;
};

struct FMythicResolvedRecordRule {
    FMythicMoralAction Vector;
    float Significance;
    float WitnessRadius;
    EMythicRecordRetention Retention;
    bool bRequiresRuling;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic World Record"))
class MYTHIC_API UMythicWorldRecordSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    virtual FName GetCategoryName() const override { return FName("Game"); }

    /** Sight range for unlisted incidents in centimetres, zero or greater. Raise to let more bystanders report incidents or lower to limit recognition. */
    UPROPERTY(Config, EditAnywhere, Category = "Witnesses", meta = (ClampMin = "0", Units = "cm"))
    float DefaultWitnessRadius;

    /** One row per tag. Add a row to tune the response, visibility range and retention for a specific kind of event. */
    UPROPERTY(Config, EditAnywhere, Category = "Record", meta = (TitleProperty = "Tag"))
    TArray<FMythicRecordRule> RecordRules;

    /** Minimum news significance, from zero to one. Raise it to restrict public news or lower it to include smaller outcomes. */
    UPROPERTY(Config, EditAnywhere, Category = "Chronicle", meta = (ClampMin = "0", ClampMax = "1"))
    float ChronicleMinSignificance;

    /** Public entries sent to each client, at least one. Raise for a longer log or lower to reduce join traffic and client storage. */
    UPROPERTY(Config, EditAnywhere, Category = "Chronicle", meta = (ClampMin = "1"))
    int32 ChronicleLimit;

    /** Unfinished actions per world, from 1 to 65,535. Raise to tolerate longer witness backlogs and larger saves, or lower to discard the oldest review sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Witnesses", meta = (ClampMin = "1", ClampMax = "65535"))
    int32 PendingActionLimit;

    using FRuleTable = TMap<FGameplayTag, FMythicResolvedRecordRule>;
    const TSharedPtr<const FRuleTable> &GetRules() const;
    FMythicMoralAction MoralVector(FGameplayTag Tag) const;
    virtual void PostReloadConfig(FProperty *PropertyThatWasLoaded) override;
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent &Event) override;
#endif

private:
    mutable TSharedPtr<const FRuleTable> CompiledRules;
};
