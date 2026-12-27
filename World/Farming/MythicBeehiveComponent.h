#pragma once

#include "Rewards/RewardBase.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicBeehiveComponent.generated.h"

class UProficiencyDefinition;

/** Honey from a hive with enough different crops around it. */
USTRUCT(BlueprintType)
struct FMythicHoneyVarietyRow {
    GENERATED_BODY()

    /** Different crops that must grow within the Hive Reach of Mythic World Simulation. The row with the highest count that is met wins. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey", meta = (ClampMin = "0"))
    int32 MinDistinctCropTypes = 0;

    /** Given once for each unit of honey that a player collects from the hive. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey")
    FRewardsToGive Rewards;
};

/**
 * A prop where bees store honey for players to collect. One that nobody touched is full. Crops within the Hive Reach of
 * Mythic World Simulation yield more and better produce.
 */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Beehive"))
class MYTHIC_API UMythicBeehiveComponent final : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /** World seconds the bees need for one unit of honey, more than zero. One game day is 2,880. Raise it for rarer honey. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey", meta = (ClampMin = "1", Units = "s"))
    float SecondsPerUnit = 1800.f;

    /** Units of honey the hive holds, one or more. The bees stop when it is full, and nothing is lost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey", meta = (ClampMin = "1"))
    int32 Capacity = 5;

    /** On stops the bees while it snows. Off lets them work all year. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey")
    bool bRestsInSnow = true;

    /** What the honey is, by how many different crops grow around the hive. Start with a row that needs zero crops. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey")
    TArray<FMythicHoneyVarietyRow> Varieties;

    /** Given once each time a player empties the hive, such as wax. Leave it empty for honey alone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Honey")
    FRewardsToGive Extra;

    /** The proficiency that collecting trains, such as Farming. Leave it empty for a hive that teaches nothing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UProficiencyDefinition> Proficiency;

    /** Experience for each unit of honey, zero or more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0", EditCondition = "Proficiency != nullptr"))
    float ExperiencePerUnit = 5.f;

    /** Players at this level or above learn nothing more here. Zero lets everybody learn. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0", EditCondition = "Proficiency != nullptr"))
    int32 XpNoGainAtOrAboveLevel = 0;

    /** Whose hive it is. Taking its honey is theft when somebody sees it. Nobody lets everybody use it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Beehive")
    FMythicOwnership Ownership;

    virtual FMythicOwnership GetOwnership() const override { return Ownership; }

    virtual UObject* FindProvider(const UMythicLivingWorldSubsystem& Living) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText>& Problems) const override;
#endif
};
