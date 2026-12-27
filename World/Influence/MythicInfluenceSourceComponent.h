#pragma once

#include "Components/ActorComponent.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "World/Influence/MythicInfluence.h"
#include "MythicInfluenceSourceComponent.generated.h"

/**
 * Lets a prop affect the place around it: a tent shelters, a well waters, a fire warms and smokes. In play a copy is one
 * row in the world's list, so a thousand copies add no actors. The prop's own lights need no entry here, because every
 * light on a prop also lets others see who stands in it.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Influence Source"))
class MYTHIC_API UMythicInfluenceSourceComponent final : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicInfluenceSourceComponent();

    /** What this prop spreads. Each entry reaches out from where the prop stands. A campfire has one for Fire, one for Warmth and one for Smoke. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Influence")
    TArray<FMythicInfluence> Influences;

    /** Times of day when it works. Mythic Clock sets the hours. Leave it empty to work day and night. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Influence")
    TArray<TEnumAsByte<EDayTime>> DayTimes;

    /** One bit per time of day. */
    uint8 GetDayMask() const;

    virtual void Activate(bool bReset = false) override;
    virtual void Deactivate() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

private:
    /** Adds or removes the influences of a copy that stays an actor. */
    void Refresh();

    TArray<uint64> Areas;
};
