#pragma once

#include "Components/ActorComponent.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicPropScheduleComponent.generated.h"

struct FMythicPropSpot;

/**
 * Sets when a prop's lights and effects burn. Add it to a Blueprint of meshes, lights and effects, then place as many
 * copies as the level needs. In a World Partition map with Mythic Props in its Runtime Cells Transformer Stack, copies
 * share their meshes and only nearby lights and effects exist.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicPropScheduleComponent final : public UActorComponent {
    GENERATED_BODY()

public:
    /** Times of day when the lights and effects burn. Mythic Clock sets the hours. Leave empty to burn day and night. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prop")
    TArray<TEnumAsByte<EDayTime>> DayTimes;

    /** Shortest and longest wait in world seconds, from zero, before a copy follows the time of day. Each copy keeps its own wait, so a street lights up one lamp at a time. Widen the range to spread that out. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prop", meta = (ClampMin = "0", Units = "s"))
    FVector2D DelaySeconds = FVector2D::ZeroVector;

    /** The schedule of a copy at this place. Every machine gives the same place the same wait. */
    FMythicPropSpot MakeSpot(const FVector& Location) const;

    virtual void BeginPlay() override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
